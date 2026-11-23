/**
 * Character device driver for Broadcom Secondary Memory Interface
 * Streaming / Polling
 *
 * Based on char device by Luke Wren <luke@raspberrypi.org>
 * Copyright (c) 2015, Raspberry Pi (Trading) Ltd.
 * 
 * Written by David Michaeli (cariboulabs.co@gmail.com)
 * Copyright (c) 2022, CaribouLabs Ltd.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions, and the following disclaimer,
 *    without modification.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. The names of the above-listed copyright holders may not be used
 *    to endorse or promote products derived from this software without
 *    specific prior written permission.
 *
 * ALTERNATIVELY, this software may be distributed under the terms of the
 * GNU General Public License ("GPL") version 2, as published by the Free
 * Software Foundation.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
 * IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 * 
 */


#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/pagemap.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/aio.h>
#include <linux/delay.h>
#include <linux/mutex.h>
#include <linux/kfifo.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/of_irq.h>

#include "smi_stream_dev.h"


// MODULE SPECIFIC PARAMETERS
// the modules.d line is as follows: "options smi_stream_dev fifo_mtu_multiplier=6 addr_dir_offset=2 addr_ch_offset=3"
static int              fifo_mtu_multiplier = 6;// How many MTUs to allocate for kfifo's
static int              addr_dir_offset = 2;    // GPIO_SA[4:0] offset of the channel direction
static int              addr_ch_offset = 3;     // GPIO_SA[4:0] offset of the channel select

#define SMI_TRANSFER_MULTIPLIER 64

module_param(fifo_mtu_multiplier, int, S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP);
module_param(addr_dir_offset, int, S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP);
module_param(addr_ch_offset, int, S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP);

MODULE_PARM_DESC(fifo_mtu_multiplier, "the number of MTUs (N*MTU_SIZE) to allocate for kfifo's (default 6) valid: [3..33]");
MODULE_PARM_DESC(addr_dir_offset, "GPIO_SA[4:0] offset of the channel direction (default cariboulite 2), valid: [0..4] or (-1) if unused");
MODULE_PARM_DESC(addr_ch_offset, "GPIO_SA[4:0] offset of the channel select (default cariboulite 3), valid: [0..4] or (-1) if unused");

#define SMI_SG_BUF_COUNT 2
#define SMI_SG_CHUNK_SIZE (DMA_BOUNCE_BUFFER_SIZE / 4)

struct smi_sg_buf {
	struct bcm2835_smi_dev_instance *inst;
	unsigned int index; /* 0 or 1 */
	struct scatterlist sgl;
};

struct bcm2835_smi_dev_instance 
{
	struct device *dev;
	struct bcm2835_smi_instance *smi_inst;
	struct cdev smi_stream_cdev;
	dev_t smi_stream_devid;
	struct class *smi_stream_class;
	struct device *smi_stream_dev;

	// address related
	unsigned int cur_address;
    int address_changed;
    
    // flags
    int invalidate_rx_buffers;
    int invalidate_tx_buffers;
	
	// DMA sg
	struct smi_sg_buf sg_bufs[SMI_SG_BUF_COUNT];
	enum dma_transfer_direction dma_dir;
	dma_async_tx_callback dma_callback;
	bool dma_active;
	spinlock_t dma_lock;
	
	//other
	int smi_irq;
	bool rearm_allowed;
	spinlock_t rearm_lock;
	struct kfifo rx_fifo;
	struct kfifo tx_fifo;
	uint8_t* rx_fifo_buffer;
	uint8_t* tx_fifo_buffer;
	smi_stream_state_en state;
	struct mutex read_lock;
	struct mutex write_lock;
	spinlock_t state_lock;
	wait_queue_head_t poll_event;
	uint32_t current_read_chunk;
	uint32_t counter_missed;
	bool readable;
	bool writeable;
};


// Prototypes
ssize_t stream_smi_user_dma(	struct bcm2835_smi_instance *inst,
								enum dma_transfer_direction dma_dir,
								struct bcm2835_smi_bounce_info **bounce, 
                                int buff_num);

int smi_transfer_start(struct bcm2835_smi_dev_instance *inst, enum dma_transfer_direction dir,dma_async_tx_callback callback);
static void stream_smi_read_dma_callback(void *param);
static void stream_smi_write_dma_callback(void *param);
void smi_transfer_stop(struct bcm2835_smi_dev_instance *inst);
void print_smil_registers(struct bcm2835_smi_dev_instance *inst);
static int stream_smi_submit_sg_buf(struct bcm2835_smi_dev_instance *inst, unsigned int idx);

//static struct bcm2835_smi_dev_instance *inst = NULL;

static const char *const ioctl_names[] = 
{
	"READ_SETTINGS",
	"WRITE_SETTINGS",
	"ADDRESS",
	"GET_NATIVE_BUF_SIZE",
	"SET_NON_BLOCK_READ",
	"SET_NON_BLOCK_WRITE",
	"SET_STREAM_STATE"
};


#define BUSY_WAIT_WHILE_TIMEOUT(C,T,R) 			{int t = (T); while ((C) && t>0){t--;} (R)=t>0;}

/***************************************************************************/
static void write_smi_reg(struct bcm2835_smi_instance *inst, u32 val, unsigned reg)
{
	writel(val, inst->smi_regs_ptr + reg);
}

/***************************************************************************/
static u32 read_smi_reg(struct bcm2835_smi_instance *inst, unsigned reg)
{
	return readl(inst->smi_regs_ptr + reg);
}

void print_smil_registers(struct bcm2835_smi_dev_instance *inst)
{
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	unsigned int smics = read_smi_reg(smi_inst, SMICS);
	unsigned int smil = read_smi_reg(smi_inst, SMIL);
	unsigned int smidc = read_smi_reg(smi_inst, SMIDC);
	unsigned int smidsw0 = read_smi_reg(smi_inst,SMIDSW0);
	
	dev_info(inst->dev, "regs: smics %08X smil %08X smids %08X smisw0 %08X",smics,smil,smidc,smidsw0);
}

