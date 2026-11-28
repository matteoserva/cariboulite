#ifndef ZF_LOG_LEVEL
    #define ZF_LOG_LEVEL ZF_LOG_VERBOSE
#endif
#define ZF_LOG_DEF_SRCLOC ZF_LOG_SRCLOC_LONG
#define ZF_LOG_TAG "CARIBOU_SMI"
#include "zf_log/zf_log.h"

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/poll.h>
#include <sys/time.h>
#include <sched.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>

#include "caribou_smi.h"
#include "smi_utils.h"
#include "io_utils/io_utils.h"

//=========================================================================
int caribou_smi_set_driver_streaming_state(caribou_smi_st* dev, smi_stream_state_en state)
{
    int ret = ioctl(dev->filedesc, SMI_STREAM_IOC_SET_STREAM_STATUS, state);
    if (ret != 0)
    {
        ZF_LOGE("failed setting smi stream state (%d)", state);
        return -1;
    }
    dev->state = state;
    return 0;
}

//=========================================================================
smi_stream_state_en caribou_smi_get_driver_streaming_state(caribou_smi_st* dev)
{
    return dev->state;
}

//=========================================================================
static void caribou_smi_print_smi_settings(caribou_smi_st* dev, struct smi_settings *settings)
{
    printf("SMI SETTINGS:\n");
    printf("    width: %d\n", settings->data_width);
    printf("    pack: %c\n", settings->pack_data ? 'Y' : 'N');
    printf("    read setup: %d, strobe: %d, hold: %d, pace: %d\n", settings->read_setup_time, settings->read_strobe_time, settings->read_hold_time, settings->read_pace_time);
    printf("    write setup: %d, strobe: %d, hold: %d, pace: %d\n", settings->write_setup_time, settings->write_strobe_time, settings->write_hold_time, settings->write_pace_time);
    printf("    dma enable: %c, passthru enable: %c\n", settings->dma_enable ? 'Y':'N', settings->dma_passthrough_enable ? 'Y':'N');
    printf("    dma threshold read: %d, write: %d\n", settings->dma_read_thresh, settings->dma_write_thresh);
    printf("    dma panic threshold read: %d, write: %d\n", settings->dma_panic_read_thresh, settings->dma_panic_write_thresh);
    printf("    native kernel chunk size: %d bytes\n", dev->native_batch_len);
}

//=========================================================================
static int caribou_smi_get_smi_settings(caribou_smi_st *dev, struct smi_settings *settings, bool print)
{
    int ret = 0;

    ret = ioctl(dev->filedesc, BCM2835_SMI_IOC_GET_SETTINGS, settings);
    if (ret != 0)
    {
        ZF_LOGE("failed reading ioctl from smi fd (settings)");
        return -1;
    }

    ret = ioctl(dev->filedesc, SMI_STREAM_IOC_GET_NATIVE_BUF_SIZE, &dev->native_batch_len);
    if (ret != 0)
    {
        ZF_LOGE("failed reading native batch length, setting the default - this error is not fatal but we have wrong kernel drivers");
        dev->native_batch_len = (1024)*(1024)/2;
    }
    
    //printf("DEBUG: native batch len: %lu\n", dev->native_batch_len);

    if (print)
    {
        caribou_smi_print_smi_settings(dev, settings);
    }
    return ret;
}

