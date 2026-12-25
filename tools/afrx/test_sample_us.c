/*
 * afrx_sample_us() on the PC: a received burst's time (dmr_demod.h: samples since the receiver's start, Q4, in 32 bits,
 * so it wraps after 2^28 samples, 9.32 h at 8 kHz) to the CPU's microseconds, against the clock the task keeps from the
 * recording's halves (their ends against the input samples at 38.4 kHz; the receiver's samples at 8 kHz, resampled:
 * afrec_in_q4() as p25_phy.c's for AFREC_8K). The burst is a few ms old, as DMR's repeater mode asks for it; the time must come out a few ms
 * before now however long the receiver has run, not 13.4 minutes ahead after the wrap.
 *
 *   python -m pytest tests/firmware/test_afrx_clock.py
 */

#include <inttypes.h>
#include <stdio.h>

#include "afrx.c"

/* ---- what afrx.c calls, never reached here ---- */
void vTaskDelay(const TickType_t t) { (void)t; }
TickType_t xTaskGetTickCount(void) { return 0; }
uint32_t systime_get_us(void) { return 0; }
int afrec_read(int16_t out[256], bool *half_end) { (void)out; (void)half_end; return 0; }
bool afrec_start(uint32_t bw, uint8_t rate) { (void)bw; (void)rate; return true; }
void afrec_ring(int16_t *ring, uint32_t n) { (void)ring; (void)n; }
bool afrec_start(uint32_t bw, bool parts) { (void)bw; (void)parts; return true; }
void afrec_stop(void) {}
uint32_t afrec_edge_due_us(void) { return 0; }
bool afrec_edge(uint32_t *us, uint64_t *in_end) { (void)us; (void)in_end; return false; }
volatile uint32_t afrec_stats[6];
#define RS_DELAY_Q4 ((279 * 16) / 10) // the resampler's delay, as p25_phy.c
int64_t afrec_in_q4(int64_t out_q4) { return (out_q4 * 24) / 5 - RS_DELAY_Q4 + 16; }
void modem_set_mod_scale(uint32_t scale) { (void)scale; }
void overlay_claim(int which) { (void)which; }
void overlay_release(void) {}
int p25_phy_tx_begin(bool low_power) { (void)low_power; return -1; }
int p25_phy_tx_begin_at(bool low_power, uint32_t at) { (void)low_power; (void)at; return -1; }
void p25_phy_tx_end(void) {}
uint32_t p25_phy_tx_level(void) { return 0; }
void p25_phy_tx_pad(void) {}
void p25_phy_tx_reset(void) {}
volatile uint32_t p25_phy_tx_underrun;
void sound_mic_start(void) {}
void soundStopMicCapture(void) {}
void voice_play_start(const voice_play_cfg_t *cfg) { (void)cfg; }
void voice_play_stop(void) {}
TaskHandle_t xTaskCreateStatic(TaskFunction_t f, const char *const name, const configSTACK_DEPTH_TYPE depth, void *const arg,
                               UBaseType_t prio, StackType_t *const stack, StaticTask_t *const tcb)
{
    (void)f; (void)name; (void)depth; (void)arg; (void)prio; (void)stack; (void)tcb;
    return NULL;
}

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("  FAIL: ");                                                                                       \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

#define OFF 0x12345678u // the halves' offset: a half's end as seen less its input samples' time (us)

/* the task's clock after `samples` samples, every half's end
   seen on time, then a burst whose symbol 0 is `age_q4` (1/16 samples) older than the newest sample */
static void one(const char *name, uint64_t samples, int32_t age_q4)
{
    clk_samples = samples;
    clk_lost = 0;
    clk_n = CLOCK_EDGES;
    for (int i = 0; i < CLOCK_EDGES; i++) {
        clk_off[i] = OFF;
    }
    int64_t burst_q4 = (int64_t)(samples << 4) - age_q4; // its true time (before the start: negative, as dmr_demod.c's t)
    uint32_t at = (uint32_t)burst_q4;            // as dmr_demod.c gives it: (rebased << 4) + (t >> (Q - 4))
    uint32_t want = OFF + (uint32_t)((afrec_in_q4(burst_q4) * 625) / 384);
    uint32_t now = OFF + (uint32_t)(samples * 125u) - RS_DELAY_Q4 * 625 / 384; // the newest sample's end
    uint32_t us = 0;
    bool ok = afrx_sample_us(at, &us);
    CHECK(ok, "%s: no clock", name);
    CHECK(us == want, "%s: %" PRIu32 " us, want %" PRIu32 " (off by %+" PRId32 " us)", name, us, want,
          (int32_t)(us - want));
    int32_t ahead = (int32_t)(us - now); // the sample's end: its age before now, give or take a sample
    int32_t age_us = age_q4 * 125 / 16;
    CHECK((ahead <= 125 - age_us) && (ahead >= -age_us - 125), "%s: %+" PRId32 " us from now, its age %" PRId32 " us",
          name, ahead, age_us);
}

int main(void)
{
    const uint64_t wrap = 1ull << 28; // the burst time's wrap, in samples
    char name[64];

    // before the wrap: the time as before, for any age the ring holds (DMR_DEMOD_RING: 2048 samples)
    for (uint64_t s = 4096; s < wrap; s = s * 3 + 7) {
        for (int32_t age = 0; age < 2048 * 16; age += 5003) {
            snprintf(name, sizeof(name), "%" PRIu64 " samples, age %" PRId32, s, age);
            one(name, s, age);
        }
    }
    // a burst found just after the receiver's start (dmr_demod.c's t still negative: at near 2^32)
    one("a burst before the start", 50u, 300u * 16u);
    // a time slightly ahead of the newest sample (none asked today; the contract allows it)
    one("a sample 1/16 ahead", 5000u, -1);
    one("a sample 1/16 ahead, after the wrap", wrap + 5000u, -1);
    one("a sample 10 ms ahead, after the wrap", wrap + 5000u, -80 * 16);
    one("just before the wrap", wrap - 1, 300u * 16u);
    one("the burst before the wrap, now after it", wrap + 100u, 300u * 16u + 7u);
    one("both after the wrap (9.32 h)", wrap + 5000u, 240u * 16u + 3u);
    one("an hour after the wrap", wrap + 8000ull * 3600u, 1000u * 16u);
    one("after the second wrap (18.6 h)", 2 * wrap + 1234u, 2000u * 16u + 15u);
    one("after the third wrap (28 h)", 3 * wrap + 4321u, 17u);
    one("the sample count about to wrap (149 h)", (1ull << 32) - 10u, 500u * 16u);
    one("the sample count wrapped, the burst before", (1ull << 32) + 100u, 500u * 16u);
    one("the sample count wrapped, the burst after", (1ull << 32) + 4000u, 500u * 16u);

    printf("afrx_sample_us: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
