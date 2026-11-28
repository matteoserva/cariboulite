#pragma once
#include <SoapySDR/Device.hpp>
#include <SoapySDR/Logger.h>
#include <SoapySDR/Types.h>
#include <SoapySDR/Formats.hpp>
#include <stdexcept>
#include <thread>
#include <chrono>
#include <mutex>
#include <atomic>
#include <condition_variable>
#include <string>
#include <cstring>
#include <algorithm>
#include <atomic>

// the RX digital filters below the 200 kHz analog floor need the iir1 library;
// they are only built when the module is configured with USE_IIR=1
#ifdef CARIBOULITE_ENABLE_IIR
#include <Iir.h>
#endif

//#define ZF_LOG_LEVEL ZF_LOG_ERROR
#define ZF_LOG_LEVEL ZF_LOG_VERBOSE

#include "datatypes/circular_buffer.h"
#include "cariboulite_setup.h"
#include "cariboulite_radio.h"

#ifdef CARIBOULITE_ENABLE_IIR
#define DIG_FILT_ORDER		6
#endif

/* the native stream format is a pair of full range int16_t samples whose 3
 * least significant bits are always zero (see firmware/doc/DATA_FORMAT.md),
 * so one full scale sample is 32768 counts */
#define NATIVE_FULL_SCALE		(32768.0)
#define NATIVE_INT8_SHIFT		(8)

#pragma pack(1)
// associated with CS8 - total 2 bytes / element
typedef struct
{
	int8_t i;                       // LSB
	int8_t q;                       // MSB
} sample_complex_int8;

// associated with CS32 - total 8 bytes / element
typedef struct
{
	int32_t i;                      // LSB
	int32_t q;                      // MSB
} sample_complex_int32;

// associated with CF32 - total 8 bytes / element
typedef struct
{
	float i;                        // LSB
	float q;                        // MSB
} sample_complex_float;

// associated with CF64 - total 16 bytes / element
typedef struct
{
	double i;                       // LSB
	double q;                       // MSB
} sample_complex_double;
#pragma pack()

// The forward declared Stream Class
class SoapySDR::Stream 
{
public:
	enum CaribouliteFormat 
	{
		CARIBOULITE_FORMAT_FLOAT32	= 0,
		CARIBOULITE_FORMAT_INT16	= 1,
		CARIBOULITE_FORMAT_INT8	    = 2,
		CARIBOULITE_FORMAT_FLOAT64  = 3,
	};
	CaribouliteFormat format;
	
	enum DigitalFilterType
	{
		DigitalFilter_None = 0,
		DigitalFilter_20KHz,
		DigitalFilter_50KHz,
		DigitalFilter_100KHz,
		DigitalFilter_200KHz,
	};

public:
	Stream(cariboulite_radio_state_st *radio);
	~Stream();
	int Write(cariboulite_sample_complex_int16 *buffer, size_t num_samples, uint8_t* meta, long timeout_us);
	int Read(cariboulite_sample_complex_int16 *buffer, size_t num_samples, uint8_t *meta, long timeout_us);

	int ReadSamples(cariboulite_sample_complex_int16* buffer, size_t num_elements, long timeout_us);
	int ReadSamples(sample_complex_float* buffer, size_t num_elements, long timeout_us);
	int ReadSamples(sample_complex_double* buffer, size_t num_elements, long timeout_us);
	int ReadSamples(sample_complex_int8* buffer, size_t num_elements, long timeout_us);
	int ReadSamplesGen(void* buffer, size_t num_elements, long timeout_us);
    
    int WriteSamples(cariboulite_sample_complex_int16* buffer, size_t num_elements, long timeout_us);
	int WriteSamples(sample_complex_float* buffer, size_t num_elements, long timeout_us);
	int WriteSamples(sample_complex_double* buffer, size_t num_elements, long timeout_us);
	int WriteSamples(sample_complex_int8* buffer, size_t num_elements, long timeout_us);
	int WriteSamplesGen(void* buffer, size_t num_elements, long timeout_us);

	cariboulite_channel_dir_en getInnerStreamType(void);
    void setInnerStreamType(cariboulite_channel_dir_en dir);
	void setDigitalFilter(DigitalFilterType type);
	void setFilterSampleRate(float sample_rate);
	long stallMsLeft();
	int setFormat(const std::string &fmt);
	inline int readerThreadRunning() {return reader_thread_running;}
    void activateStream(int active) {stream_active = active;}
    
public:
    cariboulite_radio_state_st *radio;
    cariboulite_channel_dir_en native_dir;
    size_t mtu_size;
    std::thread *reader_thread;
    int stream_active;
    int reader_thread_running;
	circular_buffer<cariboulite_sample_complex_int16> *rx_queue;
    
	cariboulite_sample_complex_int16 *interm_native_buffer1;
    cariboulite_sample_complex_int16 *interm_native_buffer2;
    cariboulite_sample_meta* interm_native_meta;
	DigitalFilterType filterType;
	float filter_fs;
#ifdef CARIBOULITE_ENABLE_IIR
	Iir::Butterworth::LowPass<DIG_FILT_ORDER>* filter_i;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER>* filter_q;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt20_i;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt20_q;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt50_i;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt50_q;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt100_i;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt100_q;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt200_i;
	Iir::Butterworth::LowPass<DIG_FILT_ORDER> filt200_q;
#endif
	int read_err_logged;
	int stall_ms;
	std::chrono::steady_clock::time_point stall_ts;

public:
	size_t getMTUSizeElements(void);
};