//=========================================================================
static int caribou_smi_setup_settings (caribou_smi_st* dev, struct smi_settings *settings, bool print)
{
    settings->read_setup_time = 2;
    settings->read_strobe_time = 3;
    settings->read_hold_time = 1;
    settings->read_pace_time = 0;

    settings->write_setup_time = 3;
    settings->write_strobe_time = 2;
    settings->write_hold_time = 1;
    settings->write_pace_time = 1;

	// 8 bit on each transmission (4 TRX per sample)
    settings->data_width = SMI_WIDTH_8BIT;
	
	// Enable DMA
    settings->dma_enable = 1;
	
	// Whether or not to pack multiple SMI transfers into a single 32 bit FIFO word
    settings->pack_data = 1;
	
	// External DREQs enabled
    settings->dma_passthrough_enable = 1;
	
    // RX DREQ Threshold Level. 
    // A RX DREQ will be generated when the RX FIFO exceeds this threshold level. 
    // This will instruct an external AXI RX DMA to read the RX FIFO. 
    // If the DMA is set to perform burst reads, the threshold must ensure that there is 
    // sufficient data in the FIFO to satisfy the burst
    // Instruction: Lower is faster response
    settings->dma_read_thresh = 1;
    
    // TX DREQ Threshold Level. 
    // A TX DREQ will be generated when the TX FIFO drops below this threshold level. 
    // This will instruct an external AXI TX DMA to write more data to the TX FIFO.
    // Instruction: Higher is faster response
    settings->dma_write_thresh = 254;
    
    // RX Panic Threshold level.
    // A RX Panic will be generated when the RX FIFO exceeds this threshold level. 
    // This will instruct the AXI RX DMA to increase the priority of its bus requests.
    // Instruction: Lower is more aggressive
    settings->dma_panic_read_thresh = 16;
    
    // TX Panic threshold level.
    // A TX Panic will be generated when the TX FIFO drops below this threshold level. 
    // This will instruct the AXI TX DMA to increase the priority of its bus requests.
    // Instruction: Higher is more aggresive
    settings->dma_panic_write_thresh = 224;

    if (print)
    {
        caribou_smi_print_smi_settings(dev, settings);
    }

    if (ioctl(dev->filedesc, BCM2835_SMI_IOC_WRITE_SETTINGS, settings) != 0)
    {
        ZF_LOGE("failed writing ioctl to the smi fd (settings)");
        return -1;
    }
    
    // The SMI address line offsets (GPIO_SA2 direction / GPIO_SA3 channel) are
    // fixed by the FPGA fabric, so they are compile-time constants shared by the
    // driver and this library (SMI_STREAM_ADDR_DIR_OFFSET / SMI_STREAM_ADDR_CH_OFFSET
    // in kernel/smi_stream_dev.h). Nothing to push here anymore.

    return 0;
}

//=========================================================================
static void caribou_smi_anayze_smi_debug(caribou_smi_st* dev, uint8_t *data, size_t len)
{
    uint32_t error_counter_current = 0;
    int first_error = -1;
    uint32_t *values = (uint32_t*)data;

    //smi_utils_dump_hex(buffer, 12);

    if (dev->debug_mode == caribou_smi_lfsr)
    {
        for (size_t i = 0; i < len; i++)
        {
            if (data[i] != smi_utils_lfsr(dev->debug_data.last_correct_byte) || data[i] == 0)
            {
                if (first_error == -1) first_error = i;

                dev->debug_data.error_accum_counter ++;
                error_counter_current ++;
            }
            dev->debug_data.last_correct_byte = data[i];
        }
    }

    else if (dev->debug_mode == caribou_smi_push || dev->debug_mode == caribou_smi_pull)
    {
        for (size_t i = 0; i < len / 4; i++)
        {
            if (values[i] != CARIBOU_SMI_DEBUG_WORD)
            {
                if (first_error == -1) first_error = i * 4;

                dev->debug_data.error_accum_counter += 4;
                error_counter_current += 4;
            }
        }
    }

    dev->debug_data.cur_err_cnt = error_counter_current;
    dev->debug_data.bitrate = smi_calculate_performance(len, &dev->debug_data.last_time, dev->debug_data.bitrate);

    dev->debug_data.error_rate = dev->debug_data.error_rate * 0.9 + (double)(error_counter_current) / (double)(len) * 0.1;
    if (dev->debug_data.error_rate < 1e-8)
        dev->debug_data.error_rate = 0.0;
}

//=========================================================================
static void caribou_smi_print_debug_stats(caribou_smi_st* dev, uint8_t *buffer, size_t len)
{
    static unsigned int count = 0;

    count ++;
    if (count % 10 == 0)
    {
        printf("SMI DBG: ErrAccumCnt: %d, LastErrCnt: %d, ErrorRate: %.4g, bitrate: %.2f Mbps\n",
                dev->debug_data.error_accum_counter,
                dev->debug_data.cur_err_cnt,
                dev->debug_data.error_rate,
                dev->debug_data.bitrate);
    }
    //smi_utils_dump_hex(buffer, 16);
}