void print_smil_registers_ext(struct bcm2835_smi_dev_instance *inst,const char* b)
{
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	unsigned int smics = read_smi_reg(smi_inst, SMICS);
	unsigned int smil = read_smi_reg(smi_inst, SMIL);
	unsigned int smidc = read_smi_reg(smi_inst, SMIDC);
	unsigned int smidsw0 = read_smi_reg(smi_inst,SMIDSW0);
	dev_info(inst->dev, "%s: regs: smics %08X smil %08X smids %08X smisw0 %08X",b,smics,smil,smidc,smidsw0);
}

static unsigned int calc_address_from_state(smi_stream_state_en state)
{
	unsigned int return_val = (smi_stream_dir_device_to_smi<<addr_dir_offset) | (smi_stream_channel_0<<addr_ch_offset);
	if (state == smi_stream_rx_channel_0)
    {
        return_val = (smi_stream_dir_device_to_smi<<addr_dir_offset) | (smi_stream_channel_0<<addr_ch_offset);
    }
    else if (state == smi_stream_rx_channel_1)
    {
        return_val = (smi_stream_dir_device_to_smi<<addr_dir_offset) | (smi_stream_channel_1<<addr_ch_offset);
    }
    else if (state == smi_stream_tx_channel)
    { 
        return_val = smi_stream_dir_smi_to_device<<addr_dir_offset;
    }
    else
    {
		// put device in highZ to be safe
		return_val = smi_stream_dir_smi_to_device<<addr_dir_offset;
		
    }
    return return_val;
}

/***************************************************************************/
static inline int smi_is_active(struct bcm2835_smi_instance *inst)
{
	return read_smi_reg(inst, SMICS) & SMICS_ACTIVE;
}

// dump the tx kfifo, only legal while the tx dma consumer is stopped
// (the write callback drains it while the stream state is tx)
static bool smi_stream_tx_can_flush(struct bcm2835_smi_dev_instance *inst)
{
	bool can;
	unsigned long flags;

	spin_lock_irqsave(&inst->state_lock, flags);
	can = (inst->state != smi_stream_tx_channel);
	spin_unlock_irqrestore(&inst->state_lock, flags);
	return can;
}

static long set_state(struct bcm2835_smi_dev_instance *inst,smi_stream_state_en new_state)
{
	unsigned int new_address = calc_address_from_state(new_state);
    //if (inst == NULL) return 0;
	
	spin_lock(&inst->state_lock);
	
	if(new_state == inst->state)
	{
		spin_unlock(&inst->state_lock);
		return 0;
	}
	 
	dev_info(inst->dev, "Set STREAMING_STATUS = %d, cur_addr = %d", new_state, new_address);
	 
	if(inst->state !=  smi_stream_idle)
	{
		//exiting from current state
		if (inst->state == smi_stream_tx_channel)
		{
			smi_transfer_stop(inst);
			// drop any samples still queued for tx, so they are not
			// transmitted on a future tx restart (the dma consumer is
			// stopped here, so reset_out is safe against a concurrent
			// producer that only touches the 'in' index)
			kfifo_reset_out(&inst->tx_fifo);
			inst->invalidate_tx_buffers = 1;
		}
		else
		{
			smi_transfer_stop(inst);
		}
		if(smi_is_active(inst->smi_inst))
		{
			spin_unlock(&inst->state_lock);
					return -EAGAIN;
		}
		inst->state = smi_stream_idle;
		bcm2835_smi_set_address(inst->smi_inst, calc_address_from_state(smi_stream_idle));
	}
	//now state is idle
	 
	if(new_state !=  smi_stream_idle)
	{
		int ret = -1;
		bcm2835_smi_set_address(inst->smi_inst, new_address);
		if (new_state == smi_stream_tx_channel)
		{
			ret = smi_transfer_start(inst,DMA_MEM_TO_DEV,stream_smi_write_dma_callback);
		}
		else
		{
			ret = smi_transfer_start(inst,DMA_DEV_TO_MEM,stream_smi_read_dma_callback);
		}
		
		if(!ret)
		{
			inst->state = new_state;
		}
		else
		{
			bcm2835_smi_set_address(inst->smi_inst, calc_address_from_state(smi_stream_idle));
		}
	}
	 

    
    
	spin_unlock(&inst->state_lock);
	return 0;
}

/***************************************************************************/
static void smi_setup_clock(struct bcm2835_smi_instance *inst)
{
	
}



/***************************************************************************/
static inline int smi_enabled(struct bcm2835_smi_instance *inst)
{
	return read_smi_reg(inst, SMICS) & SMICS_ENABLE;
}

/***************************************************************************/



static int smi_disable_sync(struct bcm2835_smi_dev_instance *inst )
{
	int smics_temp;
	int success = 0;
	int errors = 0;
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	dev_info(inst->dev, "smi disable sync enter");
	
	/* Disable the peripheral: */
	smics_temp = read_smi_reg(smi_inst, SMICS) & ~(SMICS_ENABLE | SMICS_WRITE);
	write_smi_reg(smi_inst, smics_temp, SMICS);
	// wait for the ENABLE to go low
	BUSY_WAIT_WHILE_TIMEOUT(smi_enabled(smi_inst), 1000000U, success);
	
	if (!success)
	{
		dev_info(inst->dev, "errore disable. %u %08X",smi_enabled(smi_inst),read_smi_reg(smi_inst, SMICS));
		errors = -1;
	}
	
	print_smil_registers(inst);
	dev_info(inst->dev, "smi disable sync exit");
	
	return errors;
	
}

