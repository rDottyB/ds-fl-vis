#include "engine.h"
#include "mixer.h"
#include "synthkit.h"
#include "project.h"
#include "export.h"
#include "instr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int fails = 0;
#define CHECK(c)                                                                                                                           \
    do {                                                                                                                                   \
        if (!(c)) {                                                                                                                        \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);                                                                            \
            fails++;                                                                                                                       \
        }                                                                                                                                  \
    } while (0)

static Mixer M;
static Project P;
static const int16_t k_impulse[4] = { 30000, 0, 0, 0 };
#define RATE 32768
static const double SP_STEP = RATE * 60.0 / (140 * 4);

static int render_find(Transport *t, uint32_t n, uint32_t *pos, int maxPos)
{
    int16_t *buf = malloc(n * 4);
    mixer_render(&M, &P, t, buf, n);
    int k = 0;
    for (uint32_t i = 0; i < n; i++)
        if (buf[i * 2] > 1000 && k < maxPos) pos[k++] = i;
    free(buf);
    return k;
}

static int cancel_at_half(int pct, void *u)
{
    (void)u;
    return pct >= 50;
}

static void setup_linear(void)
{
    engine_default_project(&P);
    P.noteCount = 0;
    engine_rebuild_cache(&P);
    P.curPat = 1;
    for (int c = 0; c < DSFL_CHANNELS; c++) {
        P.ch[c].vol = 127;
        P.ch[c].mixTrack = 0;
        P.ch[c].flags = 0;
    }
    mixer_free(&M);
    mixer_init(&M, RATE);
    M.masterQ8 = 256;
    mixer_set_clipper(&M, 100, 100);
    for (int c = 0; c < DSFL_CHANNELS; c++) mixer_set_sample(&M, c, k_impulse, 4, RATE);
}

static void test_timing(void)
{
    Transport t;
    uint32_t pos[64];
    setup_linear();
    for (int s = 0; s < 16; s++) P.pat[1].steps[0][s].on = 1;
    transport_start(&t);
    mixer_start_transport(&M);
    int k = render_find(&t, (uint32_t)(SP_STEP * 16) + 10, pos, 64);
    CHECK(k == 16 || k == 17);
    double worst = 0;
    for (int i = 0; i < 16 && i < k; i++) {
        double e = fabs(pos[i] - i * SP_STEP);
        if (e > worst) worst = e;
    }
    printf("  16ths @140: worst error %.2f samples (%.3f ms)\n", worst, worst * 1000.0 / RATE);
    CHECK(worst <= 1.5);

    setup_linear();
    P.pat[1].steps[0][0].on = 3;
    P.pat[1].steps[0][1].on = 4;
    transport_start(&t);
    mixer_start_transport(&M);
    k = render_find(&t, (uint32_t)(SP_STEP * 2), pos, 64);
    CHECK(k == 7);
    if (k == 7) CHECK(fabs((pos[1] - pos[0]) - SP_STEP / 3) <= 1.5 && fabs((pos[4] - pos[3]) - SP_STEP / 4) <= 1.5);

    for (int sw = 25; sw <= 75; sw += 50) {
        setup_linear();
        P.swing = (uint8_t)sw;
        for (int s = 0; s < 4; s++) P.pat[1].steps[0][s].on = 1;
        transport_start(&t);
        mixer_start_transport(&M);
        k = render_find(&t, (uint32_t)(SP_STEP * 4), pos, 64);
        CHECK(k == 4);
        if (k == 4) {
            printf("  swing %d%%: odd step late by %.1f samples (expect %.1f)\n", sw, pos[1] - SP_STEP, SP_STEP * sw / 100);
            CHECK(fabs(pos[1] - SP_STEP - SP_STEP * sw / 100) <= 1.5 && fabs(pos[2] - 2 * SP_STEP) <= 1.5);
        }
    }
    setup_linear();
    P.swing = 75;
    P.ch[0].flags |= CH_FLAG_NOSWING;
    for (int s = 0; s < 4; s++) P.pat[1].steps[0][s].on = 1;
    transport_start(&t);
    mixer_start_transport(&M);
    k = render_find(&t, (uint32_t)(SP_STEP * 4), pos, 64);
    CHECK(k == 4);
    if (k == 4) {
        printf("  swing 75%% on a channel set to ignore it: odd step off by %.1f samples\n", pos[1] - SP_STEP);
        CHECK(fabs(pos[1] - SP_STEP) <= 1.5);
    }
    P.ch[0].flags = (uint8_t)(P.ch[0].flags & (0xFFu ^ CH_FLAG_NOSWING));
    setup_linear();
    P.pat[1].steps[0][0].on = 1;
    P.pat[1].steps[0][0].vel = 64;
    transport_start(&t);
    mixer_start_transport(&M);
    int16_t buf[64];
    mixer_render(&M, &P, &t, buf, 32);
    printf("  velocity 64 -> %d (full = ~29760)\n", buf[0]);
    CHECK(buf[0] > 14000 && buf[0] < 16000);
}