//=========================================================================
static int caribou_smi_rx_data_analyze(caribou_smi_st* dev,
                                uint8_t* data, size_t data_length,
                                caribou_smi_sample_complex_int16* samples_out,
                                caribou_smi_sample_meta* meta_offset)
{
    /*
     * The alignment check and the framing strip that used to happen here are
     * done in the kernel driver now (smi_stream_dev.c): read() only returns
     * whole, in-step samples with the payload already extracted, in the
     * software format of firmware/doc/DATA_FORMAT.md. A buffer without
     * framing is dropped by the driver with -EFAULT.
     */
    uint32_t *actual_samples = (uint32_t*)(data);
    caribou_smi_sample_complex_int16* cmplx_vec = samples_out;
    size_t i;

    // a special functionality for debug modes
    if (dev->debug_mode != caribou_smi_none)
    {
        caribou_smi_anayze_smi_debug(dev, data, data_length);
        return 0;
    }

    for (i = 0; i < data_length / CARIBOU_SMI_BYTES_PER_SAMPLE; i++)
    {
        uint32_t s = actual_samples[i];

        // framing was checked by the driver, so it is locked on every sample
        if (meta_offset) meta_offset[i].sync = 1;
        if (cmplx_vec)
        {
            cmplx_vec[i].i = (int16_t)(s & 0xffff);
            cmplx_vec[i].q = (int16_t)(s >> 16);
        }
    }

    return 0;
}
//=========================================================================
static int caribou_smi_poll(caribou_smi_st* dev, uint32_t timeout_num_millisec, smi_stream_direction_en dir)
{
    int ret = 0;
    struct pollfd fds;
    fds.fd = dev->filedesc;

    if (dir == smi_stream_dir_device_to_smi) fds.events = POLLIN;
    else if (dir == smi_stream_dir_smi_to_device) fds.events = POLLOUT;
    else return -1;

again:
    ret = poll(&fds, 1, timeout_num_millisec);
    if (ret == -1)
    {
        int error = errno;
        switch(error)
        {
            case EFAULT:
                ZF_LOGE("fds points outside the process's accessible address space");
                break;

            case EINTR:
            case EAGAIN:
                ZF_LOGD("SMI filedesc select error - caught an interrupting signal");
                goto again;
                break;

            case EINVAL:
                ZF_LOGE("The nfds value exceeds the RLIMIT_NOFILE value");
                break;

            case ENOMEM:
                ZF_LOGE("Unable to allocate memory for kernel data structures.");
                break;

            default: break;
        };
        return -1;
    }
    else if(ret == 0)
    {
        return 0;
    }

    if (fds.revents & (POLLERR | POLLHUP | POLLNVAL))
    {
        ZF_LOGE("SMI poll error, revents 0x%x", fds.revents);
        return -1;
    }

    return (fds.revents & (POLLIN | POLLOUT)) ? 1 : 0;
}
//=========================================================================
static int caribou_smi_timeout_write(caribou_smi_st* dev,
                            uint8_t* buffer,
                            size_t len,
                            uint32_t timeout_num_millisec)
{
    int res = caribou_smi_poll(dev, timeout_num_millisec, smi_stream_dir_smi_to_device);

    if (res < 0)
    {
        ZF_LOGD("poll error");
        return -1;
    }
    else if (res == 0)  // timeout
    {
        //ZF_LOGD("===> smi write fd timeout");
        return 0;
    }

    ssize_t w = write(dev->filedesc, buffer, len);

    if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        return 0;   /* poll said writable, driver took nothing: retry, not fail */
    if (w < 0)
    {
        ZF_LOGE("SMI write failed: %s", strerror(errno));
        return -1;
    }
    return (int) w;
}

