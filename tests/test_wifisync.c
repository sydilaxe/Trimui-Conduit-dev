/* Tempo over Wi-Fi (src/wifisync.c) without the network: packets handed over as they would come, the engine run on
 * a clock of the test's own. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/wifisync.h"

static int fails;
#define T(c, what) do { int ok_ = (c); printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); fails += !ok_; } while (0)

static double t_now;
static double fake_now(void) { return t_now; }
static uint64_t us(void) { return (uint64_t)llround(t_now * 1e6); }

static Engine *e;
static int usb;
static int usb_leads(void) { return usb; }
static void position(double pos, double bpm, int play, double t) { eng_wifi_pos(e, pos, bpm, play, t); }

/* the other unit: its sound at t */
static struct { double t0, pos0, bpm; int play, mode, there; uint32_t id; } L;
static double lead_pos(double t) { return L.pos0 + (L.play ? (t - L.t0) * L.bpm / 15.0 : 0.0); }

static void packet(double sent)
{
    uint8_t b[SYNC_PKT_LEN] = "HI5S";
    float bpm = (float)L.bpm;
    double wire = lead_pos(sent) + (L.play ? SYNC_WIRE_LEAD_US * 1e-6 * L.bpm / 15.0 : 0.0);
    uint64_t at = (uint64_t)llround((sent + 1000.0) * 1e6); /* its clock isn't ours */
    b[4] = 1, b[5] = (uint8_t)L.play, b[6] = (uint8_t)L.mode;
    memcpy(b + 8, &L.id, 4), memcpy(b + 12, &bpm, 4), memcpy(b + 16, &wire, 8), memcpy(b + 24, &at, 8);
    sync_handle_packet(b, SYNC_PKT_MIN, us());
}

/* s seconds of sound and thread; a packet every 0.1 s, up to 12 ms late. The worst error of the last second, in ms */
static double next, due, sent;
static double run(double s)
{
    static float in[128 * 2], out[128 * 2];
    double worst = 0, end = t_now + s;
    if (next < t_now) next = t_now;
    while (t_now < end) {
        if (L.there && due < 0 && t_now >= next) sent = next, due = next + (rand() % 13) * 0.001, next += 0.1;
        if (due >= 0 && t_now >= due) { if (L.there) packet(sent); due = -1; }
        sync_elect(us());
        ws_turn(t_now);
        eng_push_input(e, in, 128);
        eng_render(e, out, 128);
        t_now += 128.0 / CD_SR;
        if (t_now > end - 1 && L.there && L.play && e->tr.running) {
            double d = e->tr.phase - lead_pos(t_now) / 16.0;
            d = fabs(d - floor(d + 0.5)) * 240000.0 / L.bpm;
            if (d > worst) worst = d;
        }
    }
    return worst;
}

static void start(int mode)
{
    if (e) eng_free(e), free(e);
    e = calloc(1, sizeof *e);
    eng_init(e, 4);
    t_now = 100, usb = 0, next = 0, due = -1;
    e->now = fake_now, e->lat_frames = 0;
    ws_init(e, &(WsConfig){ usb_leads, position });
    sync_core_init(ws_clock(), 50);
    e->p[P_WIFI] = (float)mode;
    ws_force(mode);
    memset(&L, 0, sizeof L);
    L.t0 = t_now, L.pos0 = 5.3, L.bpm = 128, L.play = 1, L.mode = SYNC_AUTO, L.there = 1, L.id = 99;
}

int main(void)
{
    char m[160];
    static uint8_t b[SYNC_PKT_LEN];
    float bpm;
    double pos;

    /* following: whatever Sync to says */
    start(SYNC_FOLLOW);
    double off = run(8);
    snprintf(m, sizeof m, "following: at the leader's tempo, %.1f ms off at worst with packets up to 12 ms late", off);
    T(e->tr.wifi && e->tr.running && fabs(e->tr.bpm - 128) < 0.01 && off < 8 && ws_status().following, m);
    L.pos0 = lead_pos(t_now), L.t0 = t_now, L.bpm = 97.5;
    off = run(5);
    snprintf(m, sizeof m, "a change of tempo is followed (%.1f ms)", off);
    T(fabs(e->tr.bpm - 97.5) < 0.01 && off < 8, m);
    L.pos0 = lead_pos(t_now), L.play = 0;
    run(1);
    T(!e->tr.running, "it stops with the leader");
    L.play = 1, L.t0 = t_now, L.pos0 = 0;
    off = run(5);
    snprintf(m, sizeof m, "and starts with it (%.1f ms)", off);
    T(e->tr.running && off < 8, m);
    L.there = 0, run(5);
    T(!e->tr.following && !ws_status().following, "the leader gone: the transport is Conduit's again");

    /* auto */
    start(SYNC_AUTO);
    run(4);
    T(ws_status().following && e->tr.wifi, "Auto, no loop yet: it follows, even with the lowest id");
    e->p[P_TEMPO_ON] = 1, e->p[P_TEMPO] = 90;
    run(1);
    T(ws_status().following && fabs(e->tr.bpm - 128) < 0.01, "and stays with that leader when it has a tempo of its own");
    start(SYNC_AUTO);
    L.there = 0, e->p[P_TEMPO_ON] = 1, e->p[P_TEMPO] = 90, run(1);
    L.there = 1, run(3);
    T(ws_status().leading && !e->tr.wifi, "Auto with a tempo: it can lead");
    sync_make_packet(b, us());
    memcpy(&bpm, b + 12, 4), memcpy(&pos, b + 16, 8);
    int run_, fol;
    double want, wbpm;
    eng_heard(e, t_now, &want, &wbpm, &run_, &fol);
    pos -= SYNC_WIRE_LEAD_US * 1e-6 * bpm / 15.0;
    T(fabsf(bpm - 90) < 0.01f && b[5] == 1 && fabs(pos - want) < 0.01, "and says its tempo, that it plays, and where its sound is");

    /* lead */
    start(SYNC_LEAD);
    run(3);
    T(ws_status().leading && !e->tr.wifi, "Lead: never follows");

    /* passing on what comes by cable */
    start(SYNC_AUTO);
    usb = 1, e->p[P_CLOCK] = CLOCK_AUTO;
    for (int i = 0; i < 100; i++) eng_link_pos(e, (t_now - 100) * 8, 120, 1, t_now), run(0.02);
    T(ws_status().leading && e->tr.linked && !e->tr.wifi && fabs(e->tr.bpm - 120) < 0.01, "a Brick on the USB link is followed, and passed on");
    start(SYNC_OFF);
    e->p[P_CLOCK] = CLOCK_INTERNAL, L.there = 0;
    for (int i = 0; i < 20; i++) eng_link_pos(e, (t_now - 100) * 8, 120, 1, t_now), run(0.02);
    T(!e->tr.following, "Sync to Internal still ignores the USB link");

    eng_free(e), free(e);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