static void smi_refresh_dma_command(struct bcm2835_smi_dev_instance *inst, int num_transfers)
{
	int smics_temp;
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	//print_smil_registers_ext("refresh 1");
	write_smi_reg(smi_inst, SMI_TRANSFER_MULTIPLIER*num_transfers, SMIL); //to avoid stopping and restarting
	//print_smil_registers_ext("refresh 2");
	// Start the transaction, and keep the DONE interrupt enabled so that the next
	// expiry interrupts us instead of us having to notice it by polling.
	smics_temp = read_smi_reg(smi_inst, SMICS);
	smics_temp |= SMICS_START | SMICS_INTD;
	//smics_temp &= ~(SMICS_PVMODE);
	write_smi_reg(smi_inst, smics_temp & 0xffff, SMICS);
	//print_smil_registers_ext("refresh 3");
}

static irqreturn_t smi_done_irq_handler(int irq, void *dev_id)
{
	struct bcm2835_smi_dev_instance *inst = dev_id;
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	unsigned long flags;
	u32 smics;

	if (!READ_ONCE(inst->rearm_allowed))
		return IRQ_NONE;

	spin_lock_irqsave(&inst->rearm_lock, flags);
	smics = read_smi_reg(smi_inst, SMICS);
	if (!(smics & SMICS_ACTIVE)) {
		/* the 0xffff mask keeps the fifo threshold bits (16..23) untouched */
		write_smi_reg(smi_inst, (smics | SMICS_DONE | SMICS_SETERR) & 0xffff, SMICS);
		smi_refresh_dma_command(inst, DMA_BOUNCE_BUFFER_SIZE / 4);
	}
	spin_unlock_irqrestore(&inst->rearm_lock, flags);

	return IRQ_HANDLED;
}

static void smi_done_irq_disable(struct bcm2835_smi_dev_instance *inst)
{
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	unsigned long flags;
	u32 smics;

	spin_lock_irqsave(&inst->rearm_lock, flags);
	smics = read_smi_reg(smi_inst, SMICS);
	write_smi_reg(smi_inst, (smics & ~SMICS_INTD) & 0xffff, SMICS);
	spin_unlock_irqrestore(&inst->rearm_lock, flags);
}

/***************************************************************************/
/* Zero the DMA bounce buffers so a (re)started transfer never re-sends the
 * stale contents left over by a previous session until the producer
 * refills them. Must be called with the transfer stopped. */
static void smi_clear_bounce_buffer(struct bcm2835_smi_dev_instance *inst)
{
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	int i;

	for (i = 0; i < DMA_BOUNCE_BUFFER_COUNT; i++)
		if (smi_inst->bounce.buffer[i])
			memset(smi_inst->bounce.buffer[i], 0, DMA_BOUNCE_BUFFER_SIZE);
}

/***************************************************************************/
static int smi_init_programmed_transfer(struct bcm2835_smi_dev_instance *inst, enum dma_transfer_direction dma_dir,int num_transfers)
{
	int smics_temp;
	int success = 0;
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	
	dev_info(inst->dev, "smi_init_programmed_read");
	print_smil_registers_ext(inst,"init 1");
	
	write_smi_reg(inst->smi_inst, 0, SMIL);
	print_smil_registers_ext(inst,"init 2");
	smics_temp = read_smi_reg(smi_inst, SMICS);
	/* Program the transfer count: */
	write_smi_reg(smi_inst, num_transfers, SMIL);
	print_smil_registers_ext(inst,"init 3");
	/* re-enable and start: */
	smics_temp |= SMICS_CLEAR;
	smics_temp |= SMICS_ENABLE;
	if(dma_dir == DMA_MEM_TO_DEV)
	{
			smics_temp |= SMICS_WRITE;
	}
	
	write_smi_reg(smi_inst, smics_temp, SMICS);
print_smil_registers_ext(inst,"init 4");
	

	/* IO barrier - to be sure that the last request have
	   been dispatched in the correct order
	*/
	mb();
	// busy wait as long as the transaction is active (taking place)
	BUSY_WAIT_WHILE_TIMEOUT(smi_is_active(smi_inst), 1000000U, success);
	if (!success)
	{
		dev_info(inst->dev, "bb errore disable. %u %08X",smi_enabled(smi_inst),read_smi_reg(smi_inst, SMICS));
		
		return -2;
	}

	// Clear the FIFO (reset it to zero contents)
	write_smi_reg(smi_inst, smics_temp, SMICS);
	print_smil_registers_ext(inst,"init 5");
	return 0;
}





/****************************************************************************
*
*   SMI DMA functions
*
***************************************************************************/

#define SMI_SAMPLE_MASK   0xfff8fff8u
#define SMI_SAMPLE_MARKER 0x00000001u

static void smi_transform_tx(uint8_t *buf, size_t len)
{
	uint32_t *w = (uint32_t *)buf;
	size_t i, n = len / sizeof(uint32_t);

	for (i = 0; i < n; i++)
		w[i] = (w[i] & SMI_SAMPLE_MASK) | SMI_SAMPLE_MARKER;
}

static void smi_transform_rx(uint8_t *buf, size_t len)
{
	uint32_t *w = (uint32_t *)buf;
	size_t i, n = len / sizeof(uint32_t);

	for (i = 0; i < n; i++)
		w[i] &= SMI_SAMPLE_MASK;
}

static void stream_smi_read_dma_callback(void *param)
{
	struct smi_sg_buf *buf = param;
	struct bcm2835_smi_dev_instance *inst = buf->inst;
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	uint8_t *buffer_pos = (uint8_t *)smi_inst->bounce.buffer[buf->index];
	unsigned long flags;
	
	if (kfifo_avail(&inst->rx_fifo) >= SMI_SG_CHUNK_SIZE)
		kfifo_in(&inst->rx_fifo, buffer_pos, SMI_SG_CHUNK_SIZE);
	else
		inst->counter_missed++;
	
	if(!(inst->current_read_chunk % 100 ))
		{
			dev_info(inst->dev,"init programmed read. missed: %u",inst->counter_missed);
		}
	inst->current_read_chunk = inst->current_read_chunk + 1;
	
	inst->readable = true;
	wake_up_interruptible(&inst->poll_event);
	
	spin_lock_irqsave(&inst->dma_lock, flags);
	if (inst->dma_active) {
		if (stream_smi_submit_sg_buf(inst, buf->index) == 0)
			dma_async_issue_pending(smi_inst->dma_chan);
	}
	spin_unlock_irqrestore(&inst->dma_lock, flags);
}