static int16_t s_tone[RATE * 2];

static void test_notes_and_slides(void)
{
    Transport t;
    setup_linear();
    for (int i = 0; i < RATE * 2; i++) s_tone[i] = (int16_t)(16000 * sin(2 * M_PI * 220.0 * i / RATE));
    mixer_set_sample(&M, 0, s_tone, RATE * 2, RATE);

    Note n = { 0, 4 * DSFL_TICKS_PER_STEP, 60, 127, 0, 1, 0, { 0, 0, 0 } };
    engine_note_add(&P, &n);
    transport_start(&t);
    mixer_start_transport(&M);
    uint32_t len = (uint32_t)(SP_STEP * 8);
    int16_t *buf = malloc(len * 4);
    mixer_render(&M, &P, &t, buf, len);
    int lastLoud = 0;
    for (uint32_t i = 0; i < len; i++)
        if (abs(buf[i * 2]) > 300) lastLoud = (int)i;
    double endSteps = lastLoud / SP_STEP;
    printf("  note 4 steps long -> sound ends at %.2f steps\n", endSteps);
    CHECK(endSteps > 4.0 && endSteps < 4.15);

    engine_clear_channel(&P, 1, 0);
    P.ch[0].flags = CH_FLAG_MONO;
    Note a = { 0, 8 * DSFL_TICKS_PER_STEP, 60, 127, 0, 1, 0, { 0, 0, 0 } };
    Note s = { 2 * DSFL_TICKS_PER_STEP, 2 * DSFL_TICKS_PER_STEP, 72, 127, 0, 1, NOTE_SLIDE, { 0, 0, 0 } };
    engine_note_add(&P, &a);
    engine_note_add(&P, &s);
    transport_start(&t);
    mixer_start_transport(&M);
    mixer_render(&M, &P, &t, buf, (uint32_t)(SP_STEP * 6));
    int z1 = 0, z2 = 0;
    for (int i = 1; i < (int)SP_STEP; i++)
        if (buf[(i - 1) * 2] < 0 && buf[i * 2] >= 0) z1++;
    for (int i = (int)(SP_STEP * 5) + 1; i < (int)(SP_STEP * 6); i++)
        if (buf[(i - 1) * 2] < 0 && buf[i * 2] >= 0) z2++;
    printf("  slide: %d -> %d cycles per step (expect x2 = one octave)\n", z1, z2);
    CHECK(z1 > 0 && abs(z2 - 2 * z1) <= 1);
    int voices = 0;
    for (int i = 0; i < MIX_VOICES; i++) voices += M.v[i].active;
    CHECK(voices == 1);
    free(buf);
}

static void test_inserts(void)
{
    Transport t;
    uint32_t pos[8];
    setup_linear();
    P.pat[1].steps[2][0].on = 1;
    P.ch[2].mixTrack = 5;
    M.trackMeters = 1;
    transport_start(&t);
    mixer_start_transport(&M);
    CHECK(render_find(&t, 64, pos, 8) == 1);
    uint16_t pk[MIX_TRACKS][2];
    int cl;
    mixer_take_peaks(&M, pk, &cl);
    CHECK(pk[5][0] > 20000 && pk[3][0] == 0);
    P.mix[5].mute = 1;
    transport_start(&t);
    mixer_start_transport(&M);
    CHECK(render_find(&t, 64, pos, 8) == 0);
    P.mix[5].mute = 0;
    P.mix[5].vol = 50;
    transport_start(&t);
    mixer_start_transport(&M);
    int16_t b[16];
    mixer_render(&M, &P, &t, b, 8);
    CHECK(b[0] > 10000 && b[0] < 16500);
}

