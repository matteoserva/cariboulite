#include "Cariboulite.hpp"
#include <byteswap.h>
#include <chrono>
#include <cmath>


#define NUM_BYTES_PER_CPLX_ELEM         ( sizeof(cariboulite_sample_complex_int16) )
#define NUM_NATIVE_MTUS_PER_QUEUE		( 10 )

// Undefine to also use TX
//#define USE_ASYNC                       ( 1 )
#define USE_ASYNC_OVERRIDE_WRITES       ( true )
#define USE_ASYNC_BLOCK_READS           ( true )

//=================================================================
// native <-> stream format conversions, see the NATIVE_FULL_SCALE comment
static inline int16_t native_clamp(const float v)
{
    if (v >= 32767.0f) return 32767;
    if (v <= -32768.0f) return (int16_t)-32768;
    return (int16_t)lrintf(v);
}

static inline int16_t native_clamp(const double v)
{
    if (v >= 32767.0) return 32767;
    if (v <= -32768.0) return (int16_t)-32768;
    return (int16_t)lrint(v);
}

static inline int16_t native_from_float(const float v) { return native_clamp(v * (float)NATIVE_FULL_SCALE); }
static inline int16_t native_from_double(const double v) { return native_clamp(v * NATIVE_FULL_SCALE); }
static inline int16_t native_from_int8(const int8_t v) { return (int16_t)((int)v << NATIVE_INT8_SHIFT); }
static inline float float_from_native(const int16_t v) { return (float)v / (float)NATIVE_FULL_SCALE; }
static inline double double_from_native(const int16_t v) { return (double)v / NATIVE_FULL_SCALE; }
static inline int8_t int8_from_native(const int16_t v) { return (int8_t)(v >> NATIVE_INT8_SHIFT); }

//=================================================================
void ReaderThread(SoapySDR::Stream* stream)
{
#if USE_ASYNC
    SoapySDR_logf(SOAPY_SDR_INFO, "Entering Reader Thread");
    
    while (stream->readerThreadRunning())
    {
        if (!stream->stream_active)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        
        int ret = cariboulite_radio_read_samples(stream->radio, 
                                                    stream->interm_native_buffer1, 
                                                    stream->interm_native_meta, 
                                                    stream->mtu_size);
        if (ret < 0)
        {
            if (ret == -1)
            {
                printf("reader thread failed to read SMI!\n");
            }
            // a special case for debug streams which are not
            // taken care of in the soapy front-end (ret = -2)
            ret = 0;
        }
        
        if (ret) stream->rx_queue->put(stream->interm_native_buffer1, ret);
    }
    
    SoapySDR_logf(SOAPY_SDR_INFO, "Leaving Reader Thread");
#endif //USE_ASYNC
}

//=================================================================
SoapySDR::Stream::Stream(cariboulite_radio_state_st *radio)
{
    // init pointers
    reader_thread = NULL;
    rx_queue = NULL;
    interm_native_buffer1 = NULL;
    interm_native_buffer2 = NULL;
    interm_native_meta = NULL;
    #ifdef CARIBOULITE_ENABLE_IIR
    filter_i = NULL;
	filter_q = NULL;
    #endif
    stream_active = 0;
    read_err_logged = 0;
    stall_ms = 0;
    
    // stream init
    this->radio = radio;
    mtu_size = getMTUSizeElements();
    
    SoapySDR_logf(SOAPY_SDR_INFO, "Creating SampleQueue MTU: %d I/Q samples (%d bytes)", 
				mtu_size, mtu_size * sizeof(cariboulite_sample_complex_int16));

    #if USE_ASYNC
        rx_queue = new circular_buffer<cariboulite_sample_complex_int16>(mtu_size * NUM_NATIVE_MTUS_PER_QUEUE, 
                                                                         USE_ASYNC_OVERRIDE_WRITES, 
                                                                         USE_ASYNC_BLOCK_READS);
        interm_native_buffer1 = new cariboulite_sample_complex_int16[mtu_size];
    #endif //USE_ASYNC

	format = CARIBOULITE_FORMAT_INT16;

	// a buffer for conversion between native and emulated formats
	interm_native_buffer2 = new cariboulite_sample_complex_int16[mtu_size];
    interm_native_meta = new cariboulite_sample_meta[mtu_size];
    
	filterType = DigitalFilter_None;
	#ifdef CARIBOULITE_ENABLE_IIR
	// digital filters are designed on selection, at the current sample rate
	filter_fs = 4e6;
	#endif

    #if USE_ASYNC
        reader_thread_running = 1;
        stream_active = 0;
        reader_thread = new std::thread(ReaderThread, this);
    #endif //USE_ASYNC
}

