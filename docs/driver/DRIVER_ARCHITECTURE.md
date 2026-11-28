# logic


# buffering (new logic)
The SMI device defines 3 bounce buffers.
The driver uses 2 bounce buffers for data, the last as a dump bin.

Each bounce buffer is split into 2 DMA buffer, so 4 DMA buffer in total
The driver keeps 2 transfer in flight, using the DMA buffer in a circular fashion.
The buffers are scheduled with a scatter-gather dma, reloaded with callbacks (interrupt).

The SMI device is loaded with MULTUPLIER*buffer size,
reloaded with a interrupt

## write path


userspace calls write
the kernel copies the buffer into kernelspace, into cached scratch memory
applies the framing
copies the scratch data into dma coherent memory.
when full block is ready and there is space: increase sg_index_head


write path initialization:
fill the ZERO buffer with zero
schedule the zero buffer 2 times.

index of buffers:
- sg_index_head: where the user writes
- sg_index_body: next buffer to be scheduled
- sg_index_tail: next buffer to finish transmission

at dma complete:
	if the just completed buffer index != ZERO buffer:
	   sg_index_tail++; // it just completed a real data buffer

	if sg_index_head > sg_index_body:
	   schedule buffer sg_index_body;
	   sg_index_body ++;
	else:
	   schedule zero buffer 

write:
check if (sg_index_head - sg_index_tail) < SMI_SG_BUF_COUNT.
	fill bounce buffer sg_index_head, increasing filled_bytes;
	once filled:
	   sg_index_head++;

## read path
schedule 2 data buffers for read.

at dma complete:
   if the just completed buffer index != ZERO buffer:
       filled_bytes of buffer sg_index_body = SMI_SG_CHUNK_SIZE
       sg_index_body++;
	   
    if (sg_index_head - sg_index_tail) < SMI_SG_BUF_COUNT:
	   schedule sg_index_head
	   sg_index_head++;
    else:
	   schedule ZERO buffer;
	   
read:

check if (sg_index_body > sg_index_tail)
    read from buffer sg_index_tail, reducing its filled_bytes
	once finished reading:
	    sg_index_tail++;

data is copied from dma memory to scratch memory
applied deframing
returned to userspace