static void test_choke_and_clipper(void)
{
    Transport t;
    setup_linear();
    static int16_t tone[32768];
    for (int i = 0; i < 32768; i++) tone[i] = (int16_t)(20000 * sin(i * 0.05));
    mixer_set_sample(&M, 0, tone, 32768, RATE);
    for (int s = 0; s < 16; s++) P.pat[1].steps[0][s].on = 4;
    transport_start(&t);
    mixer_start_transport(&M);
    int16_t *buf = malloc(RATE * 4);
    mixer_render(&M, &P, &t, buf, RATE);
    int jump = 0;
    for (int i = 1; i < RATE; i++) {
        int d = abs(buf[i * 2] - buf[(i - 1) * 2]);
        if (d > jump) jump = d;
    }
    printf("  choke: max step %d\n", jump);
    CHECK(jump < 4000);
    free(buf);

    mixer_free(&M);
    mixer_init(&M, RATE);
    mixer_set_clipper(&M, 70, 100);
    int prev = -1, mono = 1;
    for (int i = 0; i <= MIX_CLIP_TAB; i++) {
        if (M.clipTab[i] < prev) mono = 0;
        prev = M.clipTab[i];
    }
    CHECK(mono && M.clipTab[512] == 16384);
    static int16_t loud[8192];
    for (int i = 0; i < 8192; i++) loud[i] = (int16_t)(32767 * sin(i * 0.02));
    transport_stop(&t);
    for (int c = 0; c < 6; c++) {
        mixer_set_sample(&M, c, loud, 8192, RATE);
        P.ch[c].vol = 127;
        mixer_preview(&M, c, 0);
    }
    int16_t b2[4096 * 2];
    mixer_render(&M, &P, &t, b2, 4096);
    int pk = 0;
    for (int i = 0; i < 8192; i++)
        if (abs(b2[i]) > pk) pk = abs(b2[i]);
    printf("  clipper: 6 full-scale sines -> peak %d\n", pk);
    CHECK(pk <= 32767 && pk > 30000);
}

static void test_delay_and_export(void)
{
    Transport t;
    setup_linear();
    P.pat[1].steps[2][0].on = 1;
    P.ch[2].mixTrack = 3;
    P.mix[3].send = 127;
    P.delayTime = 1;
    P.delayFb = 0;
    transport_start(&t);
    mixer_start_transport(&M);
    uint32_t n = (uint32_t)(SP_STEP * 6);
    int16_t *buf = malloc(n * 4);
    mixer_render(&M, &P, &t, buf, n);
    int echoAt = -1;
    for (uint32_t i = 100; i < n; i++)
        if (buf[i * 2] > 8000) {
            echoAt = (int)i;
            break;
        }
    printf("  delay 1/8.: echo at %.2f steps (expect 3.00)\n", echoAt / SP_STEP);
    CHECK(echoAt > 0 && (echoAt / SP_STEP) > 2.97 && (echoAt / SP_STEP) < 3.03);
    free(buf);

    engine_default_project(&P);
    mixer_free(&M);
    mixer_init(&M, RATE);
    static const int kit[6] = { KIT_808, KIT_KICK, KIT_CLAP, KIT_HAT, KIT_SNARE, KIT_PERC };
    int16_t *bufs[6];
    for (int c = 0; c < 6; c++) {
        uint32_t bytes, k = synth_make(kit[c], &bufs[c], &bytes);
        mixer_set_sample(&M, c, bufs[c], k, SYNTH_RATE);
    }
    char err[48];
    CHECK(export_wav(&P, &M, "/tmp/dsfl_loop.wav", 0, NULL, NULL, err, sizeof(err)) == 1);
    FILE *f = fopen("/tmp/dsfl_loop.wav", "rb");
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);
    double frames = (sz - 44) / 4.0, expect = SP_STEP * 32;
    printf("  export loop: %.0f frames (2 bars = %.0f)\n", frames, expect);
    CHECK(fabs(frames - expect) < 2);
    CHECK(export_wav(&P, &M, "/tmp/dsfl_song.wav", 1, NULL, NULL, err, sizeof(err)) == 1);
    f = fopen("/tmp/dsfl_song.wav", "rb");
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fclose(f);
    printf("  export song: %.1f bars incl. 2-bar tail\n", (sz - 44) / 4.0 / (SP_STEP * 16));
    CHECK(fabs((sz - 44) / 4.0 / (SP_STEP * 16) - 10) < 0.01);
    CHECK(fabs((double)export_frames(&P, RATE, 1) - (sz - 44) / 4.0) < 1);
    remove("/tmp/dsfl_cancel.wav");
    CHECK(export_wav(&P, &M, "/tmp/dsfl_cancel.wav", 1, cancel_at_half, NULL, err, sizeof(err)) == 0 && !strcmp(err, "Cancelled"));
    f = fopen("/tmp/dsfl_cancel.wav", "rb");
    FILE *tf = fopen("/tmp/dsfl_cancel.wav.tmp", "rb");
    CHECK(!f && !tf);
    if (f) fclose(f);
    if (tf) fclose(tf);
    printf("  cancelled export leaves no file behind\n");
    for (int c = 0; c < 6; c++) free(bufs[c]);
}

