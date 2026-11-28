#include "Cariboulite.hpp"
#include "cariboulite_config_default.h"
#include <chrono>

//========================================================
/*!
* Query a list of the available stream formats.
* \param direction the channel direction RX or TX
* \param channel an available channel on the device
* \return a list of allowed format strings. See setupStream() for the format syntax.
*/
std::vector<std::string> Cariboulite::getStreamFormats(const int direction, const size_t channel) const
{
    std::vector<std::string> formats;
    formats.push_back(SOAPY_SDR_CS16);
    formats.push_back(SOAPY_SDR_CS8);
    formats.push_back(SOAPY_SDR_CF32);
    formats.push_back(SOAPY_SDR_CF64);
	return formats;
}

//========================================================
/*!
* Get the hardware's native stream format for this channel.
* This is the format used by the underlying transport layer,
* and the direct buffer access API calls (when available).
* \param direction the channel direction RX or TX
* \param channel an available channel on the device
* \param [out] fullScale the maximum possible value
* \return the native stream buffer format string
*/
std::string Cariboulite::getNativeStreamFormat(const int direction, const size_t channel, double &fullScale) const
{
    fullScale = NATIVE_FULL_SCALE;
    return SOAPY_SDR_CS16;
}

//========================================================
/*!
* Query the argument info description for stream args.
* \param direction the channel direction RX or TX
* \param channel an available channel on the device
* \return a list of argument info structures
*/
SoapySDR::ArgInfoList Cariboulite::getStreamArgsInfo(const int direction, const size_t channel) const
{
	SoapySDR::ArgInfoList streamArgs;
	return streamArgs;
}

//========================================================
/*!
* Initialize a stream given a list of channels and stream arguments.
* The implementation may change switches or power-up components.
* All stream API calls should be usable with the new stream object
* after setupStream() is complete, regardless of the activity state.
*
* The API allows any number of simultaneous TX and RX streams, but many dual-channel
* devices are limited to one stream in each direction, using either one or both channels.
* This call will throw an exception if an unsupported combination is requested,
* or if a requested channel in this direction is already in use by another stream.
*
* When multiple channels are added to a stream, they are typically expected to have
* the same sample rate. See setSampleRate().
*
* \param direction the channel direction (`SOAPY_SDR_RX` or `SOAPY_SDR_TX`)
* \param format A string representing the desired buffer format in read/writeStream()
* \parblock
*
* The first character selects the number type:
*   - "C" means complex
*   - "F" means floating point
*   - "S" means signed integer
*   - "U" means unsigned integer
*
* The type character is followed by the number of bits per number (complex is 2x this size per sample)
*
*  Example format strings:
*   - "CF32" -  complex float32 (8 bytes per element)
*   - "CS16" -  complex int16 (4 bytes per element)
*   - "CS12" -  complex int12 (3 bytes per element)
*   - "CS4" -  complex int4 (1 byte per element)
*   - "S32" -  int32 (4 bytes per element)
*   - "U8" -  uint8 (1 byte per element)
*
* \endparblock
* \param channels a list of channels or empty for automatic.
* \param args stream args or empty for defaults.
* \parblock
*
*   Recommended keys to use in the args dictionary:
*    - "WIRE" - format of the samples between device and host
* \endparblock
* \return an opaque pointer to a stream handle.
* \parblock
*
* The returned stream is not required to have internal locking, and may not be used
* concurrently from multiple threads.
* \endparblock
*/
SoapySDR::Stream *Cariboulite::setupStream(const int direction, 
                            const std::string &format, 
                            const std::vector<size_t> &channels, 
                            const SoapySDR::Kwargs &args)
{
    // stream is already pre-allocated (both for TX and RX)
    SoapySDR_logf(SOAPY_SDR_INFO, "setupStream: dir= %s, format= %s", 
                                direction == SOAPY_SDR_TX ? "TX" : "RX", 
								format.c_str());

	// configure the stream
	if (stream->setFormat(format) != 0)
	{
		SoapySDR_logf(SOAPY_SDR_ERROR, "the specified format %s is not supported", format.c_str());
        throw std::runtime_error( "setupStream invalid format " + format );
	}

    stream->setInnerStreamType(direction == SOAPY_SDR_TX ? cariboulite_channel_dir_tx : cariboulite_channel_dir_rx);
    
    // Default: CW Output -> OFF
	cariboulite_radio_set_cw_outputs(radio, false, false);

    // Check if args has CW Output -> ON/OFF
    for(auto it = args.cbegin(); it != args.cend(); ++it)
    {   
        if(!it->first.compare("CW") && !it->second.compare("1")) // "CW=1"
        { // SET CW ON
            SoapySDR_logf(SOAPY_SDR_INFO, "CW Output: ON\n");
            cariboulite_radio_set_cw_outputs(radio, false, true);
        }
        else if(!it->first.compare("CW") && !it->second.compare("0")) // "CW=0"
        { // SET CW OFF
            SoapySDR_logf(SOAPY_SDR_INFO, "CW Output: OFF\n");
            cariboulite_radio_set_cw_outputs(radio, false, false);
        }
    }

    // stop a transfer left over from this session, never from another one
    if (stream->stream_active)
        cariboulite_radio_activate_channel(radio, stream->getInnerStreamType(), false);
    return stream;
}