//=================================================================
SoapySDR::Stream::~Stream()
{
    filterType = DigitalFilter_None;
	#ifdef CARIBOULITE_ENABLE_IIR
	filter_i = NULL;
	filter_q = NULL;
	#endif
    
    #if USE_ASYNC
        stream_active = 0;
        reader_thread_running = 0;
        reader_thread->join();
        if (reader_thread) delete reader_thread;
        if (interm_native_buffer1) delete[] interm_native_buffer1;
        if (rx_queue) delete rx_queue;
    #endif //USE_ASYNC
    
    if (interm_native_buffer2) delete[] interm_native_buffer2;
    if (interm_native_meta) delete[] interm_native_meta;
}

//=================================================================
size_t SoapySDR::Stream::getMTUSizeElements(void)
{
    return cariboulite_radio_get_native_mtu_size_samples(radio);
}

//=================================================================
void SoapySDR::Stream::setDigitalFilter(DigitalFilterType type)
{
#ifndef CARIBOULITE_ENABLE_IIR
    (void)type;
    filterType = DigitalFilter_None;
#else
	float cutoff_hz = 0;

	switch (type)
	{
		case DigitalFilter_20KHz: cutoff_hz = 10e3; filter_i = &filt20_i; filter_q = &filt20_q; break;
		case DigitalFilter_50KHz: cutoff_hz = 25e3; filter_i = &filt50_i; filter_q = &filt50_q; break;
		case DigitalFilter_100KHz: cutoff_hz = 50e3; filter_i = &filt100_i; filter_q = &filt100_q; break;
		case DigitalFilter_200KHz: cutoff_hz = 100e3; filter_i = &filt200_i; filter_q = &filt200_q; break;
		case DigitalFilter_None:
		default:
			filterType = DigitalFilter_None;
			filter_i = NULL;
			filter_q = NULL;
			return;
	}

	// the cutoff is half the nominal bandwidth of the selected filter
	filter_i->setup(filter_fs, cutoff_hz);
	filter_q->setup(filter_fs, cutoff_hz);
	filter_i->reset();
	filter_q->reset();
	filterType = type;
#endif
}

//=================================================================
long SoapySDR::Stream::stallMsLeft()
{
    if (stall_ms <= 0) return 0;
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - stall_ts).count();
    return (elapsed >= stall_ms) ? 0 : (long)(stall_ms - elapsed);
}

//=================================================================
void SoapySDR::Stream::setFilterSampleRate(float sample_rate)
{
    if (sample_rate <= 0) return;
    filter_fs = sample_rate;
    setDigitalFilter(filterType);
}



//=================================================================
cariboulite_channel_dir_en SoapySDR::Stream::getInnerStreamType(void)
{
	return native_dir;
}

//=================================================================
void SoapySDR::Stream::setInnerStreamType(cariboulite_channel_dir_en direction)
{
    native_dir = direction;
}

//=================================================================
int SoapySDR::Stream::setFormat(const std::string &fmt)
{
	if (!fmt.compare(SOAPY_SDR_CS16))
		format = CARIBOULITE_FORMAT_INT16;
	else if (!fmt.compare(SOAPY_SDR_CS8))
		format = CARIBOULITE_FORMAT_INT8;
	else if (!fmt.compare(SOAPY_SDR_CF32))
		format = CARIBOULITE_FORMAT_FLOAT32;
	else if (!fmt.compare(SOAPY_SDR_CF64))
		format = CARIBOULITE_FORMAT_FLOAT64;
	else
	{
		return -1;
	}
	return 0;
}