static void put16(FILE *f, int v)
{
    fputc(v & 255, f);
    fputc((v >> 8) & 255, f);
}
static void put32(FILE *f, unsigned v)
{
    put16(f, v & 0xFFFF);
    put16(f, v >> 16);
}

static void render_demo(void)
{
    Transport t;
    engine_default_project(&P);
    mixer_free(&M);
    mixer_init(&M, RATE);
    mixer_set_clipper(&M, P.clipThresh, P.clipPost);
    static const int kit[6] = { KIT_808, KIT_KICK, KIT_CLAP, KIT_HAT, KIT_SNARE, KIT_PERC };
    int16_t *bufs[6];
    for (int c = 0; c < 6; c++) {
        uint32_t bytes, n = synth_make(kit[c], &bufs[c], &bytes);
        mixer_set_sample(&M, c, bufs[c], n, SYNTH_RATE);
    }
    double bar = RATE * 60.0 / 140 * 4;
    uint32_t n = (uint32_t)(bar * 4);
    int16_t *out = malloc(n * 4);
    transport_start(&t);
    mixer_start_transport(&M);
    for (uint32_t done = 0; done < n;) {
        uint32_t blk = n - done < 1024 ? n - done : 1024;
        mixer_render(&M, &P, &t, out + done * 2, blk);
        done += blk;
    }
    FILE *f = fopen("/tmp/dsfl_m2_demo.wav", "wb");
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + n * 4);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);
    put16(f, 2);
    put32(f, RATE);
    put32(f, RATE * 4);
    put16(f, 4);
    put16(f, 16);
    fwrite("data", 1, 4, f);
    put32(f, n * 4);
    fwrite(out, 4, n, f);
    fclose(f);
    double rms = 0;
    int pk = 0;
    for (uint32_t i = 0; i < n * 2; i++) {
        if (abs(out[i]) > pk) pk = abs(out[i]);
        rms += (double)out[i] * out[i];
    }
    rms = sqrt(rms / (n * 2));
    printf("  demo: 4 bars, peak %d, %.1f dBFS rms -> /tmp/dsfl_m2_demo.wav\n", pk, 20 * log10(rms / 32768));
    CHECK(pk <= 32767 && rms > 1500);
    free(out);
    for (int c = 0; c < 6; c++) free(bufs[c]);
}

static double rms(const int16_t *b, uint32_t from, uint32_t to)
{
    double a = 0;
    for (uint32_t i = from; i < to; i++) a += (double)b[i * 2] * b[i * 2];
    return sqrt(a / (to - from > 0 ? to - from : 1));
}