//========================================================
/*!
     * Close an open stream created by setupStream
     * The implementation may change switches or power-down components.
     * \param stream the opaque pointer to a stream handle
     */
void Cariboulite::closeStream(SoapySDR::Stream *stream)
{
    // the session bookkeeping is owed even after the stream was deactivated,
    // and the channel has to go off in all cases
    bool was_active = stream->stream_active != 0;
    {
        std::lock_guard<std::mutex> lock(SoapyCaribouliteSession::sessionMutex);
        if (was_active && SoapyCaribouliteSession::activeStreams > 0) SoapyCaribouliteSession::activeStreams--;
    }
    stream->activateStream(0);
    cariboulite_radio_activate_channel(radio, stream->getInnerStreamType(), false);
}

//========================================================
/*!
     * Get the stream's maximum transmission unit (MTU) in number of elements.
     * The MTU specifies the maximum payload transfer in a stream operation.
     * This value can be used as a stream buffer allocation size that can
     * best optimize throughput given the underlying stream implementation.
     *
     * \param stream the opaque pointer to a stream handle
     * \return the MTU in number of stream elements (never zero)
     */
size_t Cariboulite::getStreamMTU(SoapySDR::Stream *stream) const
{
    return cariboulite_radio_get_native_mtu_size_samples((cariboulite_radio_state_st*)radio);
}


//========================================================
/*!
     * Activate a stream.
     * Call activate to prepare a stream before using read/write().
     * The implementation control switches or stimulate data flow.
     *
     * The timeNs is only valid when the flags have SOAPY_SDR_HAS_TIME.
     * The numElems count can be used to request a finite burst size.
     * The SOAPY_SDR_END_BURST flag can signal end on the finite burst.
     * Not all implementations will support the full range of options.
     * In this case, the implementation returns SOAPY_SDR_NOT_SUPPORTED.
     *
     * \param stream the opaque pointer to a stream handle
     * \param flags optional flag indicators about the stream
     * \param timeNs optional activation time in nanoseconds
     * \param numElems optional element count for burst control
     * \return 0 for success or error code on failure
     */
