/*
 * rx_test - standalone CaribouLite RX streaming utility
 *
 * The receive-side twin of tx_test. Built as a self-contained tool (the
 * needed C part of libcariboulite is compiled from the source tree). Note:
 *   - NO FPGA programming: the tool assumes the FPGA is already
 *     configured and verifies it through the ICE40 CDONE pin before
 *     doing anything (use the flash_fpga tool to program it).
 *   - received samples go OUT to the binary complex int16 interleaved
 *     I/Q file given as the positional argument, or to stdout when that
 *     argument is '-' (the default) - the exact mirror of tx_test taking
 *     its samples from stdin.
 *
 * stdout carries samples only: every human-readable byte (zf_log and the
 * periodic statistics line) goes to stderr, so
 *
 *      rx_test -c 1 -f 433125000 | <consumer>
 *
 * stays a clean sample stream.
 */

#ifndef ZF_LOG_LEVEL
    #define ZF_LOG_LEVEL ZF_LOG_INFO
#endif

#define ZF_LOG_DEF_SRCLOC ZF_LOG_SRCLOC_LONG
#define ZF_LOG_TAG "RX_TEST"
#include "zf_log/zf_log.h"

#include <sys/types.h>
#include <unistd.h>

#include "cariboulite_setup.h"
#include "cariboulite_events.h"
#include "cariboulite.h"
#include "cariboulite_config_default.h"
#include "hat/hat.h"
#include "io_utils/io_utils.h"

#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <math.h>
#include <time.h>

//=======================================================================
// INTERNAL VARIABLES AND DEFINITIONS

/* The SMI stream carries 13-bit signed I/Q inside an int16 container, so
 * the full-scale reference of a sample value is 4096 counts (the same
 * divisor the C++ API uses when converting to float). */
#define RX_FULL_SCALE       (4096.0)
#define RX_CLIP_LEVEL       (4095)

/* what to do with the received samples */
typedef enum
{
    rx_sink_stream  = 0,      // write them out to the output file / stdout
    rx_sink_null    = 1,      // discard: stream health / throughput test
    rx_sink_preview = 2,      // discard + a text preview of the first samples
} rx_sink_en;

static int signal_shown = 0;
CARIBOULITE_CONFIG_STATIC_DEFAULT(cariboulite_sys);

// Running statistics of a sample window
typedef struct
{
    size_t samples;
    size_t clipped;           // samples that hit the ADC rail
    size_t zeros;             // I == Q == 0
    double sum_i, sum_q;      // for the DC offset
    double sum_sq;            // for the RMS
    long peak;                // largest |I| / |Q| seen
} stats_st;

// Program state structure
typedef struct
{
    // Arguments
    char *filename;
    int rx_channel;
    int sink;
    int quiet;
    double frequency;
    float rate;
    float gain;
    float bandwidth;
    float ppm_error;
    size_t samples_to_read;

    // State
    int sample_infinite;
    int program_running;
    int sys_type;
    size_t native_read_len;
    cariboulite_sample_complex_int16* buffer;
    cariboulite_sample_meta* metadata;
    cariboulite_radio_state_st *radio;
    FILE *file;

    // Counters
    stats_st total;
    stats_st window;
    size_t blocks;
    size_t timeouts;
    size_t consecutive_timeouts;
    size_t short_blocks;
    size_t total_samples;
    int64_t start_ms;
    int64_t window_ms;
} prog_state_st;

static prog_state_st state = {0};

//=================================================
static int stop_program (void)
{
    if (state.program_running) ZF_LOGD("program termination requested");
    state.program_running = 0;
    return 0;
}

//=================================================
static void sighandler(void* context,
                       int signal_number,
                       siginfo_t *si)
{
    (void) context;

    if (signal_shown != signal_number)
    {
        ZF_LOGI("Received signal %d", signal_number);
        signal_shown = signal_number;
    }

    switch (signal_number)
    {
        case SIGINT:
        case SIGTERM:
        case SIGABRT:
        case SIGILL:
        case SIGSEGV:
        case SIGFPE: stop_program(); break;
        default: return; break;
    }
}

//=================================================
static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + (int64_t) ts.tv_nsec / 1000000;
}