static void test_instruments(void)
{
    Transport t;
    transport_stop(&t);
    static int16_t buf[RATE * 4 * 2];
    for (int i = 0; i < instr_synth_menu_count(); i++) {
        setup_linear();
        instr_apply_synth(&P.ch[0], instr_synth_at(i));
        mixer_preview(&M, 0, 0);
        mixer_render(&M, &P, &t, buf, RATE);
        double r = rms(buf, 0, RATE / 10);
        printf("  synth %s rms %.0f\n", instr_synth(i)->name, r);
        CHECK(r > 300 && r < 20000);
    }
    setup_linear();
    instr_apply_synth(&P.ch[0], 0);
    P.ch[0].prm[SP_CUT] = 127;
    P.ch[0].prm[SP_ENV] = 127;
    P.ch[0].prm[SP_RES] = 127;
    P.ch[0].prm[SP_REL] = 127;
    for (int k = -24; k <= 24; k += 12) mixer_preview(&M, 0, k);
    mixer_render(&M, &P, &t, buf, RATE);
    CHECK(rms(buf, RATE / 2, RATE) < 25000);
    setup_linear();
    instr_apply_rom(&P.ch[0], 6);
    MixZone z[MIX_ZONES];
    uint32_t bytes;
    int nz = instr_rom_render(6, z, MIX_ZONES, &bytes);
    CHECK(nz >= 3 && z[0].loopEnd > z[0].loopStart);
    mixer_set_zones(&M, 0, z, nz);
    Note n = { 0, 4 * DSFL_TICKS_PER_BAR - 1, 60, 110, 0, 1, 0, { 0, 0, 0 } };
    P.pat[1].lenSteps = 64;
    engine_note_add(&P, &n);
    transport_start(&t);
    mixer_start_transport(&M);
    mixer_render(&M, &P, &t, buf, RATE * 4);
    double r3 = rms(buf, RATE * 3, RATE * 3 + 4000);
    printf("  strings rms @3s %.0f\n", r3);
    CHECK(r3 > 500);
    for (int k = 0; k < nz; k++) free((void *)z[k].data);
    for (int i = 15; i < instr_rom_count(); i++) {
        MixZone gz[MIX_ZONES];
        uint32_t gb;
        int gn = instr_rom_render(i, gz, MIX_ZONES, &gb);
        CHECK(gn >= 2);
        setup_linear();
        instr_apply_rom(&P.ch[0], i);
        mixer_set_zones(&M, 0, gz, gn);
        mixer_preview(&M, 0, 0);
        mixer_render(&M, &P, &t, buf, RATE / 2);
        double gr = rms(buf, 0, RATE / 4);
        printf("  rom %s rms %.0f\n", instr_rom(i)->name, gr);
        CHECK(gr > 300 && gr < 20000);
        for (int k = 0; k < gn; k++) free((void *)gz[k].data);
    }
    {
        setup_linear();
        static int16_t sm[16000];
        for (int i = 0; i < 16000; i++) sm[i] = (int16_t)((i / 4000 + 1) * 5000);
        MixZone sz[4];
        memset(sz, 0, sizeof(sz));
        for (int k = 0; k < 4; k++) {
            sz[k].data = sm + k * 4000;
            sz[k].frames = 4000;
            sz[k].rate = RATE;
            sz[k].root = sz[k].lo = sz[k].hi = (uint8_t)(60 + k);
        }
        P.ch[0].type = CH_SLICER;
        P.ch[0].prm[SP_SUS] = 127;
        P.ch[0].prm[SP_REL] = 8;
        P.ch[0].prm[SP_CUT] = 127;
        mixer_set_zones(&M, 0, sz, 4);
        mixer_preview(&M, 0, 2);
        mixer_render(&M, &P, &t, buf, 6000);
        int lvl = buf[1000 * 2];
        printf("  slice 3 level %d (expect ~15000), after end %d\n", lvl, buf[5000 * 2]);
        CHECK(lvl > 12000 && lvl < 18000);
        CHECK(abs(buf[5000 * 2]) < 200);
    }
    setup_linear();
    P.bpm = 70;
    P.ch[0].srcBpm = 140;
    {
        static int16_t ramp[4000];
        for (int i = 0; i < 4000; i++) ramp[i] = 20000;
        mixer_set_sample(&M, 0, ramp, 4000, RATE);
        transport_stop(&t);
        mixer_preview(&M, 0, 0);
        mixer_render(&M, &P, &t, buf, 9000);
        int last = 0;
        for (int i = 0; i < 9000; i++)
            if (buf[i * 2] > 1000) last = i;
        printf("  tempo sync: 4000-sample loop lasts %d samples at half tempo\n", last + 1);
        CHECK(last > 7900 && last < 8100);
    }
    setup_linear();
    for (int c = 0; c < DSFL_CHANNELS; c++) mixer_set_sample(&M, c, NULL, 0, RATE);
    P.metro = 1;
    {
        transport_start(&t);
        mixer_start_transport(&M);
        uint32_t len = (uint32_t)(SP_STEP * 16);
        mixer_render(&M, &P, &t, buf, len);
        int clicks = 0;
        for (int b = 0; b < 4; b++)
            if (rms(buf, (uint32_t)(b * SP_STEP * 4), (uint32_t)(b * SP_STEP * 4) + 500) > 2000) clicks++;
        printf("  metronome: %d clicks in a bar\n", clicks);
        CHECK(clicks == 4);
        transport_stop(&t);
    }
    setup_linear();
    for (int c = 0; c < DSFL_CHANNELS; c++) mixer_set_sample(&M, c, NULL, 0, RATE);
    instr_apply_synth(&P.ch[0], 12);
    P.ch[0].arpMode = ARP_UP;
    P.ch[0].arpRate = 2;
    P.ch[0].arpOct = 1;
    P.ch[0].arpGate = 50;
    transport_stop(&t);
    mixer_hold(&M, 0, 0, 110, 1);
    mixer_hold(&M, 0, 4, 110, 1);
    mixer_hold(&M, 0, 7, 110, 1);
    {
        int born0 = (int)M.born;
        mixer_render(&M, &P, &t, buf, (uint32_t)(SP_STEP * 6));
        int fired = (int)M.born - born0;
        printf("  arp: %d notes in 6 steps\n", fired);
        CHECK(fired >= 5 && fired <= 7);
        mixer_hold(&M, 0, 0, 0, 0);
        mixer_hold(&M, 0, 4, 0, 0);
        mixer_hold(&M, 0, 7, 0, 0);
        born0 = (int)M.born;
        mixer_render(&M, &P, &t, buf, (uint32_t)(SP_STEP * 4));
        CHECK((int)M.born == born0);
    }
    setup_linear();
    for (int c = 0; c < DSFL_CHANNELS; c++) mixer_set_sample(&M, c, NULL, 0, RATE);
    instr_apply_synth(&P.ch[0], 0);
    transport_stop(&t);
    mixer_hold(&M, 0, 12, 110, 1);
    mixer_render(&M, &P, &t, buf, RATE / 4);
    double open = rms(buf, RATE / 8, RATE / 4);
    M.xyCut = 20;
    M.xyRes = 20;
    M.xyOn = 1;
    mixer_render(&M, &P, &t, buf, RATE / 4);
    double shut = rms(buf, RATE / 8, RATE / 4);
    printf("  xy filter: open %.0f -> closed %.0f\n", open, shut);
    CHECK(shut < open * 0.6);
    M.xyOn = 0;
    setup_linear();
    P.ch[0].mixTrack = 2;
    P.mix[2].rev = 127;
    P.mix[2].eq[0] = 12;
    P.mix[2].eq[1] = 12;
    P.mix[2].eq[2] = 12;
    transport_stop(&t);
    mixer_preview(&M, 0, 0);
    mixer_render(&M, &P, &t, buf, RATE);
    double tail = rms(buf, RATE / 4, RATE / 2);
    printf("  reverb tail rms %.0f\n", tail);
    CHECK(tail > 20);
    transport_stop(&t);
}

