// Host-only tests of Shore's tide (ebb when idle, return on a key press),
// typing energy, and the master/secondary split of the wave state.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef uint32_t layer_state_t;
#define L_BASE 0
#define L_EN 1
#define L_SE 2
#define L_FR 3
#define L_NUMSYM 4
#define L_NAV 5
#define L_FRSYM 6
static inline bool layer_state_cmp(layer_state_t s, int layer) { return (s & (1u << layer)) != 0; }

static uint32_t mock_ms;
static bool mock_master = true, mock_left = true, mock_connected = true;
static uint8_t mock_leds[7][3];
static bool mock_flushed;
static void set_c(int i, uint8_t r, uint8_t g, uint8_t b) { mock_leds[i][0] = r; mock_leds[i][1] = g; mock_leds[i][2] = b; }
static void set_all(uint8_t r, uint8_t g, uint8_t b) { for (int i = 0; i < 7; i++) set_c(i, r, g, b); }
static void flush(void) { mock_flushed = true; }
#include "rgblight_drivers.h"
const rgblight_driver_t rgblight_driver = {set_c, set_all, flush};
#include "../shore_lighting.h"

#define S 1000u
#define MIN (60u * S)
#define FRAME 34u

void rgblight_enable_noeeprom(void) {}
void rgblight_mode_noeeprom(int mode) { (void)mode; }
uint32_t sync_timer_read32(void) { return mock_ms; }
uint32_t timer_read32(void) { return mock_ms; }
uint32_t timer_elapsed32(uint32_t t) { return mock_ms - t; }
bool is_keyboard_master(void) { return mock_master; }
bool is_keyboard_left(void) { return mock_left; }
bool is_transport_connected(void) { return mock_connected; }
int usb_device_state_get_configure_state(void) { return USB_DEVICE_STATE_CONFIGURED; }
void transaction_register_rpc(int id, void (*cb)(uint8_t, const void *, uint8_t, void *)) { (void)id; (void)cb; }

// Packets the master sends, per step, for the split test.
static shore_packet_t sent[8];
static int nsent;
bool transaction_rpc_send(int id, uint8_t size, const void *arg) {
    (void)id;
    assert(size == sizeof(shore_packet_t));
    if (nsent < 8) memcpy(&sent[nsent++], arg, size);
    return true;
}

static int led_sum(void) {
    int s = 0;
    for (int i = 0; i < 7; i++) s += mock_leds[i][0] + mock_leds[i][1] + mock_leds[i][2];
    return s;
}
static float tide_now(void) { return shore_tide_at(mock_ms, &shore_remote); }

// Advance time in loop-sized steps, pressing keys at `keys_per_s`.
static void run_for(uint32_t ms, float keys_per_s, layer_state_t state) {
    uint32_t end = mock_ms + ms;
    float due = 0.0f;
    while (mock_ms < end) {
        mock_ms += FRAME;
        due += keys_per_s * FRAME / 1000.0f;
        while (due >= 1.0f) {
            shore_note_key();
            due -= 1.0f;
        }
        shore_task(state);
    }
}

static void start(void) {
    mock_ms = 0;
    shore_init();
    run_for(20 * S, 0, 0); // through the power-up entrance
}

// The shoreline's bounds: no LED lit at tide 0, all fully lit at tide 1,
// and the beach dries before the sea.
static void test_tide_bounds(void) {
    float beach_max = 0.0f, sea_min = 1.0f;
    for (int half = 0; half < 2; half++) {
        for (int i = 0; i < SHORE_LOCAL_LEDS; i++) {
            float x = shore_from_sea(shore_u[i], half == 0);
            assert(shore_tide_coverage(x, shore_v[i], 0.0f) == 0.0f);
            assert(shore_tide_coverage(x, shore_v[i], 0.99999f) > 0.999f);
            float c = shore_tide_coverage(x, shore_v[i], 0.5f);
            if (shore_beachness(x) > 0.5f) {
                if (c > beach_max) beach_max = c;
            } else if (c < sea_min) {
                sea_min = c;
            }
        }
    }
    assert(beach_max < sea_min);
}

// Full energy makes waves about twice as frequent (and the sea bias makes
// them larger, so a little more than that).
static void test_tempo(void) {
    for (uint32_t seed = 1; seed < 60; seed++) {
        shore_wave_t calm = {.seed = shore_hash32(seed), .index = seed};
        shore_wave_t rough = calm;
        shore_generate_wave(&calm, true, 0.0f);
        shore_generate_wave(&rough, true, 1.0f);
        assert(rough.total_ms * 10 < calm.total_ms * 6);
        assert(rough.size >= calm.size);
    }
}