//=========================================================================
static int caribou_smi_timeout_read(caribou_smi_st* dev,
                                uint8_t* buffer,
                                size_t len,
                                uint32_t timeout_num_millisec)
{
    // try reading the file
    int ret = read(dev->filedesc, buffer, len);
    if (ret < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
    {
        ZF_LOGE("SMI read failed: %s", strerror(errno));
        return -1;
    }
    if (ret <= 0)
    {    
        int res = caribou_smi_poll(dev, timeout_num_millisec, smi_stream_dir_device_to_smi);

        if (res < 0)
        {
            ZF_LOGD("poll error");
            return -1;
        }
        else if (res == 0)  // timeout
        {
            //ZF_LOGD("===> smi read fd timeout");
            return 0;
        }

        return read(dev->filedesc, buffer, len);
    }
    
    return ret;
}

//=========================================================================
void caribou_smi_setup_ios(caribou_smi_st* dev)
{
	// setup the addresses
    io_utils_set_gpio_mode(2, io_utils_alt_1);  // addr
    io_utils_set_gpio_mode(3, io_utils_alt_1);  // addr
	
	// Setup the bus I/Os
	// --------------------------------------------
	for (int i = 6; i <= 15; i++)
	{
		io_utils_set_gpio_mode(i, io_utils_alt_1);  // 8xData + SWE + SOE
	}
	
	io_utils_set_gpio_mode(24, io_utils_alt_1); // rwreq
	io_utils_set_gpio_mode(25, io_utils_alt_1); // rwreq
}

//=========================================================================
int caribou_smi_init(caribou_smi_st* dev,
                    void* context)
{
    char smi_file[] = "/dev/smi";
    struct smi_settings settings = {0};
    dev->read_temp_buffer = NULL;

    ZF_LOGD("initializing caribou_smi");

    // start from a defined state
    memset(dev, 0, sizeof(caribou_smi_st));

    // checking the loaded modules
    // --------------------------------------------
    /*if (caribou_smi_check_modules(true) < 0)
    {
        ZF_LOGE("Problem reloading SMI kernel modules");
        return -1;
    }*/

    // open the smi device file
    // --------------------------------------------
    int fd = open(smi_file, O_RDWR);
    if (fd < 0)
    {
        ZF_LOGE("couldn't open smi driver file '%s' (%s)", smi_file, strerror(errno));
        return -1;
    }
    dev->filedesc = fd;

    // Setup the bus I/Os
    // --------------------------------------------
    caribou_smi_setup_ios(dev);

    // Retrieve the current settings and modify
    // --------------------------------------------
    if (caribou_smi_get_smi_settings(dev, &settings, false) != 0)
    {
        caribou_smi_close (dev);
        return -1;
    }

    if (caribou_smi_setup_settings(dev, &settings, false) != 0)
    {
        caribou_smi_close (dev);
        return -1;
    }

    // Initialize temporary buffers
    // we add additional bytes to allow data synchronization corrections
    dev->read_temp_buffer = malloc (dev->native_batch_len + 1024);

    if (dev->read_temp_buffer == NULL)
    {
        ZF_LOGE("smi temporary buffers allocation failed");
        caribou_smi_close (dev);
        return -1;
    }
    memset(&dev->debug_data, 0, sizeof(caribou_smi_debug_data_st));

    dev->debug_mode = caribou_smi_none;
    dev->invert_iq = false;
    dev->sample_rate = CARIBOU_SMI_SAMPLE_RATE;
    dev->initialized = 1;

    return 0;
}

//=========================================================================
int caribou_smi_close (caribou_smi_st* dev)
{
    // release temporary buffers
    if (dev->read_temp_buffer) free(dev->read_temp_buffer);

    // close smi device file
    return close (dev->filedesc);
}

//=========================================================================
void caribou_smi_set_sample_rate(caribou_smi_st* dev, uint32_t sample_rate)
{
    if (sample_rate < 100000)
    {
        dev->sample_rate = 100000;
    }
    else if (sample_rate > CARIBOU_SMI_SAMPLE_RATE)
    {
        dev->sample_rate = CARIBOU_SMI_SAMPLE_RATE;
    }
    else
    {
        dev->sample_rate = sample_rate;
    }
}

//=========================================================================
void caribou_smi_set_debug_mode(caribou_smi_st* dev, caribou_smi_debug_mode_en mode)
{
    dev->debug_mode = mode;
}

//=========================================================================
void caribou_smi_invert_iq(caribou_smi_st* dev, bool invert)
{
    dev->invert_iq = invert;
}

//=========================================================================
static int caribou_smi_calc_read_timeout(uint32_t sample_rate, size_t len)
{
    uint32_t to_millisec = (2 * len * 1000) / sample_rate;
    if (to_millisec < 1) to_millisec = 1;
    return to_millisec * 2;
}

//=========================================================================
int caribou_smi_read(caribou_smi_st* dev, caribou_smi_channel_en channel,
                    caribou_smi_sample_complex_int16* samples,
                    caribou_smi_sample_meta* metadata,
                    size_t length_samples)
{
    caribou_smi_sample_complex_int16* sample_offset = samples;
    caribou_smi_sample_meta* meta_offset = metadata;
    size_t left_to_read = length_samples * CARIBOU_SMI_BYTES_PER_SAMPLE;        // in bytes
    size_t read_so_far = 0;                                                     // in samples
    uint32_t to_millisec = caribou_smi_calc_read_timeout(dev->sample_rate, dev->native_batch_len);
  
    while (left_to_read)
    {
        if (sample_offset) sample_offset = samples + read_so_far;
        if (meta_offset) meta_offset = metadata + read_so_far;

        // current_read_len in bytes
        size_t current_read_len = ((left_to_read > dev->native_batch_len) ? dev->native_batch_len : left_to_read);
        
        to_millisec = caribou_smi_calc_read_timeout(dev->sample_rate, current_read_len);
        int ret = caribou_smi_timeout_read(dev, dev->read_temp_buffer, current_read_len, to_millisec);
        if (ret < 0)
        {
            return -1;
        }
        else if (ret == 0)
        {
            ZF_LOGD("Reading timed-out");
            break;
        }
        else
        {
            caribou_smi_rx_data_analyze(dev, dev->read_temp_buffer, ret, sample_offset, meta_offset);

            // A special functionality for debug modes
            if (dev->debug_mode != caribou_smi_none)
            {
                caribou_smi_print_debug_stats(dev, dev->read_temp_buffer, ret);
                return -2;
            }
        }
        read_so_far += ret / CARIBOU_SMI_BYTES_PER_SAMPLE;
        left_to_read -= ret;
    }

    return read_so_far;
}

//=========================================================================
int caribou_smi_write(caribou_smi_st* dev, caribou_smi_channel_en channel,
                        caribou_smi_sample_complex_int16* samples, size_t length_samples)
{
    size_t left_to_write = length_samples * CARIBOU_SMI_BYTES_PER_SAMPLE;   // in bytes
    size_t written_so_far = 0;                                      // in samples

    uint32_t to_millisec = caribou_smi_calc_read_timeout(dev->sample_rate, left_to_write);
    if (to_millisec < 2) to_millisec = 2;

    smi_stream_state_en state = smi_stream_tx_channel;

    // apply the state
    if (caribou_smi_set_driver_streaming_state(dev, state) != 0)
    {
		printf("caribou_smi_set_driver_streaming_state -> Failed\n");
        return -1;
    }

    while (left_to_write)
    {
        // prepare the buffer
        caribou_smi_sample_complex_int16* sample_offset = samples + written_so_far;
        size_t current_write_len = (left_to_write > dev->native_batch_len) ? dev->native_batch_len : left_to_write;
		
        // make sure the written bytes length is a whole sample multiplication
        // if the number of remaining bytes is smaller than sample size -> finish;
        current_write_len &= 0xFFFFFFFC;
        if (!current_write_len) break;

        // no data formatting here anymore: the kernel driver puts the sync
        // marker on and masks the framing bits off, so the samples go to
        // write() as they are laid out in memory
        int ret = caribou_smi_timeout_write(dev, (uint8_t*)sample_offset, current_write_len, to_millisec);
        if (ret < 0)
        {
            return -1;
        }
        else if (ret == 0) break;

        written_so_far += ret / CARIBOU_SMI_BYTES_PER_SAMPLE;
        left_to_write -= ret;
    }

    return written_so_far;
}

//=========================================================================
size_t caribou_smi_get_native_batch_samples(caribou_smi_st* dev)
{
    //printf("DEBUG: native batch len: %lu\n", dev->native_batch_len / CARIBOU_SMI_BYTES_PER_SAMPLE);
    return (dev->native_batch_len / CARIBOU_SMI_BYTES_PER_SAMPLE);
}

//=========================================================================
int caribou_smi_flush_fifo(caribou_smi_st* dev)
{
    if (!dev) return -1;
    if (!dev->initialized) return -1;
    int ret = read(dev->filedesc, NULL, 0);
    if (ret != 0)
    {
        ZF_LOGE("failed flushing driver fifos");
        return -1;
    }
    return 0;
}