static void test_bounce(void)
{
    static int16_t ref[RATE * 8 * 2], got[RATE * 8 * 2];
    setup_linear();
    instr_apply_synth(&P.ch[0], 5);
    P.ch[0].vol = 100;
    P.ch[0].pan = 0;
    P.ch[0].mixTrack = 0;
    P.pat[1].lenSteps = 16;
    int chord[3] = { 0, 4, 7 };
    for (int i = 0; i < 3; i++) {
        Note n = { 0, 300, (uint8_t)(60 + chord[i]), 110, 0, 1, 0, { 0, 0, 0 } };
        engine_note_add(&P, &n);
    }
    Note n2 = { 192, 150, 67, 90, 0, 1, 0, { 0, 0, 0 } };
    engine_note_add(&P, &n2);
    Transport t;
    uint64_t tq = ((uint64_t)RATE * 60u << 16) / ((uint64_t)P.bpm * 96u);
    uint32_t len = (uint32_t)((384 * tq) >> 16);
    transport_start(&t);
    mixer_start_transport(&M);
    mixer_render(&M, &P, &t, ref, len);
    mixer_render(&M, &P, &t, ref, len);
    int pats[1] = { 1 };
    uint32_t seg[1];
    int16_t *b = NULL;
    char err[48];
    uint32_t n = bounce_render(&P, &M, 0, pats, 1, &b, seg, NULL, NULL, err, sizeof(err));
    CHECK(n == len && b != NULL && seg[0] == 0);
    for (int i = P.noteCount - 1; i >= 0; i--)
        if (P.notes[i].ch == 0) engine_note_remove(&P, i);
    P.ch[0].type = CH_SLICER;
    P.ch[0].flags = CH_FLAG_BOUNCE;
    memset(P.ch[0].prm, 0, SP_COUNT);
    P.ch[0].prm[SP_SUS] = 127;
    P.ch[0].prm[SP_REL] = 4;
    P.ch[0].prm[SP_CUT] = 127;
    MixZone z;
    memset(&z, 0, sizeof(z));
    z.data = b;
    z.frames = n;
    z.rate = RATE;
    z.root = z.lo = z.hi = 60;
    mixer_set_zones(&M, 0, &z, 1);
    Note tr = { 0, 384, 60, 127, 0, 1, 0, { 0, 0, 0 } };
    engine_note_add(&P, &tr);
    mixer_stop_all(&M);
    transport_start(&t);
    mixer_start_transport(&M);
    mixer_render(&M, &P, &t, got, len);
    mixer_render(&M, &P, &t, got, len);
    double e = 0, s = 0;
    for (uint32_t i = 64; i < len - 64; i++) {
        double d = got[i * 2 + 1] - ref[i * 2 + 1];
        e += d * d;
        s += (double)ref[i * 2 + 1] * ref[i * 2 + 1];
    }
    double snr = 10 * log10(s / (e + 1));
    printf("  bounce vs live synth: %.1f dB difference-to-signal (%u frames)\n", -snr, n);
    CHECK(snr > 30);
    free(b);
}