// A short burst barely moves the energy; sustained typing does; it falls back
// slowly.
static void test_energy(void) {
    start();
    assert(shore_energy == 0.0f);
    float peak = 0.0f;
    run_for(2 * S, 10.0f, 0); // frantic, but only 2 s
    for (int i = 0; i < 60; i++) {
        run_for(1 * S, 0, 0);
        if (shore_energy > peak) peak = shore_energy;
    }
    assert(peak < 0.03f);

    run_for(3 * MIN, 5.0f, 0); // sustained fast typing
    assert(shore_energy > 0.8f);
    float typing = shore_energy;
    run_for(150 * S, 0, 0); // 2.5 min pause: well down, not gone
    assert(shore_energy < 0.5f * typing && shore_energy > 0.15f);
    run_for(10 * MIN, 0, 0);
    assert(shore_energy < 0.05f);
}

// Idle: lit until 4 min, receding until 10 min, then dark. A key press
// brings the tide back over 5 s, starting at once.
static void test_ebb_and_return(void) {
    start();
    run_for(4 * MIN - 25 * S, 0, 0);
    assert(tide_now() == 1.0f && led_sum() > 0);
    run_for(3 * MIN, 0, 0); // 7 min idle
    assert(tide_now() > 0.2f && tide_now() < 0.8f);
    run_for(3 * MIN + 8 * S, 0, 0); // just past 10 min (20 s of entrance included)
    assert(tide_now() == 0.0f);
#if SHORE_IDLE_GLOW
    assert(led_sum() > 0); // the idle glow, not darkness
#else
    assert(led_sum() == 0);
#endif

    nsent = 0;
    mock_ms += FRAME;
    shore_note_key();
    shore_task(0);
    bool sent_return = false;
    for (int i = 0; i < nsent; i++) sent_return |= sent[i].return_start != 0;
    assert(sent_return); // sent at once, not with the next heartbeat
    float last = tide_now();
    assert(last < 0.05f);
    while (mock_ms - shore_remote.return_start < SHORE_RETURN_MS) {
        run_for(FRAME, 0, 0);
        assert(tide_now() >= last); // only rises
        last = tide_now();
    }
    run_for(200, 0, 0);
    assert(tide_now() == 1.0f && led_sum() > 0);
}

// A key during the ebb: the tide continues up from where it was.
static void test_partial_return(void) {
    start();
    run_for(6 * MIN, 0, 0);
    float before = tide_now();
    assert(before > 0.5f && before < 0.95f);
    mock_ms += FRAME;
    shore_note_key();
    shore_task(0);
    assert(tide_now() >= before - 0.01f);
    run_for(SHORE_RETURN_MS + 200, 0, 0);
    assert(tide_now() == 1.0f);
}

#if SHORE_IDLE_GLOW
// Over one breath with the tide out. At the low point only the sea edge
// glows: the sea half is never dark, the beach half is; the other LEDs go
// fully off. Sea-edge LEDs, lit throughout, have no channel blinking between
// 0 and on. Top LED dark, visibly breathing, and on the sea half below the
// normal calm baseline.
// cos^2 of the angle between two 8-bit colours (as light: proportional to
// the bytes). As an LED brightens through the low-light steps, its angle from
// its step-1 colour may only grow: this falls or holds.
static double colour_cos2(const uint8_t *a, const uint8_t *b) {
    double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    double na = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], nb = b[0] * b[0] + b[1] * b[1] + b[2] * b[2];
    return dot * dot / (na * nb);
}