//=================================================
static void init_program_state(void)
{
    state.filename = NULL;
    state.rx_channel = 0;         // low freq channel
    state.sink = rx_sink_stream;
    state.quiet = 0;
    state.frequency = 915e6;
    state.gain = -1;              // AGC
    state.bandwidth = 0;          // 0 = follow the sample rate
    state.ppm_error = 0;
    state.samples_to_read = 0;    // infinite
    state.rate = 4000000;

    // state
    state.sample_infinite = 1;
    state.program_running = 1;
    state.sys_type = system_type_cariboulite_ism;
    state.native_read_len = 1024 * 1024 / 8;
    state.buffer = NULL;
    state.metadata = NULL;
    state.radio = NULL;
    state.file = NULL;

    state.start_ms = 0;
    state.window_ms = 0;
}

//=======================================================================
static void usage(void)
{
	fprintf(stderr,
		"CaribouLite RX test streamer (no FPGA programming)\n\n"
		"Usage:\t-c the RX channel to use (0: low, 1: high)\n"
		"\t-f frequency [Hz]\n"
		"\t[-r sample rate [Hz] (default: 4000000; the modem only runs at 4M, 2M,\n"
		"\t     1.333M, 1M, 800k, 666k, 500k or 400k - the nearest one is picked)]\n"
		"\t[-g gain 0..69, -1 for agc (default: -1 = agc)]\n"
		"\t[-b rx bandwidth [Hz] (default: 0 = follow the sample rate)]\n"
		"\t[-p ppm_error (default: 0)]\n"
		"\t[-n number of samples to read (default: 0 = until Ctrl-C)]\n"
		"\t[-t what to do with the samples (default: 0)]:\n"
		"\t   0: stream them out to the output file / stdout\n"
		"\t   1: null sink - read and discard, statistics only\n"
		"\t   2: null sink + a text preview of the first samples\n"
		"\t[-q quiet - no periodic statistics on stderr]\n"
		"\t[filename] output file, '-' for stdout (default: '-')\n\n"
		"The samples come out as int16 complex interleaved I/Q on stdout;\n"
		"all logging and the per-second statistics go to stderr.\n\n"
		"Example:\n"
		"\t1. Capture 4M samples to a file\n"
		"\t\trx_test -c 1 -f 433125000 -n 4000000 ~/capture.bin\n"
		"\t2. Stream to a pipe - the mirror of tx_test reading stdin\n"
		"\t\trx_test -c 1 -f 433125000 | some_iq_sink\n"
		"\t\trx_test -f 915e6 -q | socat - tcp-connect:host:9999\n"
		"\t3. Stream health / throughput check, no output at all\n"
		"\t\trx_test -f 915e6 -t 1\n"
		"\t4. Quick \"is the ADC alive\" look at the samples\n"
		"\t\trx_test -f 915e6 -n 40000 -t 2\n\n"
		"RX and TX are half-duplex: do not run rx_test and tx_test at the\n"
		"same time - capture to a file, then replay it with tx_test.\n"
		"The FPGA must already be programmed - use flash_fpga if needed.\n");
	exit(1);
}

//=======================================================================
/*
 * Non-invasive "is the FPGA up" check: the ICE40 CDONE pin is high only
 * when configuration is complete and the core is running. Checked before
 * cariboulite_init() on purpose - the library init would otherwise
 * program a built-in blob into an unconfigured FPGA, and this tool
 * must never flash.
 */
static int fpga_check_programmed(void)
{
	int cdone = 0;

	if (io_utils_setup() < 0)
	{
		ZF_LOGE("io_utils setup failed - is the CaribouLite HAT present?");
		return -1;
	}
	io_utils_setup_gpio(CARIBOULITE_FPGA_CDONE, io_utils_dir_input, io_utils_pull_up);
	cdone = io_utils_read_gpio(CARIBOULITE_FPGA_CDONE);
	io_utils_cleanup();

	return cdone;
}

