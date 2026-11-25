/*
 * tx_test - standalone CaribouLite TX streaming utility
 *
 * Built as a self-contained tool (the needed C part of libcariboulite is
 * compiled from the source tree). Note:
 *   - NO FPGA programming: the tool assumes the FPGA is already
 *     configured and verifies it through the ICE40 CDONE pin before
 *     doing anything (use the flash_fpga tool to program it).
 *
 * Streamed samples come either from a binary complex int16 I/Q file
 * given as argument (default) or from an internally generated test
 * pattern (-t 1: continuous wave, -t 2: NBFM with a stepping tone).
 * Test patterns need no input file at all.
 *
 * Like rx_test, every human-readable byte (zf_log, the configuration
 * banner and the periodic statistics line) goes to stderr, so stdin can
 * stay a clean sample stream.
 */

#ifndef ZF_LOG_LEVEL
    #define ZF_LOG_LEVEL ZF_LOG_INFO
#endif

#define ZF_LOG_DEF_SRCLOC ZF_LOG_SRCLOC_LONG
#define ZF_LOG_TAG "TX_TEST"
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
#include <math.h>
#include <time.h>

//=======================================================================
// INTERNAL VARIABLES AND DEFINITIONS

/* the pattern generators and the input file all feed int16_t samples, so
 * the full-scale reference of a sample value is 32768 counts. */
#define TX_FULL_SCALE       (32768.0)

static int signal_shown = 0;
CARIBOULITE_CONFIG_STATIC_DEFAULT(cariboulite_sys);

// Running statistics of a sample window
typedef struct
{
    size_t samples;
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
    int tx_channel;
    int test_pattern;
    int quiet;
    double frequency;
    float rate;
    int gain;
    float ppm_error;
    size_t samples_to_write;

    // State
    int sample_infinite;
    int program_running;
    int sys_type;
    size_t native_write_len;
    float act_rate;                       // modem TX sample rate readback [SPS]
    cariboulite_sample_complex_int16* buffer;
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
    state.tx_channel = 0;       // low freq channel
    state.test_pattern = 0;
    state.quiet = 0;
    state.frequency = 915e6;
    state.gain = 0;
    state.ppm_error = 0;
    state.samples_to_write = 0; // infinite
    state.rate = 4000000;
    state.act_rate = 4000000;

    // state
    state.sample_infinite = 1;
    state.program_running = 1;
    state.sys_type = system_type_cariboulite_ism;
    state.native_write_len = 1024 * 1024 / 8;
    state.buffer = NULL;
    state.radio = NULL;
    state.file = NULL;
}