static void idle_glow_side(bool left) {
    mock_left = left;
    start();
    uint8_t normal_lo[7][3];
    memset(normal_lo, 255, sizeof(normal_lo));
    run_for(2 * MIN, 0, 0);
    for (uint32_t end = mock_ms + 30 * S; mock_ms < end;) { // normal Shore
        mock_flushed = false;
        run_for(FRAME, 0, 0);
        for (int i = 0; i < 7; i++)
            for (int c = 0; c < 3; c++)
                if (mock_flushed && mock_leds[i][c] < normal_lo[i][c]) normal_lo[i][c] = mock_leds[i][c];
    }
    run_for(9 * MIN, 0, 0);
    assert(tide_now() == 0.0f);
    uint8_t lo[7][3], hi[7][3];
    memset(lo, 255, sizeof(lo));
    memset(hi, 0, sizeof(hi));
    int dark = 0;
    bool low_seen[7][SHORE_LOWLIGHT_STEP + 1] = {{false}};
    uint8_t low_col[7][SHORE_LOWLIGHT_STEP + 1][3];
    for (uint32_t end = mock_ms + SHORE_IDLE_BREATH_MS; mock_ms < end;) {
        mock_flushed = false;
        run_for(FRAME, 0, 0);
        if (!mock_flushed) continue;
        if (led_sum() == 0) dark++;
        for (int i = 0; i < 7; i++)
            for (int c = 0; c < 3; c++) {
                if (mock_leds[i][c] < lo[i][c]) lo[i][c] = mock_leds[i][c];
                if (mock_leds[i][c] > hi[i][c]) hi[i][c] = mock_leds[i][c];
            }
        for (int i = 0; i < 7; i++) { // the colour at each low step
            uint8_t *q = mock_leds[i], top = q[0] > q[1] ? q[0] : q[1];
            if (q[2] > top) top = q[2];
            if (top < 1 || top > SHORE_LOWLIGHT_STEP) continue;
            if (low_seen[i][top]) assert(memcmp(low_col[i][top], q, 3) == 0); // one colour per step
            memcpy(low_col[i][top], q, 3);
            low_seen[i][top] = true;
        }
    }
    assert(left ? dark == 0 : dark > 0); // only the sea edge glows at the low point
    bool breathing = false;
    for (int i = 0; i < 7; i++) {
        float low_point = i == 6 ? 0.0f : shore_idle_coverage(shore_from_sea(shore_u[i], left), shore_v[i], 0.0f);
        bool lit_at_low_point = lo[i][0] || lo[i][1] || lo[i][2];
        if (i != 6) assert(hi[i][0] || hi[i][1] || hi[i][2]); // every underglow LED breathes in
        uint8_t peak = hi[i][0] > hi[i][1] ? hi[i][0] : hi[i][1];
        if (hi[i][2] > peak) peak = hi[i][2];
        // Low-light colours: full or off channels at step 1, and as the LED
        // brightens no channel steps back and the hue moves one way only.
        uint8_t last[3] = {0, 0, 0};
        double cos2 = 1.0;
        for (int st = 1; st <= SHORE_LOWLIGHT_STEP; st++) {
            if (!low_seen[i][st]) continue;
            for (int c = 0; c < 3; c++) {
                if (st == 1) assert(low_col[i][st][c] <= 1);
                assert(low_col[i][st][c] >= last[c]);
                last[c] = low_col[i][st][c];
            }
            if (low_seen[i][1]) {
                double now = colour_cos2(low_col[i][st], low_col[i][1]);
                assert(now <= cos2 + 1e-9);
                cos2 = now;
            }
        }
        for (int c = 0; c < 3; c++) {
            if (lit_at_low_point) {
                assert(low_point > 0.0f);
                assert(lo[i][c] > 0 || hi[i][c] == 0); // sea edge: no blinking channel
            } else if (low_point == 0.0f) {
                assert(lo[i][c] == 0);                 // elsewhere: fully off at the low point
            }
            if (i == 6) assert(hi[i][c] == 0);         // top LED dark
            if (hi[i][c] > lo[i][c]) breathing = true;
            if (i != 6) assert(2 * hi[i][c] <= normal_lo[i][c]); // subtle: well below the normal baseline
        }
    }
    assert(breathing);
}
static void test_idle_glow_sea(void) { idle_glow_side(true); }
static void test_idle_glow_beach(void) { idle_glow_side(false); }

// Each breath lingers at the sea edge and reaches the beach only near its
// top: at least half of the glow for over half the breath at the sea-most
// LED, for under a third of it at the beach-most LED.
static void test_idle_reach(void) {
    float sea_x = 1e9f, beach_x = -1e9f;
    for (int half = 0; half < 2; half++)
        for (int i = 0; i < 6; i++) {
            float x = shore_from_sea(shore_u[i], half == 0);
            if (x < sea_x) sea_x = x;
            if (x > beach_x) beach_x = x;
        }
    int sea = 0, beach = 0, n = 0;
    for (uint32_t t = 0; t < SHORE_IDLE_BREATH_MS; t += 10, n++) {
        float reach = shore_idle_reach(t);
        if (shore_idle_coverage(sea_x, 0.33f, reach) >= 0.5f) sea++;
        if (shore_idle_coverage(beach_x, 0.33f, reach) >= 0.5f) beach++;
    }
    assert(sea * 2 > n);
    assert(beach > 0 && beach * 3 < n);
}
#endif