//=======================================================================
static int check_inputs(void)
{
    state.sys_type = cariboulite_sys.board_info.numeric_product_id;

    if (state.rx_channel != 0 && state.rx_channel != 1)
    {
        ZF_LOGE("Radio selection incompatible [%d] (should be either '0' or '1')", state.rx_channel);
        return -1;
    }

    if (state.rx_channel == 0 &&
        (state.frequency < CARIBOULITE_S1G_MIN1 || state.frequency > CARIBOULITE_S1G_MAX2 ||
         (state.frequency > CARIBOULITE_S1G_MAX1 && state.frequency < CARIBOULITE_S1G_MIN2)) )
    {
        ZF_LOGE("S1G radio frequency (%.2f) is out of the [%.0f .. %.0f, %.0f .. %.0f] MHz range", state.frequency,
            CARIBOULITE_S1G_MIN1/1e6, CARIBOULITE_S1G_MAX1/1e6, CARIBOULITE_S1G_MIN2/1e6, CARIBOULITE_S1G_MAX2/1e6);
        return -1;
    }

    if (state.rx_channel == 1 && state.sys_type == system_type_cariboulite_full &&
        (state.frequency < CARIBOULITE_6G_MIN || state.frequency > CARIBOULITE_6G_MAX))
    {
        ZF_LOGE("HiF (full) radio frequency (%.2f) is out of the [%.0f .. %.0f] MHz range", state.frequency,
            CARIBOULITE_6G_MIN/1e6, CARIBOULITE_6G_MAX/1e6);
        return -1;
    }

    if (state.rx_channel == 1 && state.sys_type == system_type_cariboulite_ism &&
        (state.frequency < CARIBOULITE_2G4_MIN || state.frequency > CARIBOULITE_2G4_MAX))
    {
        ZF_LOGE("HiF (ISM) radio frequency (%.2f) is out of the [%.0f .. %.0f] MHz range", state.frequency,
            CARIBOULITE_2G4_MIN/1e6, CARIBOULITE_2G4_MAX/1e6);
        return -1;
    }

    if ((state.gain < 0 || state.gain > 23.0*3.0) && state.gain != -1)
    {
        ZF_LOGE("Rx channel gain %.0f is incompatible (legal range: [%.0f .. %.0f] dB, or -1 for agc)", state.gain,
            0.0, 23.0*3.0);
        return -1;
    }

    if (state.rate < 400000 || state.rate > 4000000)
    {
        ZF_LOGE("Sample rate %.0f is incompatible (legal range: [400000 .. 4000000] SPS)", state.rate);
        return -1;
    }

    if (state.bandwidth < 0 || state.bandwidth > 2500000)
    {
        ZF_LOGE("Rx bandwidth %.0f is incompatible (legal range: [200000 .. 2500000] Hz, or 0 for auto)",
            state.bandwidth);
        return -1;
    }

    return 0;
}

//=================================================
int analyze_arguments(int argc, char *argv[])
{
    char bw_str[48], gain_str[48];
    int opt;

    while ((opt = getopt(argc, argv, "c:f:t:p:g:n:r:b:q")) != -1) {
		switch (opt) {
		case 'c':
			state.rx_channel = (int)atoi(optarg);
			break;
		case 't':
			state.sink = (int)atoi(optarg);
			break;
		case 'f':
			state.frequency = atof(optarg);
			break;
		case 'r':
			state.rate = atof(optarg);
			break;
		case 'b':
			state.bandwidth = atof(optarg);
			break;
		case 'g':
			state.gain = (int)(atof(optarg));
			break;
		case 'p':
			state.ppm_error = atof(optarg);
			break;
		case 'n':
			state.samples_to_read = (size_t) strtoull(optarg, NULL, 0);
			state.sample_infinite = state.samples_to_read > 0 ? 0 : 1;
			break;
		case 'q':
			state.quiet = 1;
			break;
		default:
			usage();
			return -1;
			break;
		}
	}

    if (state.sink < rx_sink_stream || state.sink > rx_sink_preview)
    {
        ZF_LOGE("Invalid sink %d (valid: 0 = stream out, 1 = null, 2 = null + preview)", state.sink);
        return -1;
    }

    /* samples go to stdout unless an output file is given; '-' is the
     * explicit way of saying the same thing (the mirror of tx_test's
     * stdin) */
    if (argc > optind) state.filename = argv[optind];
    else state.filename = "-";
    if (argc > optind + 1)
    {
        ZF_LOGE("Too many positional arguments (a single output file is accepted)");
        return -1;
    }

    if (state.sink != rx_sink_stream && strcmp(state.filename, "-") != 0)
        ZF_LOGW("'%s' ignored: sink %d discards the samples, nothing is written out",
                state.filename, state.sink);

    if (state.sink == rx_sink_stream && strcmp(state.filename, "-") == 0 && isatty(STDOUT_FILENO))
        ZF_LOGW("Binary samples are about to be written to the terminal - "
                "use '-t 1' for a statistics-only run or give an output file");

    if (state.bandwidth > 0)
        snprintf(bw_str, sizeof(bw_str), "%.0f Hz", state.bandwidth);
    else
        snprintf(bw_str, sizeof(bw_str), "auto(%.0f Hz)", state.rate);

    if (state.gain < 0)
        snprintf(gain_str, sizeof(gain_str), "agc");
    else
        snprintf(gain_str, sizeof(gain_str), "%.0f dB", state.gain);

    fprintf(stderr, "RX channel: %d, frequency: %.1f Hz, rate: %.0f, bw: %s, gain: %s, samples: %s, sink: %s\n",
            state.rx_channel, state.frequency, state.rate, bw_str, gain_str,
            state.sample_infinite ? "unlimited" : "limited",
            state.sink == rx_sink_stream ? state.filename :
                            (state.sink == rx_sink_null ? "null" : "null + preview"));

    if (state.ppm_error != 0)
        ZF_LOGW("-p %.1f ppm accepted for tx_test compatibility; the library has no ppm hook, it is not applied",
                state.ppm_error);

    return 0;
}