static void stream_smi_write_dma_callback(void *param)
{
	struct smi_sg_buf *buf = param;
	struct bcm2835_smi_dev_instance *inst = buf->inst;
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	uint8_t *buffer_pos = (uint8_t *)smi_inst->bounce.buffer[buf->index];
	unsigned long flags;
	dev_info_ratelimited(inst->dev, "tx cb buf=%u fifo_len=%u\n",
                     buf->index, kfifo_len(&inst->tx_fifo));
	if (kfifo_len(&inst->tx_fifo) >= SMI_SG_CHUNK_SIZE) {
		int num_copied = kfifo_out(&inst->tx_fifo, buffer_pos,
					   SMI_SG_CHUNK_SIZE);
		//smi_transform_tx(buffer_pos, num_copied);
	} else {
		inst->counter_missed++;
		memset(buffer_pos, 0, SMI_SG_CHUNK_SIZE);
	}
	
	dma_wmb();

	inst->writeable = true;
	wake_up_interruptible(&inst->poll_event);

	/* Re-queue this buffer at the tail of the DMA channel */
	spin_lock_irqsave(&inst->dma_lock, flags);
	if (inst->dma_active) {
		if (stream_smi_submit_sg_buf(inst, buf->index) == 0)
			dma_async_issue_pending(smi_inst->dma_chan);
	}
	spin_unlock_irqrestore(&inst->dma_lock, flags);
	
}


static struct dma_async_tx_descriptor *stream_smi_dma_init_cyclic(struct bcm2835_smi_instance *inst,
																enum dma_transfer_direction dir,
																dma_async_tx_callback callback, void*param)
{
	struct dma_async_tx_descriptor *desc = NULL;

	//printk(KERN_ERR DRIVER_NAME": SUBMIT_PREP %lu\n", (long unsigned int)(inst->dma_chan));
	desc = dmaengine_prep_dma_cyclic(inst->dma_chan,
				       inst->bounce.phys[0],
				       DMA_BOUNCE_BUFFER_SIZE,
				       DMA_BOUNCE_BUFFER_SIZE/4,
				       dir,DMA_PREP_INTERRUPT | DMA_CTRL_ACK | DMA_PREP_FENCE);
	if (!desc) 
	{
		dev_err(inst->dev, "read_sgl: dma slave preparation failed!");
		return NULL;
	}

	desc->callback = callback;
	desc->callback_param = param;

	if (dmaengine_submit(desc) < 0)
	{
		return NULL;
	}
	return desc;
}

static int stream_smi_submit_sg_buf(struct bcm2835_smi_dev_instance *inst,
				    unsigned int idx)
{
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	struct smi_sg_buf *buf = &inst->sg_bufs[idx];
	struct dma_async_tx_descriptor *desc;
	dma_cookie_t cookie;

	sg_init_table(&buf->sgl, 1);
	sg_dma_address(&buf->sgl) = smi_inst->bounce.phys[idx];
	sg_dma_len(&buf->sgl) = SMI_SG_CHUNK_SIZE;

	desc = dmaengine_prep_slave_sg(smi_inst->dma_chan,
				       &buf->sgl, 1,
				       inst->dma_dir,
				       DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!desc) {
		dev_err(inst->dev, "dmaengine_prep_slave_sg failed for buf %u\n", idx);
		return -ENOMEM;
	}

	desc->callback = inst->dma_callback;
	desc->callback_param = buf;

	cookie = dmaengine_submit(desc);
	if (dma_submit_error(cookie)) {
		dev_err(inst->dev, "dmaengine_submit failed for buf %u\n", idx);
		return -EIO;
	}

	return 0;
}

static int stream_smi_dma_init_sg(struct bcm2835_smi_dev_instance *inst,
				  enum dma_transfer_direction dir,
				  dma_async_tx_callback callback)
{
	struct bcm2835_smi_instance *smi_inst = inst->smi_inst;
	unsigned long flags;
	unsigned int i;
	int ret = 0;

	BUILD_BUG_ON(SMI_SG_BUF_COUNT > DMA_BOUNCE_BUFFER_COUNT);

	spin_lock_irqsave(&inst->dma_lock, flags);
	inst->dma_dir = dir;
	inst->dma_callback = callback;
	inst->dma_active = true;

	for (i = 0; i < SMI_SG_BUF_COUNT; i++) {
		inst->sg_bufs[i].inst = inst;
		inst->sg_bufs[i].index = i;

		ret = stream_smi_submit_sg_buf(inst, i);
		if (ret) {
			inst->dma_active = false;
			spin_unlock_irqrestore(&inst->dma_lock, flags);
			dmaengine_terminate_sync(smi_inst->dma_chan);
			return ret;
		}
	}

	dma_async_issue_pending(smi_inst->dma_chan);
	spin_unlock_irqrestore(&inst->dma_lock, flags);

	return 0;
}


/****************************************************************************
*
*   programmed transfer start / stop
*
***************************************************************************/