static void test_drive_and_duck(void)
{
    static int16_t sine[RATE];
    for (int i = 0; i < RATE; i++) sine[i] = (int16_t)(12000 * sin(2 * M_PI * 110.0 * i / RATE));
    Transport t;
    int16_t *buf = malloc(RATE * 4);
    double base = 0, drv = 0, hfBase = 0, hfDrv = 0;
    for (int pass = 0; pass < 2; pass++) {
        setup_linear();
        mixer_set_sample(&M, 0, sine, RATE, RATE);
        P.ch[0].drive = pass ? 127 : 0;
        P.pat[1].steps[0][0].on = 1;
        transport_start(&t);
        mixer_start_transport(&M);
        mixer_render(&M, &P, &t, buf, RATE / 2);
        double e = 0, h = 0;
        int peak = 0;
        for (int i = 2000; i < 12000; i++) {
            int x = buf[2 * i], d = buf[2 * i] - 2 * buf[2 * i - 2] + buf[2 * i - 4];
            e += (double)x * x;
            h += (double)d * d;
            if (abs(x) > peak) peak = abs(x);
        }
        if (pass) {
            drv = sqrt(e / 10000);
            hfDrv = sqrt(h / 10000);
            CHECK(peak < 32000);
        } else {
            base = sqrt(e / 10000);
            hfBase = sqrt(h / 10000);
        }
    }
    printf("  drive: rms %.0f -> %.0f, harmonics x%.1f\n", base, drv, hfDrv / (hfBase + 1));
    CHECK(drv > base * 0.6 && drv < base * 2.5);
    CHECK(hfDrv > hfBase * 3);
    setup_linear();
    mixer_set_sample(&M, 0, sine, RATE, RATE);
    mixer_set_sample(&M, 1, k_impulse, 4, RATE);
    P.ch[0].mixTrack = 2;
    P.ch[1].mixTrack = 0;
    P.ch[1].vol = 0;
    P.mix[2].vol = 100;
    P.mix[2].duckSrc = 2;
    P.mix[2].duckAmt = 127;
    P.mix[2].duckRel = 70;
    P.pat[1].steps[0][0].on = 1;
    for (int s = 4; s < 16; s += 4) P.pat[1].steps[1][s].on = 1;
    transport_start(&t);
    mixer_start_transport(&M);
    mixer_render(&M, &P, &t, buf, RATE);
    uint32_t beat = (uint32_t)(SP_STEP * 4);
    double before = rms(buf, beat - 1200, beat - 200), dip = rms(buf, beat + 150, beat + 450),
           back = rms(buf, 2 * beat - 1200, 2 * beat - 200);
    printf("  duck: %.0f before the kick, %.0f just after, %.0f a beat later\n", before, dip, back);
    CHECK(dip < before * 0.35);
    CHECK(back > before * 0.8);
    int worst = 0;
    for (uint32_t i = beat - 400; i < beat + 2000; i++) {
        int d = abs(buf[2 * i] - buf[2 * i - 2]);
        if (d > worst) worst = d;
    }
    CHECK(worst < 2000);
    static uint8_t pb[PROJECT_MAX_SIZE];
    static Project q;
    P.ch[3].drive = 77;
    P.ch[4].fine = -23;
    uint32_t n = project_serialize(&P, pb, sizeof(pb));
    CHECK(n && project_deserialize(&q, pb, n) == PRJ_OK);
    CHECK(q.ch[3].drive == 77 && q.mix[2].duckSrc == 2 && q.mix[2].duckAmt == 127 && q.mix[2].duckRel == 70 && q.ch[4].fine == -23);
    free(buf);
}