//=================================================
void release_system(void)
{
    if (state.radio)
        cariboulite_radio_activate_channel(state.radio, cariboulite_channel_dir_rx, false);
    if (state.file && state.file != stdout) fclose(state.file);
    if (state.buffer) free (state.buffer);
    if (state.metadata) free (state.metadata);
    cariboulite_close();
}

//=================================================
static void stats_reset(stats_st *st)
{
    memset(st, 0, sizeof(*st));
}

//=================================================
static void stats_update(stats_st *st, const cariboulite_sample_complex_int16 *buf, size_t samples)
{
    for (size_t i = 0; i < samples; i++)
    {
        long s = buf[i].i;
        long q = buf[i].q;
        long ai = labs(s), aq = labs(q);

        st->samples++;
        st->sum_i += (double) s;
        st->sum_q += (double) q;
        st->sum_sq += (double) (s * s + q * q);

        if (ai > st->peak) st->peak = ai;
        if (aq > st->peak) st->peak = aq;
        if (ai >= RX_CLIP_LEVEL || aq >= RX_CLIP_LEVEL) st->clipped++;
        if (s == 0 && q == 0) st->zeros++;
    }
}

//=================================================
// Fold a window into an accumulator (keeps the per-sample loop single-pass)
static void stats_merge(stats_st *dst, const stats_st *src)
{
    dst->samples += src->samples;
    dst->clipped += src->clipped;
    dst->zeros += src->zeros;
    dst->sum_i += src->sum_i;
    dst->sum_q += src->sum_q;
    dst->sum_sq += src->sum_sq;
    if (src->peak > dst->peak) dst->peak = src->peak;
}

//=================================================
static double stats_dbfs(const stats_st *st)
{
    if (st->samples == 0) return -INFINITY;

    double mean_sq = st->sum_sq / ((double) st->samples * 2.0);   // per I / Q component
    if (mean_sq <= 0) return -INFINITY;

    return 20.0 * log10(sqrt(mean_sq) / RX_FULL_SCALE);
}

//=================================================
/*
 * Human-readable status of the last sample window. Always on stderr:
 * stdout is the sample stream. Also pulls the modem's own RSSI / AGC
 * figures so that the RF and the digital sides can be compared.
 */
static void stats_report(const stats_st *win, double elapsed_s)
{
    float rssi = 0;
    bool agc_on = false;
    int gain_db = 0;
    double mean_i = 0, mean_q = 0;

    if (win->samples)
    {
        mean_i = win->sum_i / (double) win->samples;
        mean_q = win->sum_q / (double) win->samples;
    }

    if (cariboulite_radio_get_rssi(state.radio, &rssi) < 0)
        ZF_LOGD("RSSI readback failed (showing the last known value: %.1f dBm)", rssi);
    cariboulite_radio_get_rx_gain_control(state.radio, &agc_on, &gain_db);

    fprintf(stderr,
        "[RX] %5.2f MSPS | rms %6.1f dBFS | peak %4ld | dc %+7.1f/%+7.1f | clip %zu | "
        "rssi %6.1f dBm | gain %3d dB %-8s | short blocks %zu, timeouts %zu\n",
        elapsed_s > 0 ? (double) win->samples / elapsed_s / 1e6 : 0.0,
        stats_dbfs(win),
        win->peak,
        mean_i, mean_q,
        win->clipped,
        rssi,
        gain_db, agc_on ? "(agc)" : "(manual)",
        state.short_blocks, state.timeouts);

    if (win->samples && win->zeros == win->samples)
        ZF_LOGW("Every sample is zero - the RX path is delivering nothing "
                "(check the input, the channel and the sample rate)");
    if (win->samples && win->clipped * 20 >= win->samples)
        ZF_LOGW("The signal is clipping (%zu of %zu samples at the rail) - lower the gain",
                win->clipped, win->samples);
}