int Cariboulite::activateStream(SoapySDR::Stream *stream,
                                    const int flags,
                                    const long long timeNs,
                                    const size_t numElems)
{
    if (!stream->stream_active)
    {
        std::lock_guard<std::mutex> lock(SoapyCaribouliteSession::sessionMutex);
        if (SoapyCaribouliteSession::activeStreams > 0)
            SoapySDR_logf(SOAPY_SDR_WARNING, "another session is already streaming: "
                                "the CaribouLite datapath carries a single stream");
        SoapyCaribouliteSession::activeStreams++;
    }
    stream->read_err_logged = 0;
    stream->stall_ms = 0;
    stream->activateStream(1);
    int ret = cariboulite_radio_activate_channel(radio, stream->getInnerStreamType(), true);
    if (stream->getInnerStreamType() == cariboulite_channel_dir_tx)
    {
        int actual_dbm = 0;
        cariboulite_radio_sample_rate_en mfs = cariboulite_radio_rx_sample_rate_4000khz;
        cariboulite_radio_f_cut_en mfcut = cariboulite_radio_rx_f_cut_half_fs;
        cariboulite_radio_tx_cut_off_en mbw = cariboulite_radio_tx_cut_off_1000khz;
        float mbw_hz = 0;
        cariboulite_radio_get_tx_power(radio, &actual_dbm);
        cariboulite_radio_get_tx_samp_cutoff(radio, &mfs, &mfcut);
        cariboulite_radio_get_tx_bandwidth(radio, &mbw);
        cariboulite_radio_get_tx_bandwidth_flt(radio, &mbw_hz);
        SoapySDR_logf(SOAPY_SDR_INFO,
            "TX on: %s channel, %.0f Hz, %.0f sps, PA at %d dBm (requested %d), "
            "modem fs %d f_cut %d analog_bw %d (%.0f Hz)",
            radio->type == cariboulite_channel_s1g ? "S1G" : "HiF",
            radio->requested_rf_frequency, getSampleRate(SOAPY_SDR_TX, 0),
            actual_dbm, radio->tx_power, (int)mfs, (int)mfcut, (int)mbw, mbw_hz);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (ret != 0)
        SoapySDR_logf(SOAPY_SDR_WARNING, "activateStream: activate_channel failed (%d)", ret);
    return ret;
}

//========================================================
/*!
     * Deactivate a stream.
     * Call deactivate when not using using read/write().
     * The implementation control switches or halt data flow.
     *
     * The timeNs is only valid when the flags have SOAPY_SDR_HAS_TIME.
     * Not all implementations will support the full range of options.
     * In this case, the implementation returns SOAPY_SDR_NOT_SUPPORTED.
     *
     * \param stream the opaque pointer to a stream handle
     * \param flags optional flag indicators about the stream
     * \param timeNs optional deactivation time in nanoseconds
     * \return 0 for success or error code on failure
     */
int Cariboulite::deactivateStream(SoapySDR::Stream *stream, const int flags, const long long timeNs)
{
    if (stream->stream_active)
    {
        std::lock_guard<std::mutex> lock(SoapyCaribouliteSession::sessionMutex);
        if (SoapyCaribouliteSession::activeStreams > 0) SoapyCaribouliteSession::activeStreams--;
    }
    stream->activateStream(0);
	return cariboulite_radio_activate_channel(radio, stream->getInnerStreamType(), false);
}

//========================================================
/*!
     * Read elements from a stream for reception.
     * This is a multi-channel call, and buffs should be an array of void *,
     * where each pointer will be filled with data from a different channel.
     *
     * **Client code compatibility:**
     * The readStream() call should be well defined at all times,
     * including prior to activation and after deactivation.
     * When inactive, readStream() should implement the timeout
     * specified by the caller and return SOAPY_SDR_TIMEOUT.
     *
     * \param stream the opaque pointer to a stream handle
     * \param buffs an array of void* buffers num chans in size
     * \param numElems the number of elements in each buffer 
     *                  (number of samples - for us its 4 bytes per sample)
     * \param flags optional flag indicators about the result
     * \param timeNs the buffer's timestamp in nanoseconds
     * \param timeoutUs the timeout in microseconds
     * \return the number of elements read per buffer or error code
     */
int Cariboulite::readStream(
            SoapySDR::Stream *stream,
            void * const *buffs,
            const size_t numElems,
            int &flags,
            long long &timeNs,
            const long timeoutUs)
{
	// Verify that it is an RX stream
    if (stream->getInnerStreamType() != cariboulite_channel_dir_rx)
    {
        return SOAPY_SDR_NOT_SUPPORTED;
    }

    // an inactive stream must not touch the device: wait out the timeout
    if (!stream->stream_active)
    {
        auto start = std::chrono::steady_clock::now();
        while (!stream->stream_active &&
               std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count() < timeoutUs)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (!stream->stream_active)
        {
            return SOAPY_SDR_TIMEOUT;
        }
    }

    // backoff window after a device read error: keep off the SMI
    long stall = stream->stallMsLeft();
    if (stall > 0)
    {
        long wait_ms = timeoutUs / 1000;
        std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms > 0 ? std::min(stall, wait_ms) : stall));
        return SOAPY_SDR_TIMEOUT;
    }

    return stream->ReadSamplesGen((void*)buffs[0], numElems, timeoutUs);
}

//========================================================
/*!
     * Write elements to a stream for transmission.
     * This is a multi-channel call, and buffs should be an array of void *,
     * where each pointer will be filled with data from a different channel.
     *
     * **Client code compatibility:**
     * Client code relies on writeStream() for proper back-pressure
     * he writeStream() implementation must enforce the timeout such that the 
     * call blocks until space becomes available or timeout expiration.
     *
     * \param stream the opaque pointer to a stream handle
     * \param buffs an array of void* buffers num chans in size
     * \param numElems the number of elements in each buffer 
     *                  (number of samples - for us its 4 bytes per sample)
     * \param flags optional flag indicators about the result
     * \param timeNs the buffer's timestamp in nanoseconds
     * \param timeoutUs the timeout in microseconds
     * \return the number of elements written per buffer or error
     */
int Cariboulite::writeStream(
            SoapySDR::Stream *stream,
            const void * const *buffs, // const void* !!
            const size_t numElems,
            int &flags,
            const long long timeNs, // const long long !!
            const long timeoutUs)
{
	// Verify that it is an TX stream
    if (stream->getInnerStreamType() != cariboulite_channel_dir_tx)
    {
        return SOAPY_SDR_NOT_SUPPORTED;
    }

    // an inactive stream must not touch the device: the lib write restarts the
    // smi transfer, which then runs with no producer and transmits only zeros
    if (!stream->stream_active)
    {
        auto start = std::chrono::steady_clock::now();
        while (!stream->stream_active &&
               std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count() < timeoutUs)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (!stream->stream_active)
        {
            static int inactive_warn = 0;
            if (inactive_warn < 3)
            {
                SoapySDR_logf(SOAPY_SDR_WARNING,
                    "writeStream: stream inactive, %lu elements dropped", (unsigned long)numElems);
                inactive_warn++;
            }
            return SOAPY_SDR_TIMEOUT;
        }
    }

    return stream->WriteSamplesGen((void*)buffs[0], numElems, timeoutUs);
}