int smi_transfer_start(struct bcm2835_smi_dev_instance *inst, enum dma_transfer_direction dir,dma_async_tx_callback callback)
{

    unsigned int errors = 0;
	int ret;
	int success;
	
	dev_info(inst->dev, "transfer start (%s)", (dir == DMA_MEM_TO_DEV) ? "tx" : "rx");

	/* no re-arm source may touch the peripheral while it is being set up */
	WRITE_ONCE(inst->rearm_allowed, false);
	smi_done_irq_disable(inst);

	/* Disable the peripheral: */
	if(smi_disable_sync(inst))
	{
			return -1;
	}
	write_smi_reg(inst->smi_inst, 0, SMIL);
	
	// start from a clean bounce buffer (no stale samples from a previous run)
	smi_clear_bounce_buffer(inst);
	
	spin_lock(&inst->smi_inst->transaction_lock);
	ret = smi_init_programmed_transfer(inst, dir, DMA_BOUNCE_BUFFER_SIZE);
	if (ret != 0)
	{
		spin_unlock(&inst->smi_inst->transaction_lock);
		dev_err(inst->smi_inst->dev, "smi_init_programmed_read returned %d", ret);
		smi_disable_sync(inst);
		return -2;
		
	}
	else
	{
	spin_unlock(&inst->smi_inst->transaction_lock);
	}
	inst->current_read_chunk = 0;
	inst->counter_missed = 0;
	if(!errors)
	{
		if (stream_smi_dma_init_sg(inst, dir, callback))
			errors = 1;
	}
	smi_refresh_dma_command(inst, DMA_BOUNCE_BUFFER_SIZE);
	BUSY_WAIT_WHILE_TIMEOUT(!smi_is_active(inst->smi_inst), 1000000U, success);
	if (!success)
		dev_warn(inst->dev, "transfer started but the smi is not active (smics %08x)\n",
			 read_smi_reg(inst->smi_inst, SMICS));
	else {
		/* the armed length is SMI_TRANSFER_MULTIPLIER dma periods long: from here on
		 * its DONE interrupt is what keeps it refilled */
		WRITE_ONCE(inst->rearm_allowed, true);
	}
	print_smil_registers_ext(inst,"post init 0");
	return errors;
}

void smi_transfer_stop(struct bcm2835_smi_dev_instance *inst)
{
	int errors = 0;
	unsigned long flags;
	dev_info(inst->dev, "transfer stop, terminating dma %u %u", (inst->address_changed) ,errors);
	print_smil_registers_ext(inst,"transfer stop 0");

    dev_info(inst->dev, "transfer stop: missed=%u fifo_len=%u\n",
         inst->counter_missed, kfifo_len(&inst->tx_fifo));
	/* first cut off every re-arm source, so the DONE interrupt cannot start a
	 * transfer that is on its way out */
	WRITE_ONCE(inst->rearm_allowed, false);
	smi_done_irq_disable(inst);

	spin_lock_irqsave(&inst->dma_lock, flags);
	inst->dma_active = false;
	spin_unlock_irqrestore(&inst->dma_lock, flags);

	dmaengine_terminate_sync(inst->smi_inst->dma_chan);
	
	dev_info(inst->dev, "transfer stop, terminating smi transaction");
	smi_disable_sync(inst);
	bcm2835_smi_set_regs_from_settings(inst->smi_inst);
	
	dev_info(inst->dev, "transfer stopped");
	return ;
}


/****************************************************************************
*
*   FILE ops
*
***************************************************************************/

static long smi_stream_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	long ret = 0;

	struct bcm2835_smi_dev_instance *inst = file->private_data;
	//dev_info(inst->dev, "serving ioctl...");

	switch (cmd) 
	{
	//-------------------------------
	case BCM2835_SMI_IOC_GET_SETTINGS:
	{
		struct smi_settings *settings;

		dev_info(inst->dev, "Reading SMI settings to user.");
		settings = bcm2835_smi_get_settings_from_regs(inst->smi_inst);
		if (copy_to_user((void *)arg, settings, sizeof(struct smi_settings)))
		{
			dev_err(inst->dev, "settings copy failed.");
		}
		break;
	}
	//-------------------------------
	case BCM2835_SMI_IOC_WRITE_SETTINGS:
	{
		struct smi_settings *settings;

		dev_info(inst->dev, "Setting user's SMI settings.");
		settings = bcm2835_smi_get_settings_from_regs(inst->smi_inst);
		if (copy_from_user(settings, (void *)arg, sizeof(struct smi_settings)))
		{
			dev_err(inst->dev, "settings copy failed.");
		}
		else
		{
			bcm2835_smi_set_regs_from_settings(inst->smi_inst);
		}
		break;
	}
	//-------------------------------
	case BCM2835_SMI_IOC_ADDRESS:
	{
		dev_info(inst->dev, "SMI address set: 0x%02x", (int)arg);
		//bcm2835_smi_set_address(inst->smi_inst, arg);
		break;
	}
	//-------------------------------
	case SMI_STREAM_IOC_SET_STREAM_IN_CHANNEL:
	{
		//dev_info(inst->dev, "SMI channel: 0x%02x", (int)arg);
		//set_address_channel((smi_stream_channel_en)arg);
		break;
	}	
	//-------------------------------
	case SMI_STREAM_IOC_GET_NATIVE_BUF_SIZE:
	{
		size_t size = (size_t)(DMA_BOUNCE_BUFFER_SIZE);
		dev_info(inst->dev, "Reading native buffer size information");
		if (copy_to_user((void *)arg, &size, sizeof(size_t)))
		{
			dev_err(inst->dev, "buffer sizes copy failed.");
		}
		break;
	}
	//-------------------------------
	case SMI_STREAM_IOC_SET_STREAM_STATUS:
	{
        ret = set_state(inst,(smi_stream_state_en)arg);
		
		break;
	}
        //-------------------------------
	case SMI_STREAM_IOC_SET_FIFO_MULT:
	{
        int temp = (int)arg;
        if (temp > 20 || temp < 2)
        {
            dev_err(inst->dev, "Parameter error: 2<fifo_mtu_multiplier<20, got %d", temp);
            return -EINVAL;
        }
        dev_info(inst->dev, "Setting FIFO size multiplier to %d", temp);
        fifo_mtu_multiplier = temp;
		break;
	}
    //-------------------------------
	case SMI_STREAM_IOC_SET_ADDR_DIR_OFFSET:
	{
        int temp = (int)arg;
        if (temp > 4 || temp < -1)
        {
            dev_err(inst->dev, "Parameter error: 0<=addr_dir_offset<=4 or (-1 - unused), got %d", temp);
            return -EINVAL;
        }
        dev_info(inst->dev, "Setting address direction indication offset to %d", temp);
        addr_dir_offset = temp;
		break;
	}
    //-------------------------------
	case SMI_STREAM_IOC_SET_ADDR_CH_OFFSET:
	{
        int temp = (int)arg;
        if (temp > 4 || temp < -1)
        {
            dev_err(inst->dev, "Parameter error: 0<=addr_ch_offset<=4 or (-1 - unused), got %d", temp);
            return -EINVAL;
        }
        dev_info(inst->dev, "Setting address channel indication offset to %d", temp);
        addr_ch_offset = temp;
		break;
	}
    
    //-------------------------------
	case SMI_STREAM_IOC_GET_FIFO_MULT:
	{
		dev_dbg(inst->dev, "Reading FIFO size multiplier of %d", fifo_mtu_multiplier);
		if (copy_to_user((void *)arg, &fifo_mtu_multiplier, sizeof(fifo_mtu_multiplier)))
		{
			dev_err(inst->dev, "fifo_mtu_multiplier copy failed.");
		}
		break;
	}
    //-------------------------------
	case SMI_STREAM_IOC_GET_ADDR_DIR_OFFSET:
	{
        dev_dbg(inst->dev, "Reading address direction indication offset of %d", addr_dir_offset);
		if (copy_to_user((void *)arg, &addr_dir_offset, sizeof(addr_dir_offset)))
		{
			dev_err(inst->dev, "addr_dir_offset copy failed.");
		}
		break;
	}
    //-------------------------------
	case SMI_STREAM_IOC_GET_ADDR_CH_OFFSET:
	{
        dev_dbg(inst->dev, "Reading address channel indication offset of %d", addr_ch_offset);
		if (copy_to_user((void *)arg, &addr_ch_offset, sizeof(addr_ch_offset)))
		{
			dev_err(inst->dev, "addr_ch_offset copy failed.");
		}
		break;
	}
    //-------------------------------
    case SMI_STREAM_IOC_FLUSH_FIFO:
    {
        // same semantics as read(fd, NULL, 0): drop pending samples
        mutex_lock(&inst->read_lock);
        kfifo_reset_out(&inst->rx_fifo);
        mutex_unlock(&inst->read_lock);
        inst->invalidate_rx_buffers = 1;
        if (smi_stream_tx_can_flush(inst))
        {
            kfifo_reset_out(&inst->tx_fifo);
            inst->invalidate_tx_buffers = 1;
        }
		break;
	}
    //-------------------------------
	default:
		dev_err(inst->dev, "invalid ioctl cmd: %d", cmd);
		ret = -ENOTTY;
		break;
	}

	return ret;
}