//=================================================
static void preview_samples(const cariboulite_sample_complex_int16 *buf,
                            const cariboulite_sample_meta *meta, size_t samples)
{
    size_t n = samples < 8 ? samples : 8;

    fprintf(stderr, "First samples (13-bit signed I/Q + SMI sync bit):\n");
    for (size_t i = 0; i < n; i++)
        fprintf(stderr, "\t[%zu] I %+6d  Q %+6d  sync %d\n", i, (int) buf[i].i, (int) buf[i].q, (int) meta[i].sync);
}

//=======================================================================
int main(int argc, char *argv[])
{
    // pre-init the program state
    //-------------------------------------
    init_program_state();

    // Analyze program opts
    //-------------------------------------
    if (analyze_arguments(argc, argv) != 0)
    {
        return 0;
    }

    // Make sure the FPGA is up BEFORE any driver init - this tool
    // never programs the FPGA, it only refuses to run without one.
    //-------------------------------------
    if (fpga_check_programmed() != 1)
    {
        ZF_LOGE("FPGA is not programmed (CDONE low) - run the flash_fpga tool first");
        return -1;
    }

    // Init the program
    //-------------------------------------
    if (cariboulite_init(false, cariboulite_log_level_verbose) != 0)
    {
        ZF_LOGE("driver init failed, terminating...");
        return -1;
    }

    // setup the signal handler
    cariboulite_register_signal_handler ( sighandler, &cariboulite_sys);

    // a closed downstream pipe must not kill the process silently: ignore
    // SIGPIPE and let the fwrite error path report it, then stop cleanly.
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_IGN;
        sigaction(SIGPIPE, &sa, NULL);
    }

    // check the input arguments (done after init to identify system type)
    if (check_inputs() != 0)
    {
        cariboulite_close();
        return -1;
    }

    // get the correct radio from the possible two
    state.radio = cariboulite_get_radio((cariboulite_channel_en)(state.rx_channel));
    if (state.radio == NULL)
    {
        ZF_LOGE("Radio channel %d is not available on this board", state.rx_channel);
        cariboulite_close();
        return -1;
    }

    // Allocate the rx buffers
    state.native_read_len = cariboulite_radio_get_native_mtu_size_samples(state.radio);
    state.buffer = malloc(sizeof(cariboulite_sample_complex_int16) * state.native_read_len);
    state.metadata = malloc(sizeof(cariboulite_sample_meta) * state.native_read_len);
    if (state.buffer == NULL || state.metadata == NULL)
    {
        ZF_LOGE("RX Buffer allocation failed");
        release_system();
        return -1;
    }

    // Init the radio
    //-------------------------------------
    // Set radio parameters
    cariboulite_radio_activate_channel(state.radio, cariboulite_channel_dir_rx, false);
    cariboulite_radio_set_frequency(state.radio, true, &state.frequency);
    cariboulite_radio_set_rx_gain_control(state.radio, state.gain < 0,
                                          (int) (state.gain < 0 ? 0 : state.gain));
    cariboulite_radio_set_rx_sample_rate_flt(state.radio, state.rate);
    cariboulite_radio_set_rx_bandwidth_flt(state.radio,
                state.bandwidth > 0 ? state.bandwidth : state.rate);
    cariboulite_radio_sync_information(state.radio);
    cariboulite_radio_activate_channel(state.radio, cariboulite_channel_dir_rx, true);

    // report what the hardware ended up with
    {
        double act_freq = 0, lo_freq = 0, if_freq = 0;
        float act_rate = 0, act_bw = 0;
        cariboulite_radio_get_frequency(state.radio, &act_freq, &lo_freq, &if_freq);
        cariboulite_radio_get_rx_sample_rate_flt(state.radio, &act_rate);
        cariboulite_radio_get_rx_bandwidth_flt(state.radio, &act_bw);
        ZF_LOGI("RX up: channel %d, %.1f Hz (LO %.1f, IF %.1f), %.0f SPS, %.0f Hz BW, "
                "modem state %d, PLL locked %d, native chunk %zu samples",
                state.rx_channel, act_freq, lo_freq, if_freq, act_rate, act_bw,
                (int) state.radio->state,
                cariboulite_radio_wait_modem_lock(state.radio, 10),
                state.native_read_len);

        /* the modem has eight fixed sample rates so a request gets snapped;
         * say so loudly, since the throughput reported below follows the
         * hardware and not the command line */
        if (act_rate != state.rate)
            ZF_LOGW("Rate snapped: asked for %.0f, the modem is at %.0f SPS "
                    "(supported: 4M / 2M / 1.333M / 1M / 800k / 666k / 500k / 400k)",
                    state.rate, act_rate);
    }

    // Open the output. '-' (the default) means stdout, which then carries
    // samples only - every log line goes to stderr.
    if (state.sink == rx_sink_stream)
    {
        if (strcmp(state.filename, "-") == 0)
        {
            state.file = stdout;
        }
        else
        {
            state.file = fopen(state.filename, "wb");
            if (!state.file)
            {
                ZF_LOGE("Failed to open %s: %s", state.filename, strerror(errno));
                release_system();
                return -1;
            }
        }
    }

    // drop whatever the SMI pipeline kept from a previous run
    cariboulite_flush_pipeline();

    state.start_ms = now_ms();
    state.window_ms = state.start_ms;

	while (state.program_running)
	{
        size_t want = state.native_read_len;
        if (!state.sample_infinite && state.samples_to_read < want)
            want = state.samples_to_read;

        int ret = cariboulite_radio_read_samples(state.radio, state.buffer, state.metadata, want);

        if (ret < 0)
        {
            ZF_LOGE("Samples read operation failed (%d). Quiting...", ret);
            break;
        }
        if (ret == 0)
        {
            // read timeout: the stream is up, but nothing is arriving. The ADC
            // stream is continuous, so a run of timeouts means a stalled SMI side.
            state.timeouts++;
            state.consecutive_timeouts++;
            if (state.consecutive_timeouts == 1)
                ZF_LOGW("Read timeout - no samples arriving (is the channel receiving?)");
            if (state.consecutive_timeouts >= 50)
            {
                ZF_LOGE("Stream stalled: %zu consecutive read timeouts after %zu samples",
                        state.consecutive_timeouts, state.total_samples);
                break;
            }
            usleep(10000);
            continue;
        }

        size_t nsamples = (size_t) ret;
        state.consecutive_timeouts = 0;
        if (nsamples < want) state.short_blocks++;
        state.blocks++;

        stats_update(&state.window, state.buffer, nsamples);
        stats_update(&state.total, state.buffer, nsamples);

        if (state.sink == rx_sink_preview && state.blocks == 1)
            preview_samples(state.buffer, state.metadata, nsamples);

        state.total_samples += nsamples;

        if (state.sink == rx_sink_stream)
        {
            size_t written = fwrite(state.buffer, sizeof(cariboulite_sample_complex_int16),
                                    nsamples, state.file);
            if (written != nsamples)
            {
                ZF_LOGE("Output write failed (%s): %s",
                        state.file == stdout ? "stdout" : state.filename, strerror(errno));
                break;
            }
            fflush(state.file);
        }

        if (!state.sample_infinite)
        {
            state.samples_to_read -= nsamples;
            if (state.samples_to_read == 0)
                break;
        }

        if (!state.quiet)
        {
            int64_t t = now_ms();
            if (t - state.window_ms >= 1000)
            {
                stats_report(&state.window, (double) (t - state.window_ms) / 1000.0);
                stats_merge(&state.total, &state.window);
                stats_reset(&state.window);
                state.window_ms = t;
            }
        }
        else
        {
            stats_merge(&state.total, &state.window);
            stats_reset(&state.window);
        }
    }

    // close the driver and release resources
    if (state.window.samples)
    {
        if (!state.quiet)
            stats_report(&state.window, (double) (now_ms() - state.window_ms) / 1000.0);
        stats_merge(&state.total, &state.window);
        stats_reset(&state.window);
    }

    release_system();

    {
        double elapsed = (double) (now_ms() - state.start_ms) / 1000.0;
        ZF_LOGI("samples received: %zu in %zu blocks (%zu short, %zu timeouts) over %.1f s => %.2f MSPS, "
                "overall rms %.1f dBFS, peak %ld",
                state.total_samples, state.blocks, state.short_blocks, state.timeouts,
                elapsed, elapsed > 0 ? (double) state.total_samples / elapsed / 1e6 : 0.0,
                stats_dbfs(&state.total), state.total.peak);
    }

    return 0;
}