//=================================================================
int SoapySDR::Stream::Write(cariboulite_sample_complex_int16 *buffer, size_t num_samples, uint8_t* meta, long timeout_us)
{
	return cariboulite_radio_write_samples(radio, buffer, num_samples);
}

//=================================================================
// the write timeout of the caller is enforced here: the SMI write may come back
// short whenever the dma ring is momentarily full, and the samples left over
// must be retried instead of dropped, otherwise the driver fills the gap with
// zeros and only the carrier is left on air
static inline long write_left_us(const std::chrono::steady_clock::time_point& deadline)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
                deadline - std::chrono::steady_clock::now()).count();
}

// one line per second about what really reaches the radio: a producer slower
// than the stream rate leaves the dma ring empty, and the driver then sends its
// zero buffer, which is what makes a correctly configured TX look weak on air
static void tx_level_report(cariboulite_sample_complex_int16 *buffer, size_t n, int short_writes)
{
    static size_t count = 0, peak = 0, shorts = 0;
    static double sumsq = 0;
    static std::chrono::steady_clock::time_point ts = std::chrono::steady_clock::now();

    for (size_t i = 0; i < n; i++)
    {
        int i1 = buffer[i].i < 0 ? -buffer[i].i : buffer[i].i;
        int q1 = buffer[i].q < 0 ? -buffer[i].q : buffer[i].q;
        if ((size_t)i1 > peak) peak = i1;
        if ((size_t)q1 > peak) peak = q1;
        sumsq += (double)buffer[i].i * buffer[i].i + (double)buffer[i].q * buffer[i].q;
    }
    count += n;
    shorts += short_writes;

    long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - ts).count();
    if (ms < 1000)
        return;

    double rms = count ? std::sqrt(sumsq / (2.0 * (double)count)) : 0.0;
    SoapySDR_logf(SOAPY_SDR_INFO, "TX data: %.0f samples/s, peak %lu, rms %.0f, short writes %lu",
                  (double)count * 1000.0 / (double)ms, peak, rms, shorts);
    count = 0; peak = 0; sumsq = 0; shorts = 0;
    ts = std::chrono::steady_clock::now();
}