static int smi_stream_open(struct inode *inode, struct file *file)
{
	int dev = iminor(inode);
	
	struct bcm2835_smi_dev_instance *inst = container_of(inode->i_cdev, struct bcm2835_smi_dev_instance, smi_stream_cdev);
	file->private_data = inst;
	
	dev_dbg(inst->dev, "SMI device opened.");

	if (dev != DEVICE_MINOR) 
	{
		dev_err(inst->dev, "smi_stream_open: Unknown minor device: %d", dev);		// error here
		return -ENXIO;
	}
	
	// when file is being openned, stream state is still idle
    set_state(inst,smi_stream_idle);
	

	
    inst->address_changed = 0;
	return 0;
}

/***************************************************************************/
static int smi_stream_release(struct inode *inode, struct file *file)
{
	int dev = iminor(inode);
	struct bcm2835_smi_dev_instance *inst = file->private_data;
	
	dev_info(inst->dev, "smi_stream_release: closing device: %d", dev);

	if (dev != DEVICE_MINOR) 
	{
		dev_err(inst->dev, "smi_stream_release: Unknown minor device %d", dev);
		return -ENXIO;
	}

	// make sure stream is idle
	set_state(inst,smi_stream_idle);

	// the owning process is gone: drop any samples left queued for tx
	// so a future run does not emit them
	mutex_lock(&inst->write_lock);
	kfifo_reset_out(&inst->tx_fifo);
	mutex_unlock(&inst->write_lock);
	inst->invalidate_tx_buffers = 1;

    	inst->address_changed = 0;

	return 0;
}

/***************************************************************************/
static ssize_t smi_stream_read_file_fifo(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	int ret = 0;
	unsigned int copied = 0;
	
	struct bcm2835_smi_dev_instance *inst = file->private_data;
	
	 if (buf == NULL)
	{
        //dev_info(inst->dev, "Flushing internal rx_kfifo");
        if (mutex_lock_interruptible(&inst->read_lock))
        {
            return -EINTR;
        }
        kfifo_reset_out(&inst->rx_fifo);
        mutex_unlock(&inst->read_lock);
        inst->invalidate_rx_buffers = 1;

        // flush the tx side as well (skipped while tx dma is running: the
        // write callback would race on the fifo out index)
        if (smi_stream_tx_can_flush(inst))
        {
            kfifo_reset_out(&inst->tx_fifo);
            inst->invalidate_tx_buffers = 1;
        }
		return 0;
    }
	
	if (kfifo_is_empty(&inst->rx_fifo))
	{
			int ret = wait_event_interruptible(inst->poll_event,  !kfifo_is_empty(&inst->rx_fifo) );
			if (ret)
				return ret;
	}
	
    
    {
        if (mutex_lock_interruptible(&inst->read_lock))
        {
            return -EINTR;
        }
        ret = kfifo_to_user(&inst->rx_fifo, buf, count, &copied);
        mutex_unlock(&inst->read_lock);
    }
	return ret < 0 ? ret : (ssize_t)copied;
}