//=======================================================================
static void usage(void)
{
	fprintf(stderr,
		"CaribouLite TX test streamer (no FPGA programming)\n\n"
		"Usage:\t-c the TX channel to use (0: low, 1: high)\n"
		"\t-f frequency [Hz]\n"
		"\t[-r sample rate (default: 4000000)]\n"
		"\t[-g tx power [dBm] (default: 0; S1G clamped to -14..14, HiF to -12..14)]\n"
		"\t[-p ppm_error (default: 0)]\n"
		"\t[-q quiet - no periodic statistics on stderr]\n"
		"\t[-n number of samples to write (default: 0, stop at end of input)]\n"
		"\t[-t test pattern to transmit (default: 0 = from input file)]:\n"
		"\t   1: continuous wave (hardware CW output)\n"
		"\t   2: NBFM, square tone stepping 400/800/1000/1200 Hz every second\n"
		"\tfilename ('-' for stdin) - REQUIRED only with -t 0\n\n"
		"Example:\n"
		"\t1. Stream samples from file starwars_400k.bin\n"
		"\t\ttx_test -c 1 -f 433125000 -r 400000 -g 0 ~/starwars_400k.bin\n"
		"\t2. Stream from a pipe\n"
		"\t\tsome_iq_source | tx_test -c 1 -f 433125000 -r 400000 -\n"
		"\t3. Continuous wave at 433.125MHz, no input needed\n"
		"\t\ttx_test -c 1 -f 433125000 -t 1\n"
		"\t4. NBFM test signal\n"
		"\t\ttx_test -c 1 -f 433125000 -t 2\n\n"
		"Statistics are printed once per second to stderr, mirroring rx_test:\n"
		"\t[TX] ch 1 |  3.99 MSPS ( 100%% of 4.00) | sent 4000000 | rms  -21.4 dBFS |\n"
		"\tpeak 22480 | dc    +3.1/   -1.8 | power   0 dBm | state 4, irq 20 (ready 1,\n"
		"\ttrx_err 0, iq_sync ok), pll locked, fpga err 08 | short blocks 0, timeouts 0\n"
		"MSPS is the rate the driver actually accepted; 'of' compares it with the\n"
		"modem's own TX sample rate (under 90%%: the input cannot keep up and the TX\n"
		"fifo starves, over 100%% in the first window: the driver fifo is filling up).\n"
		"'sent' is the running total of samples handed to the driver.\n\n"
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

//=================================================
/*
 * NBFM (-t 2) generator. Deliberately dumb, it is only a test signal:
 * narrowband FM, deviation +/-3 kHz, modulated by a square tone whose
 * frequency steps through {400, 800, 1000, 1200} Hz once per second.
 */
static void fm_fill(cariboulite_sample_complex_int16 *buf, size_t samples)
{
    static const int tone_list[] = {400, 800, 1000, 1200};
    const double devi_hz = 3000.0;
    static double phase = 0;       /* accumulated RF phase [rad] */
    static double tone_phase = 0;  /* audio square wave phase [0..1) */
    static double sec = 0;
    static int tone_idx = 0;

    for (size_t i = 0; i < samples; i++)
    {
        double tone = tone_phase < 0.5 ? -1.0 : 1.0;

        phase += 2.0 * M_PI * devi_hz * tone / state.rate;
        if (phase > 2.0 * M_PI) phase -= 2.0 * M_PI;
        else if (phase < 0) phase += 2.0 * M_PI;

        tone_phase += (double) tone_list[tone_idx] / state.rate;
        if (tone_phase >= 1.0) tone_phase -= 1.0;

        sec += 1.0 / state.rate;
        if (sec >= 1.0)
        {
            sec = 0;
            tone_idx = (tone_idx + 1) % (int) (sizeof(tone_list) / sizeof(tone_list[0]));
        }

        buf[i].i = (int16_t) (10000.0 * cos(phase));
        buf[i].q = (int16_t) (10000.0 * sin(phase));
    }
}

//=======================================================================
static int check_inputs(void)
{
    state.sys_type = cariboulite_sys.board_info.numeric_product_id;

    if (state.tx_channel != 0 && state.tx_channel != 1)
    {
        ZF_LOGE("Radio selection incompatible [%d] (should be either '0' or '1')", state.tx_channel);
        return -1;
    }

    if (state.tx_channel == 0 &&
        (state.frequency < CARIBOULITE_S1G_MIN1 || state.frequency > CARIBOULITE_S1G_MAX2 ||
         (state.frequency > CARIBOULITE_S1G_MAX1 && state.frequency < CARIBOULITE_S1G_MIN2)) )
    {
        ZF_LOGE("S1G radio frequency (%.2f) is out of the [%.0f .. %.0f, %.0f .. %.0f] MHz range", state.frequency,
            CARIBOULITE_S1G_MIN1/1e6, CARIBOULITE_S1G_MAX1/1e6, CARIBOULITE_S1G_MIN2/1e6, CARIBOULITE_S1G_MAX2/1e6);
        return -1;
    }

    if (state.tx_channel == 1 && state.sys_type == system_type_cariboulite_full &&
        (state.frequency < CARIBOULITE_6G_MIN && state.frequency > CARIBOULITE_6G_MAX))
    {
        ZF_LOGE("HiF (full) radio frequency (%.2f) is out of the [%.0f .. %.0f] MHz range", state.frequency,
            CARIBOULITE_6G_MIN/1e6, CARIBOULITE_6G_MAX/1e6);
        return -1;
    }

    if (state.tx_channel == 1 && state.sys_type == system_type_cariboulite_ism &&
        (state.frequency < CARIBOULITE_2G4_MIN && state.frequency > CARIBOULITE_2G4_MAX))
    {
        ZF_LOGE("HiF (ISM) radio frequency (%.2f) is out of the [%.0f .. %.0f] MHz range", state.frequency,
            CARIBOULITE_2G4_MIN/1e6, CARIBOULITE_2G4_MAX/1e6);
        return -1;
    }

    if (state.gain < (state.tx_channel == 0 ? -14 : -12) || state.gain > 14)
    {
        ZF_LOGE("Tx power %d dBm is incompatible (legal range: [%d .. %d] dBm)", state.gain,
            (state.tx_channel == 0 ? -14 : -12), 14);
        return -1;
    }

    return 0;
}

//=================================================
int analyze_arguments(int argc, char *argv[])
{
    int opt;
    while ((opt = getopt(argc, argv, "c:f:t:p:g:n:r:q")) != -1) {
		switch (opt) {
		case 'c':
			state.tx_channel = (int)atoi(optarg);
			break;
		case 't':
			state.test_pattern = (int)atoi(optarg);
			break;
		case 'f':
			state.frequency = atof(optarg);
			break;
		case 'r':
			state.rate = atof(optarg);
			break;
		case 'g':
			state.gain = atoi(optarg);
			break;
		case 'p':
			state.ppm_error = atof(optarg);
			break;
		case 'n':
			state.samples_to_write = (size_t) strtoull(optarg, NULL, 0);
			state.sample_infinite = state.samples_to_write > 0 ? 0 : 1;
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

    if (state.test_pattern < 0 || state.test_pattern > 2)
    {
        ZF_LOGE("Invalid test pattern %d (valid: 0 = input file, 1 = CW, 2 = NBFM)", state.test_pattern);
        return -1;
    }

    /* the input file is mandatory only in the default mode (-t 0): the
     * generated patterns produce samples on their own */
    if (state.test_pattern == 0 && argc <= optind)
    {
        usage();
        return -1;
    }
    if (argc > optind) state.filename = argv[optind];

    fprintf(stderr, "TX channel: %d, frequency: %.1f Hz, rate: %.0f, tx power: %d dBm, samples: %s, source: %s\n",
            state.tx_channel, state.frequency, state.rate, state.gain,
            state.sample_infinite ? "unlimited" : "limited",
            state.test_pattern == 0 ? state.filename :
                            (state.test_pattern == 1 ? "generated: CW" : "generated: NBFM"));
    return 0;
}

//=================================================
void release_system(void)
{
    if (state.radio)
        cariboulite_radio_activate_channel(state.radio, cariboulite_channel_dir_tx, false);
    if (state.buffer) free (state.buffer);
    if (state.file && state.file != stdin) fclose(state.file);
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
        if (s == 0 && q == 0) st->zeros++;
    }
}

//=================================================
// Fold a window into an accumulator (keeps the per-sample loop single-pass)
static void stats_merge(stats_st *dst, const stats_st *src)
{
    dst->samples += src->samples;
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

    return 20.0 * log10(sqrt(mean_sq) / TX_FULL_SCALE);
}

//=================================================
/*
 * Modem / FPGA status. Carries the flags the old cariboulite_radio_debug()
 * dump used to show: the modem state, its MAIN1 irq status (including the
 * I/Q interface sync-fail bit, the one that says whether the IQ link to the
 * FPGA is in step) and the FPGA error word.
 */
typedef struct
{
    cariboulite_radio_state_cmd_en state;
    uint8_t irq;
    int trx_ready;
    int trx_error;
    int iq_sync_fail;
    int pll_locked;
    uint8_t fpga_err;
} hw_status_st;

//=================================================
static void hw_status_read(hw_status_st *st)
{
    cariboulite_radio_irq_st *irq = NULL;

    st->irq = 0;
    st->trx_ready = st->trx_error = st->iq_sync_fail = 0;

    cariboulite_radio_get_mod_intertupts(state.radio, &irq);
    if (irq)
    {
        memcpy(&st->irq, irq, sizeof(st->irq));
        st->trx_ready = irq->trx_ready;
        st->trx_error = irq->trx_error;
        st->iq_sync_fail = irq->IQ_if_sync_fail;
    }
    cariboulite_radio_get_mod_state(state.radio, &st->state);
    st->pll_locked = cariboulite_radio_wait_modem_lock(state.radio, 0);
    caribou_fpga_get_debug(&state.radio->sys->fpga, &st->fpga_err);
}

//=================================================
static void hw_status_str(const hw_status_st *st, char *dst, size_t len)
{
    snprintf(dst, len, "state %d, irq %02X (ready %d, trx_err %d, iq_sync %s), pll %s, fpga err %02X",
             (int) st->state, st->irq, st->trx_ready, st->trx_error,
             st->iq_sync_fail ? "FAIL" : "ok", st->pll_locked ? "locked" : "UNLOCKED",
             st->fpga_err);
}

//=================================================
/*
 * Human-readable status of the last sample window, on stderr and in the
 * same shape as rx_test. The throughput shown is what the driver took,
 * against the modem's own TX sample rate: the gap between the two is the
 * TX fifo starving.
 */
static void stats_report(const stats_st *win, double elapsed_s)
{
    char level_str[96], hw_str[128];
    double eff_msps = elapsed_s > 0 ? (double) win->samples / elapsed_s / 1e6 : 0.0;
    double ref_msps = (double) state.act_rate / 1e6;
    hw_status_st hw;
    static int starve_warned = 0;

    /* with the hardware CW output the buffer content never reaches the
     * modem DAC, so drive level is meaningless there */
    if (state.test_pattern == 1)
        snprintf(level_str, sizeof(level_str), "rms   n/a (hw cw)");
    else
    {
        double mean_i = win->samples ? win->sum_i / (double) win->samples : 0;
        double mean_q = win->samples ? win->sum_q / (double) win->samples : 0;
        snprintf(level_str, sizeof(level_str), "rms %6.1f dBFS | peak %5ld | dc %+7.1f/%+7.1f",
                 stats_dbfs(win), win->peak, mean_i, mean_q);
    }

    hw_status_read(&hw);
    hw_status_str(&hw, hw_str, sizeof(hw_str));

    fprintf(stderr,
        "[TX] ch %d | %5.2f MSPS (%4.0f%% of %.2f) | sent %zu | %s | "
        "power %3d dBm | %s | short blocks %zu, timeouts %zu\n",
        state.tx_channel, eff_msps,
        ref_msps > 0 ? 100.0 * eff_msps / ref_msps : 0.0,
        ref_msps,
        state.total_samples,
        level_str,
        state.gain, hw_str,
        state.short_blocks, state.timeouts);

    if (hw.iq_sync_fail)
        ZF_LOGE("I/Q interface out of sync (irq %02X) - the samples reaching the "
                "modem are corrupted, restart the stream", hw.irq);

    if (eff_msps < 0.9 * ref_msps && !starve_warned)
    {
        ZF_LOGW("Feeding %.2f MSPS while the modem drains %.2f MSPS - the TX "
                "fifo underruns and the output has gaps", eff_msps, ref_msps);
        starve_warned = 1;
    }

    if (win->samples && win->zeros == win->samples && state.test_pattern == 0)
        ZF_LOGW("Every sample is zero - transmitting silence (check the input file / pipe)");
}

//=================================================
// Report + fold the current window once a second (or when forced at exit)
static void window_flush(int force)
{
    int64_t t = now_ms();
    double elapsed = (double) (t - state.window_ms) / 1000.0;

    if (!state.window.samples || (!force && elapsed < 1.0))
        return;

    if (!state.quiet)
        stats_report(&state.window, elapsed);
    stats_merge(&state.total, &state.window);
    stats_reset(&state.window);
    state.window_ms = t;
}

//=================================================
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

    // check the input arguments (done after init to identify system type)
    if (check_inputs() != 0)
    {
        cariboulite_close();
        return -1;
    }

    // get the correct radio from the possible two
    state.radio = cariboulite_get_radio((cariboulite_channel_en)(state.tx_channel));
    if (state.radio == NULL)
    {
        ZF_LOGE("Radio channel %d is not available on this board", state.tx_channel);
        cariboulite_close();
        return -1;
    }

    // Allocate tx buffer
    state.native_write_len = cariboulite_radio_get_native_mtu_size_samples(state.radio);
    state.buffer = malloc(sizeof(cariboulite_sample_complex_int16) * state.native_write_len);
    if (state.buffer == NULL)
    {
        ZF_LOGE("TX Buffer allocation failed");
        release_system();
        return -1;
    }

    // Align the length (only if it is >0)
    if (!state.sample_infinite)
    {
        state.samples_to_write = ((state.samples_to_write % state.native_write_len) == 0) ?
                                 (state.samples_to_write) :
                                 (state.samples_to_write / state.native_write_len + 1) * state.native_write_len;
    }

    // A generated pattern never reads from input: with -t 1 the modem is
    // fed constant I/Q by the hardware itself, so the buffer content is
    // irrelevant - zero it once and stream it for the DMA clock.
    if (state.test_pattern == 1)
        memset(state.buffer, 0, sizeof(cariboulite_sample_complex_int16) * state.native_write_len);

    // Init the radio
    //-------------------------------------
    // Set radio parameters
    cariboulite_radio_activate_channel(state.radio, cariboulite_channel_dir_tx, false);
    cariboulite_radio_set_frequency(state.radio, true, &state.frequency);
    if (state.test_pattern == 1)
        cariboulite_radio_set_cw_outputs(state.radio, false, true);
    cariboulite_radio_sync_information(state.radio);
    if (state.rate < 3900000)
    {
        /* hertz in - the setter snaps to the closest of the modem's settings */
        cariboulite_radio_set_tx_samp_cutoff_flt(state.radio, state.rate);
    }
    else
    {
        cariboulite_radio_set_tx_samp_cutoff(state.radio, cariboulite_radio_rx_sample_rate_4000khz, cariboulite_radio_rx_f_cut_0_75_half_fs);
    }

    /* must come after the cutoff setter above: it rewrites the PA register raw */
    cariboulite_radio_set_tx_power(state.radio, state.gain);

    // read back what the hardware ended up with; the getters are the only
    // truth about the modem's TX sample rate, so they run before the stream
    // is up (one of them rewrites the FPGA sample gap register)
    {
        double act_freq = 0, lo_freq = 0, if_freq = 0;
        float act_bw = 0;
        int act_power = 0;
        hw_status_st hw;
        char hw_str[128];
        cariboulite_radio_get_frequency(state.radio, &act_freq, &lo_freq, &if_freq);
        cariboulite_radio_get_tx_samp_cutoff_flt(state.radio, &state.act_rate);
        cariboulite_radio_get_tx_bandwidth_flt(state.radio, &act_bw);
        cariboulite_radio_get_tx_power(state.radio, &act_power);

        /* the modem has eight fixed sample rates so a request gets snapped;
         * say so loudly, since the throughput reported below follows the
         * hardware and not the command line */
        if (state.act_rate != state.rate)
            ZF_LOGW("Rate snapped: asked for %.0f, the modem is at %.0f SPS "
                    "(supported: 4M / 2M / 1.333M / 1M / 800k / 666k / 500k / 400k)",
                    state.rate, state.act_rate);

        cariboulite_radio_activate_channel(state.radio, cariboulite_channel_dir_tx, true);

        hw_status_read(&hw);
        hw_status_str(&hw, hw_str, sizeof(hw_str));
        ZF_LOGI("TX up: channel %d, %.1f Hz (LO %.1f, IF %.1f), %.0f SPS, %.0f Hz analog BW, "
                "power %d dBm (cmd %d), %s, native chunk %zu samples",
                state.tx_channel, act_freq, lo_freq, if_freq, state.act_rate, act_bw,
                act_power, state.gain, hw_str, state.native_write_len);
    }

    // Open the input file for reading (only the default mode streams input)
    if (state.test_pattern == 0)
    {
        if (strcmp(state.filename, "-") == 0)
        {
            state.file = stdin;
        }
        else
        {
            state.file = fopen(state.filename, "rb");
            if (!state.file)
            {
                ZF_LOGE("Failed to open %s", state.filename);
                release_system();
                return -1;
            }
        }
    }

    usleep(100000);
    state.start_ms = now_ms();
    state.window_ms = state.start_ms;
	int write_failed_all = 0;
	while (state.program_running)
	{
        int ret = 0;
        size_t nsamples = state.native_write_len;

        if (state.test_pattern == 0)
        {
            size_t rret = fread(state.buffer, 1,
                                sizeof(cariboulite_sample_complex_int16) * nsamples, state.file);
            if (rret == 0)
            {
                ZF_LOGI("Sample input (%s) exhausted - stopping TX",
                        state.file == stdin ? "stdin" : state.filename);
                break;
            }
            nsamples = rret / sizeof(cariboulite_sample_complex_int16);
            if (nsamples == 0)   /* partial sample left at EOF */
            {
                ZF_LOGI("Sample input (%s) exhausted - stopping TX",
                        state.file == stdin ? "stdin" : state.filename);
                break;
            }
        }
        else if (state.test_pattern == 2)
        {
            fm_fill(state.buffer, nsamples);
        }

        /* the write may be partial or time out (ret == 0) when the driver
         * fifo drains slower than the batch was sized for; keep pushing
         * the unsent tail until the whole block is in or we are asked to
         * stop - never let a timeout drop file data */
        size_t sent = 0;
        int write_failed = 0;
        int short_block = 0;
        while (sent < nsamples && state.program_running)
        {
            ret = cariboulite_radio_write_samples(state.radio,
                                                  state.buffer + sent,
                                                  nsamples - sent);
            if (ret < 0)
            {
                ZF_LOGE("Samples write operation failed. Quiting...");
                write_failed = 1;
                break;
            }
            if (ret == 0)
            {
                // write timeout: the TX fifo is full and not draining
                state.timeouts++;
                state.consecutive_timeouts++;
                if (state.consecutive_timeouts == 1)
                    ZF_LOGW("Write timeout - samples not being drained (is the channel transmitting?)");
                if (state.consecutive_timeouts >= 50)
                {
                    ZF_LOGE("Stream stalled: %zu consecutive write timeouts after %zu samples",
                            state.consecutive_timeouts, state.total_samples);
                    write_failed = 1;
                    break;
                }
                continue;
            }
            state.consecutive_timeouts = 0;
            if ((size_t) ret < nsamples - sent) short_block = 1;
            sent += (size_t) ret;
        }
        if (write_failed)
        {
            write_failed_all = 1;
            break;
        }
        if (!state.program_running)
            break;
        if (!sent)
            continue;

        state.blocks++;
        if (short_block) state.short_blocks++;
        state.total_samples += sent;
        stats_update(&state.window, state.buffer, sent);
        window_flush(0);

        if (!state.sample_infinite)
        {
            state.samples_to_write = sent >= state.samples_to_write ? 0 : state.samples_to_write - sent;
            if (state.samples_to_write == 0)
                break;
        }
    }

    // close the driver and release resources
    window_flush(1);
    release_system();

    {
        char level_str[64];
        double elapsed = (double) (now_ms() - state.start_ms) / 1000.0;

        if (state.test_pattern == 1)
            snprintf(level_str, sizeof(level_str), "level n/a (hw cw)");
        else
            snprintf(level_str, sizeof(level_str), "overall rms %.1f dBFS, peak %ld",
                     stats_dbfs(&state.total), state.total.peak);

        ZF_LOGI("samples sent: %zu in %zu blocks (%zu short, %zu timeouts) over %.1f s => %.2f MSPS, %s",
                state.total_samples, state.blocks, state.short_blocks, state.timeouts,
                elapsed, elapsed > 0 ? (double) state.total_samples / elapsed / 1e6 : 0.0,
                level_str);
    }
    return write_failed_all ? -1 : 0;
}