// Quantised colours: an LED's colour depends only on the step of its
// brightest channel, every channel follows that channel up, and the hue holds
// as well as the 8-bit steps allow (byte vectors, as the WS2812's light is
// proportional to its bytes).
static float hue_error(const uint8_t *q, float er, float eg, float eb) {
    float dot = q[0] * er + q[1] * eg + q[2] * eb;
    float nq = q[0] * q[0] + q[1] * q[1] + q[2] * q[2], ne = er * er + eg * eg + eb * eb;
    return 1.0f - dot * dot / (nq * ne); // sin^2 of the angle
}
static void test_colour_steps(void) {
    const uint32_t hexes[] = {SHORE_BASE_SEA_LED_1, SHORE_BASE_SEA_LED_3, SHORE_BASE_SEA_LED_7,
                              SHORE_BASE_BEACH_LED_1, SHORE_BASE_BEACH_LED_3, SHORE_BASE_BEACH_LED_7,
                              0x169B62, 0xFF883E, 0xFECC00, 0xEF4135, 0xFFFFFF};
    for (unsigned h = 0; h < sizeof(hexes) / sizeof(hexes[0]); h++) {
        shore_linear_rgb_t c = shore_linear_from_lab(shore_hex_to_lab(hexes[h]));
        uint8_t prev[3] = {0}, at_step[256][3];
        bool seen[256] = {false};
        for (int k = 0; k <= 100000; k++) {
            float in = (float)k / 100000.0f;
            uint8_t q[3];
            shore_rgb_scaled(c, in, &q[0], &q[1], &q[2]);
            uint8_t top = q[0] > q[1] ? q[0] : q[1];
            if (q[2] > top) top = q[2];
            for (int ch = 0; ch < 3; ch++) assert(q[ch] >= prev[ch]); // follows up
            memcpy(prev, q, 3);
            if (seen[top]) assert(memcmp(at_step[top], q, 3) == 0); // one colour per step
            memcpy(at_step[top], q, 3);
            seen[top] = true;
            if (top >= 3) { // the hue within 8 degrees
                float e = hue_error(q, shore_encode_linear(c.r * in), shore_encode_linear(c.g * in),
                                    shore_encode_linear(c.b * in));
                assert(e <= 0.0194f); // sin^2(8 degrees)
            }
        }
    }
}

#if SHORE_IDLE_GLOW
// The low-light ladder: at step 1 a full-and-off colour; up to step
// SHORE_LOWLIGHT_STEP no channel steps back, so the hue moves one way only;
// from that step, the plain colour; and each step has one colour all the way.
static void test_low_light(void) {
    const uint32_t hexes[] = {SHORE_BASE_SEA_LED_1, SHORE_BASE_SEA_LED_3, SHORE_BASE_SEA_LED_7,
                              SHORE_BASE_BEACH_LED_1, SHORE_BASE_BEACH_LED_3, SHORE_BASE_BEACH_LED_7,
                              0x169B62, 0xFF883E, 0xFECC00, 0xEF4135, 0xFFFFFF};
    for (unsigned h = 0; h < sizeof(hexes) / sizeof(hexes[0]); h++) {
        shore_linear_rgb_t c = shore_linear_from_lab(shore_hex_to_lab(hexes[h]));
        shore_lowlight_t ladder = shore_lowlight_ladder(c);
        uint8_t at_step[256][3], prev[3] = {0};
        bool seen[256] = {false};
        double cos2 = 1.0;
        for (int k = 0; k <= 100000; k++) {
            float in = (float)k / 100000.0f;
            uint8_t q[3], plain[3];
            shore_rgb_lowlight(c, in, ladder, 1.0f, &q[0], &q[1], &q[2]);
            shore_rgb_scaled(c, in, &plain[0], &plain[1], &plain[2]);
            uint8_t top = q[0] > q[1] ? q[0] : q[1];
            if (q[2] > top) top = q[2];
            if (seen[top]) assert(memcmp(at_step[top], q, 3) == 0);
            memcpy(at_step[top], q, 3);
            seen[top] = true;
            for (int ch = 0; ch < 3; ch++) assert(q[ch] >= prev[ch]);
            memcpy(prev, q, 3);
            if (top == 1)
                for (int ch = 0; ch < 3; ch++) assert(q[ch] == ((ladder.rise >> ch) & 1u));
            if (top >= 1 && top <= SHORE_LOWLIGHT_STEP) { // the hue moves one way
                double now = colour_cos2(q, at_step[1]);
                assert(now <= cos2 + 1e-9);
                cos2 = now;
            }
            if (top >= SHORE_LOWLIGHT_STEP) assert(memcmp(q, plain, 3) == 0);
        }
    }
}
#endif