/***************************************************************************/
static ssize_t smi_stream_write_file(struct file *filp, const char __user *user_ptr, size_t count, loff_t *offs)
{
	int ret = 0;
	unsigned int num_bytes_available = 0;
	unsigned int num_to_push = 0;
	unsigned int actual_copied = 0;
	
	struct bcm2835_smi_dev_instance *inst = filp->private_data;
	
	if (mutex_lock_interruptible(&inst->write_lock))
	{
		return -EAGAIN;
	}
	
	if (kfifo_is_full(&inst->tx_fifo))
	{
		if(wait_event_interruptible(inst->poll_event,  !kfifo_is_full(&inst->tx_fifo)))
		{
			mutex_unlock(&inst->write_lock);
			return -EAGAIN;
		}
		
		
	}
	
	// check how many bytes are available in the tx fifo
	num_bytes_available = kfifo_avail(&inst->tx_fifo);
	num_to_push = num_bytes_available > count ? count : num_bytes_available;
	ret = kfifo_from_user(&inst->tx_fifo, user_ptr, num_to_push, &actual_copied);

	mutex_unlock(&inst->write_lock);

	return ret ? ret : (ssize_t)actual_copied;
}

/***************************************************************************/
static unsigned int smi_stream_poll(struct file *filp, struct poll_table_struct *wait)
{
	__poll_t mask = 0;
    struct bcm2835_smi_dev_instance *inst = filp->private_data;    
    
    poll_wait(filp, &inst->poll_event, wait);

    if (!kfifo_is_empty(&inst->rx_fifo))
    {
        //dev_info(inst->dev, "poll_wait result => readable=%d", inst->readable);
		inst->readable = false;
		mask |= ( POLLIN | POLLRDNORM );
	}
	
	if (!kfifo_is_full(&inst->tx_fifo))
	{
        //dev_info(inst->dev, "poll_wait result => writeable=%d", inst->writeable);
		inst->writeable = false;
		mask |= ( POLLOUT | POLLWRNORM );
	}

	return mask;
}

/***************************************************************************/
static const struct file_operations smi_stream_fops = 
{
	.owner = THIS_MODULE,
	.unlocked_ioctl = smi_stream_ioctl,
	.open = smi_stream_open,
	.release = smi_stream_release,
	.read = smi_stream_read_file_fifo,
	.write = smi_stream_write_file,
	.poll = smi_stream_poll,
};

/****************************************************************************
*
*   smi_stream_probe - called when the driver is loaded.
*
***************************************************************************/






static int smi_stream_init_buffers(struct bcm2835_smi_dev_instance *inst)
{
	
	// create the data fifo ( N x dma_bounce size )
	// we want this fifo to be deep enough to allow the application react without
	// loosing stream elements
	
	inst->rx_fifo_buffer = vmalloc(fifo_mtu_multiplier * DMA_BOUNCE_BUFFER_SIZE);
	if (!inst->rx_fifo_buffer)
	{
		printk(KERN_ERR DRIVER_NAME": error rx_fifo_buffer vmallok failed\n");
		return -ENOMEM;
	}
	
	inst->tx_fifo_buffer = vmalloc(fifo_mtu_multiplier * DMA_BOUNCE_BUFFER_SIZE);
    if (!inst->tx_fifo_buffer)
	{
		printk(KERN_ERR DRIVER_NAME": error tx_fifo_buffer vmallok failed\n");
        vfree(inst->rx_fifo_buffer);
		return -ENOMEM;
	}

	kfifo_init(&inst->rx_fifo, inst->rx_fifo_buffer, fifo_mtu_multiplier * DMA_BOUNCE_BUFFER_SIZE);
	kfifo_init(&inst->tx_fifo, inst->tx_fifo_buffer, fifo_mtu_multiplier * DMA_BOUNCE_BUFFER_SIZE);

	return 0;
}

static void smi_stream_clear_buffers(struct bcm2835_smi_dev_instance *inst)
{
	if (inst->rx_fifo_buffer) vfree(inst->rx_fifo_buffer);
	if (inst->tx_fifo_buffer) vfree(inst->tx_fifo_buffer);

	inst->rx_fifo_buffer = NULL;
    	inst->tx_fifo_buffer = NULL;
}