static void test_cut_audio_clip(void)
{
    Transport t;
    setup_linear();
    for (int i = 0; i < RATE * 2; i++) s_tone[i] = (int16_t)(16000 * sin(2 * M_PI * 220.0 * i / RATE));
    mixer_set_sample(&M, 0, s_tone, RATE * 2, RATE);
    P.ch[0].type = CH_SAMPLER;
    memset(P.clips, 0, sizeof(P.clips));
    int ci = engine_clip_add_audio(&P, 0, 0, 0, 4);
    CHECK(ci >= 0);
    CHECK(engine_clip_split(&P, ci, 1) >= 0);
    engine_clip_remove(&P, engine_clip_at(&P, 0, 1));
    engine_pattern_clear(&P, 5);
    CHECK(engine_clip_add(&P, 1, 3, 5) >= 0);
    P.songMode = 1;
    transport_start(&t);
    mixer_start_transport(&M);
    uint32_t len = (uint32_t)(SP_STEP * 32);
    int16_t *buf = malloc(len * 4);
    mixer_render(&M, &P, &t, buf, len);
    int lastLoud = 0;
    for (uint32_t i = 0; i < len; i++)
        if (abs(buf[i * 2]) > 300) lastLoud = (int)i;
    double endSteps = lastLoud / SP_STEP;
    printf("  audio clip cut to 1 bar (sample is ~1.2 bars) -> sound ends at %.2f steps\n", endSteps);
    CHECK(endSteps > 15.0 && endSteps < 16.15);
    P.songMode = 0;
    memset(P.clips, 0, sizeof(P.clips));
    free(buf);
}

int main(void)
{
    printf("timing\n");
    test_timing();
    printf("notes\n");
    test_notes_and_slides();
    printf("inserts\n");
    test_inserts();
    printf("choke/clip\n");
    test_choke_and_clipper();
    printf("delay/export\n");
    test_delay_and_export();
    printf("instruments\n");
    test_instruments();
    printf("demo\n");
    render_demo();
    printf("bounce\n");
    test_bounce();
    printf("drive/duck\n");
    test_drive_and_duck();
    printf("cut audio clip\n");
    test_cut_audio_clip();
    printf(fails ? "\n%d FAILURES\n" : "\nALL MIXER TESTS PASSED\n", fails);
    return fails != 0;
}