//=================================================================
int SoapySDR::Stream::WriteSamples(cariboulite_sample_complex_int16* buffer, size_t num_elements, long timeout_us)
{
    // a stopped stream must not reach the device: the lib write restarts the smi
    // transfer, which would then run with no producer behind it
    if (!stream_active) return SOAPY_SDR_TIMEOUT;

    std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + std::chrono::microseconds(timeout_us < 0 ? 0 : timeout_us);
    size_t done = 0;

    while (done < num_elements)
    {
        long left_us = write_left_us(deadline);
        if (left_us <= 0) break;

        int ret = cariboulite_radio_write_samples(radio, buffer + done, num_elements - done);
        if (ret < 0)
        {
            SoapySDR_logf(SOAPY_SDR_ERROR, "SMI write failed (%d)", ret);
            return done ? (int)done : SOAPY_SDR_STREAM_ERROR;
        }
        if (ret > 0)
            tx_level_report(buffer + done, (size_t)ret, 0);
        else
            tx_level_report(buffer, 0, 1);
        if (ret == 0)
        {
            // nothing accepted within the lib window: give the ring a chance to
            // drain and retry, until the caller timeout expires
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        done += ret;
    }

    return done ? (int)done : SOAPY_SDR_TIMEOUT;
}

//=================================================================
// the converted formats are handed over in pieces no bigger than the mtu, with
// the caller deadline kept across the pieces, so that a request larger than the
// mtu is not cut short without a word to the client
//=================================================================
int SoapySDR::Stream::WriteSamples(sample_complex_float* buffer, size_t num_elements, long timeout_us)
{
    if (!stream_active) return SOAPY_SDR_TIMEOUT;
    std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + std::chrono::microseconds(timeout_us < 0 ? 0 : timeout_us);
    size_t done = 0;

    while (done < num_elements)
    {
        long left_us = write_left_us(deadline);
        if (left_us <= 0) break;

        size_t piece = std::min(num_elements - done, mtu_size);
        for (size_t i = 0; i < piece; i++)
        {
            interm_native_buffer2[i].i = native_from_float(buffer[done + i].i);
            interm_native_buffer2[i].q = native_from_float(buffer[done + i].q);
        }

        int ret = WriteSamples(interm_native_buffer2, piece, left_us);
        if (ret <= 0) return done ? (int)done : ret;
        done += ret;
    }

    return done ? (int)done : SOAPY_SDR_TIMEOUT;
}

//=================================================================
int SoapySDR::Stream::WriteSamples(sample_complex_double* buffer, size_t num_elements, long timeout_us)
{
    if (!stream_active) return SOAPY_SDR_TIMEOUT;
    std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + std::chrono::microseconds(timeout_us < 0 ? 0 : timeout_us);
    size_t done = 0;

    while (done < num_elements)
    {
        long left_us = write_left_us(deadline);
        if (left_us <= 0) break;

        size_t piece = std::min(num_elements - done, mtu_size);
        for (size_t i = 0; i < piece; i++)
        {
            interm_native_buffer2[i].i = native_from_double(buffer[done + i].i);
            interm_native_buffer2[i].q = native_from_double(buffer[done + i].q);
        }

        int ret = WriteSamples(interm_native_buffer2, piece, left_us);
        if (ret <= 0) return done ? (int)done : ret;
        done += ret;
    }

    return done ? (int)done : SOAPY_SDR_TIMEOUT;
}


//=================================================================
int SoapySDR::Stream::WriteSamples(sample_complex_int8* buffer, size_t num_elements, long timeout_us)
{
    if (!stream_active) return SOAPY_SDR_TIMEOUT;
    std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + std::chrono::microseconds(timeout_us < 0 ? 0 : timeout_us);
    size_t done = 0;

    while (done < num_elements)
    {
        long left_us = write_left_us(deadline);
        if (left_us <= 0) break;

        size_t piece = std::min(num_elements - done, mtu_size);
        for (size_t i = 0; i < piece; i++)
        {
            interm_native_buffer2[i].i = native_from_int8(buffer[done + i].i);
            interm_native_buffer2[i].q = native_from_int8(buffer[done + i].q);
        }

        int ret = WriteSamples(interm_native_buffer2, piece, left_us);
        if (ret <= 0) return done ? (int)done : ret;
        done += ret;
    }

    return done ? (int)done : SOAPY_SDR_TIMEOUT;
}

//=================================================================
int SoapySDR::Stream::WriteSamplesGen(void* buffer, size_t num_elements, long timeout_us)
{
	switch (format)
	{
		case CARIBOULITE_FORMAT_FLOAT32: return WriteSamples((sample_complex_float*)buffer, num_elements, timeout_us); break;
	    case CARIBOULITE_FORMAT_INT16: return WriteSamples((cariboulite_sample_complex_int16*)buffer, num_elements, timeout_us); break;
	    case CARIBOULITE_FORMAT_INT8: return WriteSamples((sample_complex_int8*)buffer, num_elements, timeout_us); break;
	    case CARIBOULITE_FORMAT_FLOAT64: return WriteSamples((sample_complex_double*)buffer, num_elements, timeout_us); break;
		default: return WriteSamples((cariboulite_sample_complex_int16*)buffer, num_elements, timeout_us); break;
	}
	return 0;
}
//=================================================================
int SoapySDR::Stream::Read(cariboulite_sample_complex_int16 *buffer, size_t num_samples, uint8_t *meta, long timeout_us)
{
    #if USE_ASYNC
        return rx_queue->get(buffer, num_samples, timeout_us);
    #else                                                        // caribou_smi_sample_meta not defined...
        int ret = cariboulite_radio_read_samples(radio, buffer, (cariboulite_sample_meta*)meta, num_samples);
        if (ret < 0)
        {
            if (ret == -1)
            {
                if (!read_err_logged)
                {
                    read_err_logged = 1;
                    SoapySDR_logf(SOAPY_SDR_ERROR, "SMI read failed: the rx transfer is not running");
                }
                // back off instead of hammering the device while the transfer is gone
                stall_ms = stall_ms ? (stall_ms < 1000 ? stall_ms * 2 : 1000) : 100;
                stall_ts = std::chrono::steady_clock::now();
            }
            // a special case for debug streams which are not
            // taken care of in the soapy front-end (ret = -2)
            return (ret == -2) ? 0 : SOAPY_SDR_TIMEOUT;
        }
        stall_ms = 0;
        return ret;
    #endif //USE_ASYNC
}

//=================================================================
int SoapySDR::Stream::ReadSamples(cariboulite_sample_complex_int16* buffer, size_t num_elements, long timeout_us)
{
    int res = Read(buffer, num_elements, NULL, timeout_us);
    if (res < 0)
    {
        //SoapySDR_logf(SOAPY_SDR_ERROR, "Reading %d elements failed from queue", num_elements); 
        return res;
    }
    
	#ifdef CARIBOULITE_ENABLE_IIR
	if (filterType != DigitalFilter_None && filter_i != NULL && filter_q != NULL)
	{
		for (int i = 0; i < res; i++)
		{
			buffer[i].i = native_clamp(filter_i->filter((float)buffer[i].i));
			buffer[i].q = native_clamp(filter_q->filter((float)buffer[i].q));
		}
	}
	#endif

    return res;  
}

//=================================================================
int SoapySDR::Stream::ReadSamples(sample_complex_float* buffer, size_t num_elements, long timeout_us)
{
    num_elements = num_elements > mtu_size ? mtu_size : num_elements;

    // read out the native data type
    int res = ReadSamples(interm_native_buffer2, num_elements, timeout_us);
    if (res < 0)
    {
        return res;
    }

    for (int i = 0; i < res; i++)
    {
        buffer[i].i = float_from_native(interm_native_buffer2[i].i);
        buffer[i].q = float_from_native(interm_native_buffer2[i].q);
    }
    return res;
}

//=================================================================
int SoapySDR::Stream::ReadSamples(sample_complex_double* buffer, size_t num_elements, long timeout_us)
{
    num_elements = num_elements > mtu_size ? mtu_size : num_elements;

    // read out the native data type
    int res = ReadSamples(interm_native_buffer2, num_elements, timeout_us);
    if (res < 0)
    {
        return res;
    }

    for (int i = 0; i < res; i++)
    {
        buffer[i].i = double_from_native(interm_native_buffer2[i].i);
        buffer[i].q = double_from_native(interm_native_buffer2[i].q);
    }

    return res;
}

//=================================================================
int SoapySDR::Stream::ReadSamples(sample_complex_int8* buffer, size_t num_elements, long timeout_us)
{
    num_elements = num_elements > mtu_size ? mtu_size : num_elements;

    // read out the native data type
    int res = ReadSamples(interm_native_buffer2, num_elements, timeout_us);
    if (res < 0)
    {
        return res;
    }

    for (int i = 0; i < res; i++)
    {
        buffer[i].i = int8_from_native(interm_native_buffer2[i].i);
        buffer[i].q = int8_from_native(interm_native_buffer2[i].q);
    }

    return res;
}

//=================================================================
int SoapySDR::Stream::ReadSamplesGen(void* buffer, size_t num_elements, long timeout_us)
{
    //printf("reading ne=%d\n", num_elements);
	switch (format)
	{
		case CARIBOULITE_FORMAT_FLOAT32: return ReadSamples((sample_complex_float*)buffer, num_elements, timeout_us); break;
	    case CARIBOULITE_FORMAT_INT16: return ReadSamples((cariboulite_sample_complex_int16*)buffer, num_elements, timeout_us); break;
	    case CARIBOULITE_FORMAT_INT8: return ReadSamples((sample_complex_int8*)buffer, num_elements, timeout_us); break;
	    case CARIBOULITE_FORMAT_FLOAT64: return ReadSamples((sample_complex_double*)buffer, num_elements, timeout_us); break;
		default: return ReadSamples((cariboulite_sample_complex_int16*)buffer, num_elements, timeout_us); break;
	}
	return 0;
}