static int smi_stream_dev_probe(struct platform_device *pdev)
{
	int err;
	void *ptr_err;
	struct bcm2835_smi_dev_instance *inst;
	struct device *dev = &pdev->dev;
	struct device_node *smi_node;

	printk(KERN_INFO DRIVER_NAME": smi_stream_dev_probe (fifo_mtu_multiplier=%d, addr_dir_offset=%d, addr_ch_offset=%d)\n",
                                    fifo_mtu_multiplier,
                                    addr_dir_offset,
                                    addr_ch_offset);
    
    // Check parameters
    if (fifo_mtu_multiplier > 32 || fifo_mtu_multiplier < 2)
    {
        dev_err(dev, "Parameter error: 2<fifo_mtu_multiplier<33");
		return -EINVAL;
    }
    
    if (addr_dir_offset > 4 || addr_dir_offset < -1)
    {
        dev_err(dev, "Parameter error: 0<=addr_dir_offset<=4 or (-1 - unused)");
		return -EINVAL;
    }
    
    if (addr_ch_offset > 4 || addr_ch_offset < -1)
    {
        dev_err(dev, "Parameter error: 0<=addr_ch_offset<=4 or (-1 - unused)");
		return -EINVAL;
    }
    
    if (addr_dir_offset == addr_ch_offset && addr_dir_offset != -1)
    {
        dev_err(dev, "Parameter error: addr_ch_offset should be different than addr_dir_offset");
		return -EINVAL;
    }

	if (!dev->of_node) 
	{
		dev_err(dev, "No device tree node supplied!");
		return -EINVAL;
	}

	smi_node = of_parse_phandle(dev->of_node, "smi_handle", 0);
	if (!smi_node) 
	{
		dev_err(dev, "No such property: smi_handle");
		return -ENXIO;
	}

	// Allocate buffers and instance data (of type struct bcm2835_smi_dev_instance)
	inst = devm_kzalloc(dev, sizeof(*inst), GFP_KERNEL);
	if (!inst)
	{
		return -ENOMEM;
	}

	inst->smi_inst = bcm2835_smi_get(smi_node);
	if (!inst->smi_inst)
	{
		return -EPROBE_DEFER;
	}

	//smi_stream_print_smi_inst(inst->smi_inst);

	inst->dev = dev;

	/* Create character device entries */
	err = alloc_chrdev_region(&inst->smi_stream_devid, DEVICE_MINOR, 1, DEVICE_NAME);
	if (err != 0) 
	{
		dev_err(inst->dev, "unable to allocate device number");
		return -ENOMEM;
	}

	// init the char device with file operations
	
	cdev_init(&inst->smi_stream_cdev, &smi_stream_fops);
	inst->smi_stream_cdev.owner = THIS_MODULE;
	err = cdev_add(&inst->smi_stream_cdev, inst->smi_stream_devid, 1);
	if (err != 0) 
	{
		dev_err(inst->dev, "unable to register device");
		err = -ENOMEM;
		unregister_chrdev_region(inst->smi_stream_devid, 1);
		dev_err(dev, "could not load smi_stream_dev");
		return err;
	}

	// Create sysfs entries with "smi-stream-dev"
	inst->smi_stream_class = class_create(THIS_MODULE, DEVICE_NAME);
	ptr_err = inst->smi_stream_class;
	if (IS_ERR(ptr_err))
	{
		cdev_del(&inst->smi_stream_cdev);
		unregister_chrdev_region(inst->smi_stream_devid, 1);
		dev_err(dev, "could not load smi_stream_dev");
		return PTR_ERR(ptr_err);
	}

	printk(KERN_INFO DRIVER_NAME": creating a device and registering it with sysfs\n");
	inst->smi_stream_dev = device_create(inst->smi_stream_class, 	// pointer to the struct class that this device should be registered to
					NULL,								// pointer to the parent struct device of this new device, if any
					inst->smi_stream_devid, 					// the dev_t for the char device to be added
					NULL,								// the data to be added to the device for callbacks
					"smi");								// string for the device's name

	ptr_err = inst->smi_stream_dev;
	if (IS_ERR(ptr_err)) 
	{
		err = PTR_ERR(ptr_err);
		goto err_clear_all;
	}

	err = smi_stream_init_buffers(inst);
	if(err)
		goto err_clear_all;

	spin_lock_init(&inst->rearm_lock);
	inst->rearm_allowed = false;

    spin_lock_init(&inst->dma_lock);
	inst->dma_active=false;

	inst->smi_irq = irq_of_parse_and_map(smi_node, 0);
	if (inst->smi_irq <= 0)
	{
		err = -ENXIO;
		dev_err(dev, "could not map the smi DONE interrupt\n");
		goto err_clear_all;
	}

	err = devm_request_irq(dev, inst->smi_irq, smi_done_irq_handler, 0,
			       "smi-stream-done", inst);
	if (err)
	{
		dev_err(dev, "could not request the smi DONE interrupt %d (%d)\n",
			inst->smi_irq, err);
		goto err_clear_all;
	}
	dev_info(dev, "smi done interrupt: irq %d\n", inst->smi_irq);

	smi_setup_clock(inst->smi_inst);

	// Streaming instance initializations
    inst->invalidate_rx_buffers = 0;
    inst->invalidate_tx_buffers = 0;
	init_waitqueue_head(&inst->poll_event);
	inst->readable = false;
	inst->writeable = false;
	mutex_init(&inst->read_lock);
	mutex_init(&inst->write_lock);
	spin_lock_init(&inst->state_lock);
	
	platform_set_drvdata(pdev, inst);
	dev_info(inst->dev, "initialised");
	return 0;
	
	err_clear_all:
	class_destroy(inst->smi_stream_class);
	cdev_del(&inst->smi_stream_cdev);
	unregister_chrdev_region(inst->smi_stream_devid, 1);
	dev_err(dev, "could not load smi_stream_dev");
	return err;
	
	
}

/****************************************************************************
*
*   smi_stream_remove - called when the driver is unloaded.
*
***************************************************************************/

static int smi_stream_dev_remove(struct platform_device *pdev)
{
	struct bcm2835_smi_dev_instance *inst=platform_get_drvdata(pdev);
		
	WRITE_ONCE(inst->rearm_allowed, false);
	smi_done_irq_disable(inst);
	
	smi_stream_clear_buffers(inst);
	
	device_destroy(inst->smi_stream_class, inst->smi_stream_devid);
	class_destroy(inst->smi_stream_class);
	cdev_del(&inst->smi_stream_cdev);
	unregister_chrdev_region(inst->smi_stream_devid, 1);

	dev_info(inst->dev, DRIVER_NAME": smi-stream dev removed");
	return 0;
}

/****************************************************************************
*
*   Register the driver with device tree
*
***************************************************************************/

static const struct of_device_id smi_stream_dev_of_match[] = {
	{.compatible = "brcm,bcm2835-smi-dev",},
	{ /* sentinel */ },
};

MODULE_DEVICE_TABLE(of, smi_stream_dev_of_match);

static struct platform_driver smi_stream_dev_driver = {
	.probe = smi_stream_dev_probe,
	.remove = smi_stream_dev_remove,
	.driver = {
		   .name = DRIVER_NAME,
		   .owner = THIS_MODULE,
		   .of_match_table = smi_stream_dev_of_match,
		   },
};

module_platform_driver(smi_stream_dev_driver);

//MODULE_INFO(intree, "Y");
MODULE_ALIAS("platform:smi-stream-dev");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Character device driver for BCM2835's secondary memory interface streaming mode");
MODULE_AUTHOR("David Michaeli <cariboulabs.co@gmail.com>");