// The secondary renders exactly the master's frames from the packets alone.
typedef struct {
    uint8_t npk, flushed;
    shore_packet_t pk[8];
    uint8_t leds[21];
} step_t;

static layer_state_t scenario_state(uint32_t t) { return (t > 3 * MIN && t < 5 * MIN) ? (1u << L_SE) : 0; }
static float scenario_keys(uint32_t t) {
    if (t > 30 * S && t < 32 * S) return 10.0f;  // burst
    if (t > 1 * MIN && t < 4 * MIN) return 4.5f;  // sustained typing
    if (t > 15 * MIN && t < 15 * MIN + 100) return 20.0f; // a key after the ebb
    return 0.0f;
}
#define SCENARIO_MS (16u * MIN)

static void test_split_identity(void) {
    int fd[2];
    assert(pipe(fd) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) { // master
        close(fd[0]);
        mock_master = true;
        mock_ms = 0;
        shore_init();
        float due = 0.0f;
        while (mock_ms < SCENARIO_MS) {
            mock_ms += FRAME;
            nsent = 0;
            mock_flushed = false;
            due += scenario_keys(mock_ms) * FRAME / 1000.0f;
            while (due >= 1.0f) {
                shore_note_key();
                due -= 1.0f;
            }
            shore_task(scenario_state(mock_ms));
            step_t st = {.npk = (uint8_t)nsent, .flushed = mock_flushed};
            memcpy(st.pk, sent, sizeof(sent));
            memcpy(st.leds, mock_leds, sizeof(st.leds));
            assert(write(fd[1], &st, sizeof(st)) == (ssize_t)sizeof(st));
        }
        close(fd[1]);
        _exit(0);
    }
    close(fd[1]); // secondary: fresh state
    mock_master = false;
    mock_ms = 0;
    shore_init();
    step_t st;
    int compared = 0, idle = 0, lit = 0;
    while (read(fd[0], &st, sizeof(st)) == (ssize_t)sizeof(st)) {
        mock_ms += FRAME;
        mock_flushed = false;
        for (int i = 0; i < st.npk; i++) shore_slave_callback(sizeof(shore_packet_t), &st.pk[i], 0, NULL);
        shore_task(scenario_state(mock_ms));
        assert(mock_flushed == st.flushed);
        if (st.flushed) {
            assert(memcmp(mock_leds, st.leds, sizeof(st.leds)) == 0);
            compared++;
            if (shore_tide_at(mock_ms, &shore_remote) == 0.0f) idle++;
            if (led_sum() > 0) lit++;
        }
    }
    int status;
    waitpid(pid, &status, 0);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(compared > 1000 && idle > 0 && lit > 1000);
    printf("  split: %d identical frames (%d lit, %d with the tide out)\n", compared, lit, idle);
}

static void run(const char *name, void (*test)(void)) {
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        test();
        fflush(stdout);
        _exit(0);
    }
    int status;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("FAIL: %s\n", name);
        exit(1);
    }
    printf("  ok: %s\n", name);
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0); // forked tests must not repeat buffered output
    run("tide bounds", test_tide_bounds);
    run("tempo", test_tempo);
    run("energy", test_energy);
    run("ebb and return", test_ebb_and_return);
    run("partial return", test_partial_return);
#if SHORE_IDLE_GLOW
    run("idle glow, sea half", test_idle_glow_sea);
    run("idle glow, beach half", test_idle_glow_beach);
    run("idle glow reach", test_idle_reach);
#endif
    run("colour steps", test_colour_steps);
#if SHORE_IDLE_GLOW
    run("low-light colours", test_low_light);
#endif
    run("split identity", test_split_identity);
    printf("PASS: tide, typing energy, colour steps, low-light colours, split identity\n");
    return 0;
}
