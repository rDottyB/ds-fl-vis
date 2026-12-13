#include "engine.h"
#include "param_ids.h"
#include "automation.h"
#include "chop.h"
#include "wav.h"
#include "synthkit.h"
#include "project.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c)                                                                                                                           \
    do {                                                                                                                                   \
        if (!(c)) {                                                                                                                        \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);                                                                            \
            fails++;                                                                                                                       \
        }                                                                                                                                  \
    } while (0)

typedef struct {
    int count[DSFL_CHANNELS];
    int log[4096][3];
    int n;
    int tick;
    int notes, slides;
} Rec;
static void r_hit(void *u, int ch, int vel, int semis)
{
    Rec *r = u;
    (void)vel;
    (void)semis;
    r->count[ch]++;
    if (r->n < 4096) {
        r->log[r->n][0] = ch;
        r->log[r->n][1] = r->tick;
        r->log[r->n][2] = 0;
        r->n++;
    }
}
static void r_note(void *u, int ch, int vel, int semis, uint32_t off)
{
    Rec *r = u;
    (void)vel;
    (void)off;
    r->notes++;
    if (r->n < 4096) {
        r->log[r->n][0] = ch;
        r->log[r->n][1] = r->tick;
        r->log[r->n][2] = semis;
        r->n++;
    }
}
static void r_slide(void *u, int ch, int semis, uint32_t ticks, uint32_t off)
{
    Rec *r = u;
    (void)ch;
    (void)semis;
    (void)ticks;
    (void)off;
    r->slides++;
}

static Project P;

static void run_ticks(Transport *t, Rec *r, int n)
{
    SeqOut o = { r_hit, r_note, r_slide, r };
    for (int i = 0; i < n; i++) {
        r->tick = i;
        transport_tick(t, &P, &o);
    }
}

static void test_sequencer(void)
{
    Transport t;
    static Rec r;
    engine_default_project(&P);
    CHECK(P.noteCount == 0 && P.numChannels == 5 && P.ch[0].kit == KIT_KICK);
    CHECK(engine_song_bars(&P) == 8);

    P.curPat = 1;
    Pattern *pt = &P.pat[1];
    pt->steps[0][0].on = 1;
    pt->steps[3][1].on = 2;
    pt->steps[3][2].on = 3;
    pt->steps[3][3].on = 4;
    memset(&r, 0, sizeof(r));
    transport_start(&t);
    run_ticks(&t, &r, 16 * DSFL_TICKS_PER_STEP);
    CHECK(r.count[0] == 1);
    CHECK(r.count[3] == 2 + 3 + 4);
    CHECK(t.tick == 0);
    int prev = -1, ok = 1;
    for (int i = 0; i < r.n; i++)
        if (r.log[i][0] == 3 && r.log[i][1] >= 48 && r.log[i][1] < 72) {
            if (prev >= 0 && r.log[i][1] - prev != 8) ok = 0;
            prev = r.log[i][1];
        }
    CHECK(ok);

    memset(&r, 0, sizeof(r));
    P.ch[0].mute = 1;
    transport_start(&t);
    run_ticks(&t, &r, 384);
    CHECK(r.count[0] == 0 && r.count[3] == 9);
    P.ch[0].mute = 0;
    P.ch[0].solo = 1;
    memset(&r, 0, sizeof(r));
    transport_start(&t);
    run_ticks(&t, &r, 384);
    CHECK(r.count[0] == 1 && r.count[3] == 0);
    P.ch[0].solo = 0;

    Note n = { 96, 48, 64, 100, 0, 1, 0, { 0, 0, 0 } };
    CHECK(engine_note_add(&P, &n) >= 0);
    Note sl = { 120, 24, 67, 100, 0, 1, NOTE_SLIDE, { 0, 0, 0 } };
    engine_note_add(&P, &sl);
    memset(&r, 0, sizeof(r));
    transport_start(&t);
    run_ticks(&t, &r, 384);
    CHECK(r.count[0] == 0 && r.notes == 1 && r.slides == 1);
    int found = 0;
    for (int i = 0; i < r.n; i++)
        if (r.log[i][1] == 96 && r.log[i][2] == 4) found = 1;
    CHECK(found);
    CHECK(engine_note_at(&P, 1, 0, 100, 64) >= 0 && engine_note_at(&P, 1, 0, 150, 64) < 0);
    engine_clear_channel(&P, 1, 0);
    CHECK(P.notesIn[1][0] == 0);

    memset(&r, 0, sizeof(r));
    transport_stop(&t);
    run_ticks(&t, &r, 100);
    CHECK(r.n == 0 && r.notes == 0);

    engine_default_project(&P);
    memset(P.clips, 0, sizeof(P.clips));
    P.pat[2].steps[1][0].on = 1;
    CHECK(engine_clip_add(&P, 1, 2, 2) >= 0);
    CHECK(engine_clip_add(&P, 1, 2, 2) < 0);
    CHECK(engine_clip_at(&P, 1, 2) >= 0 && engine_clip_at(&P, 1, 3) < 0);
    P.songMode = 1;
    memset(&r, 0, sizeof(r));
    transport_start(&t);
    run_ticks(&t, &r, 3 * 384);
    CHECK(r.count[1] == 1 && r.log[0][1] == 2 * 384);
    CHECK(engine_song_bars(&P) == 3);

    engine_default_project(&P);
    Note cn = { 0, 24, 62, 100, 0, 1, 0, { 0, 0, 0 } };
    engine_note_add(&P, &cn);
    P.pat[1].steps[0][0].on = 1;
    CHECK(!engine_pattern_empty(&P, 1));
    engine_pattern_clear(&P, 1);
    CHECK(engine_pattern_empty(&P, 1) && !engine_pattern_empty(&P, 0));
}

typedef struct {
    const Transport *t;
    uint32_t hash, n;
} Fired;
static void fired(Fired *f, int kind, int ch, int a, int b, uint32_t c)
{
    uint32_t v[6] = { (uint32_t)kind, f->t->abs, (uint32_t)ch, (uint32_t)a, (uint32_t)b, c };
    for (int i = 0; i < 6; i++) f->hash = (f->hash ^ v[i]) * 16777619u;
    f->n++;
}
static void f_hit(void *u, int ch, int vel, int semis) { fired(u, 1, ch, vel, semis, 0); }
static void f_note(void *u, int ch, int vel, int semis, uint32_t off) { fired(u, 2, ch, vel, semis, off); }
static void f_slide(void *u, int ch, int semis, uint32_t ticks, uint32_t off) { fired(u, 3, ch, semis, (int)ticks, off); }

static Fired run_dense(int song, int ticks)
{
    Transport t;
    Fired f = { &t, 2166136261u, 0 };
    SeqOut o = { f_hit, f_note, f_slide, &f, NULL, NULL };
    P.songMode = (uint8_t)song;
    memset(&t, 0, sizeof(t));
    transport_start(&t);
    for (int i = 0; i < ticks; i++) transport_tick(&t, &P, &o);
    return f;
}

static void test_dense(void)
{
    engine_default_project(&P);
    P.noteCount = 0;
    memset(P.clips, 0, sizeof(P.clips));
    P.numChannels = DSFL_CHANNELS;
    P.swing = 30;
    for (int c = 0; c < DSFL_CHANNELS; c++) engine_init_channel(&P.ch[c], c);
    for (int pt = 0; pt < 8; pt++) {
        engine_init_pattern(&P.pat[pt], pt);
        P.pat[pt].lenSteps = 64;
        for (int c = 12; c < DSFL_CHANNELS; c++)
            for (int st = 0; st < 64; st++)
                P.pat[pt].steps[c][st] = (Step){ (uint8_t)((st + c + pt) % 5), (uint8_t)(70 + st), (int8_t)(st % 3) };
        for (int k = 0; k < 4; k++)
            for (int i = 0; i < 64; i++) {
                int step = k * 16 + (pt < 2 ? 0 : pt < 5 ? 8 : pt < 7 ? 12 : 14);
                Note n = { (uint16_t)(step * DSFL_TICKS_PER_STEP + i % 3 * 8), (uint16_t)(12 + i), (uint8_t)(48 + i % 4 * 4 + pt),
                    (uint8_t)(60 + i), (uint8_t)(i / 4 % 12), (uint8_t)pt, (uint8_t)(i % 7 ? 0 : NOTE_SLIDE), { 0, 0, 0 } };
                CHECK(engine_note_add(&P, &n) >= 0);
            }
    }
    for (int tr = 0; tr < 8; tr++)
        for (int b = 0; b < 12; b += 4) engine_clip_add(&P, tr, b, tr);
    P.curPat = 2;
    Fired pat = run_dense(0, 64 * DSFL_TICKS_PER_STEP), song = run_dense(1, 12 * DSFL_TICKS_PER_BAR);
    printf("  dense: pattern %u fired (%08x), song %u fired (%08x)\n", pat.n, pat.hash, song.n, song.hash);
    CHECK(pat.n == 768 && pat.hash == 0xef2cbd76);
    CHECK(song.n == 18423 && song.hash == 0x6e88d34e);
}

static void test_timing(void)
{
    CHECK(engine_pitch_ratio_q16(0) == 65536);
    CHECK(engine_pitch_ratio_q16(-12) == 32768);
    CHECK(engine_pitch_ratio_q16(-24) == 16384);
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

static void write_wav(const char *path, int fmt, int ch, int rate, int bits, int frames, int extensible, int junkChunk)
{
    FILE *f = fopen(path, "wb");
    int ba = ch * bits / 8, data = frames * ba;
    int fmtSize = extensible ? 40 : 16;
    fwrite("RIFF", 1, 4, f);
    put32(f, 4 + 8 + fmtSize + (junkChunk ? 8 + 5 + 1 : 0) + 8 + data);
    fwrite("WAVE", 1, 4, f);
    if (junkChunk) {
        fwrite("LIST", 1, 4, f);
        put32(f, 5);
        fwrite("abcde", 1, 5, f);
        fputc(0, f);
    }
    fwrite("fmt ", 1, 4, f);
    put32(f, fmtSize);
    put16(f, extensible ? 0xFFFE : fmt);
    put16(f, ch);
    put32(f, rate);
    put32(f, rate * ba);
    put16(f, ba);
    put16(f, bits);
    if (extensible) {
        put16(f, 22);
        put16(f, bits);
        put32(f, 0);
        put16(f, fmt);
        for (int i = 0; i < 14; i++) fputc(0, f);
    }
    fwrite("data", 1, 4, f);
    put32(f, data);
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < ch; c++) {
            double v = (c == 0 ? 0.5 : -0.5) * ((i / 50) % 2 ? 1 : -1) * (c == 0 ? 1 : 0.0) + (c == 1 ? 0.25 : 0);
            if (fmt == 3) {
                float fv = (float)v;
                fwrite(&fv, 4, 1, f);
            } else if (bits == 8) fputc((int)(v * 127) + 128, f);
            else if (bits == 16) put16(f, (int)(v * 32767));
            else if (bits == 24) {
                int x = (int)(v * 8388607);
                fputc(x & 255, f);
                fputc((x >> 8) & 255, f);
                fputc((x >> 16) & 255, f);
            } else put32(f, (unsigned)(int)(v * 2147483647.0));
        }
    fclose(f);
}

static void test_wav(void)
{
    WavSample s;
    WavResult r;
    struct {
        int fmt, ch, rate, bits, ext, junk;
    } cases[] = {
        { 1, 1, 32000, 16, 0, 0 },
        { 1, 2, 44100, 16, 0, 1 },
        { 1, 2, 44100, 24, 1, 0 },
        { 3, 2, 48000, 32, 0, 0 },
        { 1, 1, 22050, 8, 0, 0 },
        { 1, 2, 96000, 24, 0, 0 },
        { 1, 1, 44100, 32, 0, 0 },
        { 3, 1, 192000, 32, 1, 1 },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        write_wav("/tmp/t.wav", cases[i].fmt, cases[i].ch, cases[i].rate, cases[i].bits, 1000, cases[i].ext, cases[i].junk);
        r = wav_load("/tmp/t.wav", 1 << 20, &s);
        CHECK(r == WAV_OK);
        if (r == WAV_OK) {
            int dec = 1;
            while (cases[i].rate / dec > 48000) dec *= 2;
            CHECK(s.rate == (uint32_t)(cases[i].rate / dec));
            CHECK(s.frames == (uint32_t)(1000 / dec));
            CHECK((s.bytes & 3) == 0);
            int16_t v = s.data[0];
            CHECK(v != 0);
            free(s.data);
        } else printf("   case %u -> %s\n", i, wav_error_str(r));
    }
    write_wav("/tmp/t.wav", 1, 1, 32000, 16, 100000, 0, 0);
    uint32_t pb = 0;
    CHECK(wav_probe("/tmp/t.wav", &pb, NULL) == WAV_OK && pb == 200000);
    CHECK(wav_load("/tmp/t.wav", 100000, &s) == WAV_ERR_TOO_BIG);
    write_wav("/tmp/t.wav", 2, 1, 32000, 16, 100, 0, 0);
    CHECK(wav_load("/tmp/t.wav", 1 << 20, &s) == WAV_ERR_FORMAT);
    FILE *f = fopen("/tmp/t.wav", "wb");
    for (int i = 0; i < 500; i++) fputc(rand() & 255, f);
    fclose(f);
    CHECK(wav_load("/tmp/t.wav", 1 << 20, &s) == WAV_ERR_NOT_WAV);
    write_wav("/tmp/t.wav", 1, 1, 32000, 16, 1000, 0, 0);
    f = fopen("/tmp/t.wav", "r+b");
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);
    if (truncate("/tmp/t.wav", sz - 1000) == 0) {
        CHECK(wav_load("/tmp/t.wav", 1 << 20, &s) == WAV_OK && s.frames == 500);
        free(s.data);
    }
    CHECK(wav_load("/tmp/does_not_exist.wav", 1 << 20, &s) == WAV_ERR_OPEN);
    for (int it = 0; it < 3000; it++) {
        write_wav("/tmp/t.wav", 1, 2, 44100, 16, 200, it & 1, it & 2);
        f = fopen("/tmp/t.wav", "r+b");
        for (int k = 0; k < 4; k++) {
            fseek(f, rand() % 80, SEEK_SET);
            fputc(rand() & 255, f);
        }
        fclose(f);
        if (wav_load("/tmp/t.wav", 1 << 20, &s) == WAV_OK) free(s.data);
    }
}

static void write_out(const char *path, int16_t *d, uint32_t n)
{
    FILE *f = fopen(path, "wb");
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + n * 2);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);
    put16(f, 1);
    put32(f, SYNTH_RATE);
    put32(f, SYNTH_RATE * 2);
    put16(f, 2);
    put16(f, 16);
    fwrite("data", 1, 4, f);
    put32(f, n * 2);
    fwrite(d, 2, n, f);
    fclose(f);
}

static void test_synth(void)
{
    const char *names[KIT_COUNT] = { "808", "kick", "clap", "hihat", "snare", "perc" };
    for (int k = 0; k < KIT_COUNT; k++) {
        int16_t *d = NULL;
        uint32_t bytes = 0;
        uint32_t n = synth_make(k, &d, &bytes);
        CHECK(n > 0 && d && (bytes & 3) == 0);
        int peak = 0;
        double rms = 0;
        for (uint32_t i = 0; i < n; i++) {
            int a = abs(d[i]);
            if (a > peak) peak = a;
            rms += (double)d[i] * d[i];
        }
        rms = rms / n;
        int tail = 0;
        for (uint32_t i = n - n / 20; i < n; i++)
            if (abs(d[i]) > tail) tail = abs(d[i]);
        printf("  %-6s %5u frames  peak %5d  tail %5d\n", names[k], n, peak, tail);
        CHECK(peak > 8000);
        CHECK(tail < peak / 4);
        char path[64];
        snprintf(path, sizeof(path), "/tmp/kit_%s.wav", names[k]);
        write_out(path, d, n);
        free(d);
    }
}

static Project A, B;
static void test_project(void)
{
    engine_default_project(&A);
    A.bpm = 152;
    A.ch[2].pitch = -5;
    A.ch[4].solo = 1;
    A.ch[1].mute = 1;
    A.ch[6].pan = -40;
    A.swing = 30;
    A.songMode = 1;
    A.curPat = 3;
    A.numChannels = 11;
    A.pat[5].lenSteps = 48;
    memset(A.pat[5].name, 0, 12);
    snprintf(A.pat[5].name, 12, "Hook");
    A.pat[5].steps[9][40].on = 3;
    A.pat[5].steps[9][40].vel = 77;
    A.pat[5].steps[9][40].pitch = -7;
    A.mix[3].vol = 55;
    A.mix[3].mute = 1;
    engine_clip_add(&A, 6, 30, 5);
    strcpy(A.ch[6].samplePath, "sd:/dsfl/samples/loops/dark bells 140.wav");
    Note nn = { 0, 48, 60, 100, 0, 0, 0, { 0, 0, 0 } };
    engine_note_add(&A, &nn);
    A.ch[7].type = CH_SYNTH;
    A.ch[7].preset = 4;
    A.ch[7].prm[SP_CUT] = 33;
    A.ch[7].prm[SP_REL] = 99;
    A.ch[8].type = CH_ROMPLER;
    A.ch[8].preset = 6;
    A.ch[6].srcBpm = 93;
    A.mix[2].eq[0] = -7;
    A.mix[2].eq[2] = 5;
    A.mix[2].rev = 44;
    A.revSize = 81;
    A.revDamp = 12;
    A.plMute = 0x22;
    snprintf(A.name, sizeof(A.name), "Night Drive");
    A.loopStart = 2;
    A.loopEnd = 6;
    A.playFrom = 3;
    A.ch[9].type = CH_SLICER;
    A.ch[9].nSlices = 3;
    A.ch[9].slice[1] = 1234;
    A.ch[9].slice[2] = 99999;
    A.ch[10].type = CH_DRAW;
    A.ch[10].preset = 5;
    {
        int ci = engine_clip_add(&A, 7, 40, 5);
        CHECK(ci >= 0 && engine_clip_resize(&A, ci, 7));
        int k = engine_clip_split(&A, ci, 43);
        CHECK(k >= 0 && A.clips[k].off == 3 && A.clips[k].len == 4);
    }
    CHECK(engine_clip_add_audio(&A, 3, 4, 6, 3) >= 0 && engine_clip_at(&A, 3, 6) >= 0 && engine_clip_at(&A, 3, 7) < 0);
    static uint8_t buf[PROJECT_MAX_SIZE];
    uint32_t n = project_serialize(&A, buf, sizeof(buf));
    printf("  v3 project file: %u bytes\n", n);
    CHECK(n > 1000);
    CHECK(project_deserialize(&B, buf, n) == PRJ_OK);
    CHECK(B.bpm == 152 && B.swing == 30 && B.songMode == 1 && B.curPat == 3 && B.numChannels == 11);
    CHECK(memcmp(B.ch, A.ch, sizeof(A.ch)) == 0);
    CHECK(memcmp(B.pat, A.pat, sizeof(A.pat)) == 0);
    CHECK(B.noteCount == A.noteCount && memcmp(B.notes, A.notes, sizeof(Note) * A.noteCount) == 0);
    CHECK(engine_clip_at(&B, 6, 31) >= 0 && engine_song_bars(&B) == engine_song_bars(&A));
    CHECK(B.mix[3].vol == 55 && B.mix[3].mute == 1);
    CHECK(B.notesIn[0][0] == 1);
    CHECK(B.ch[6].srcBpm == 93);
    CHECK(engine_guess_bpm("dark keys 140.wav", 6857, 120) == 140 && engine_guess_bpm("pad_44k.wav", 6857, 140) == 140);
    CHECK(B.ch[7].type == CH_SYNTH && B.ch[7].prm[SP_CUT] == 33 && B.ch[8].type == CH_ROMPLER && B.ch[8].preset == 6);
    CHECK(!strcmp(B.name, "Night Drive") && B.loopStart == 2 && B.loopEnd == 6 && B.playFrom == 3);
    CHECK(B.ch[9].type == CH_SLICER && B.ch[9].nSlices == 3 && B.ch[9].slice[2] == 99999 && B.ch[10].type == CH_DRAW);
    {
        int k = engine_clip_at(&B, 7, 45);
        CHECK(k >= 0 && B.clips[k].off == 3 && B.clips[k].len == 4 && B.clips[k].bar == 43);
    }
    CHECK(memcmp(B.clips, A.clips, sizeof(A.clips)) == 0);
    CHECK(B.mix[2].eq[0] == -7 && B.mix[2].eq[2] == 5 && B.mix[2].rev == 44 && B.revSize == 81 && B.revDamp == 12 && B.plMute == 0x22);
    {
        int ci = engine_clip_at(&B, 3, 5);
        CHECK(ci >= 0 && (B.clips[ci].flags & CLIP_AUDIO) && B.clips[ci].len == 3 && B.clips[ci].pat == 6);
    }

    remove("/tmp/beat.dsfl");
    remove("/tmp/beat.dsfl.bak");
    CHECK(project_save(&A, "/tmp/beat.dsfl") == PRJ_OK);
    CHECK(project_load(&B, "/tmp/beat.dsfl") == PRJ_OK && B.bpm == 152);
    A.bpm = 99;
    CHECK(project_save(&A, "/tmp/beat.dsfl") == PRJ_OK);
    FILE *f = fopen("/tmp/beat.dsfl", "r+b");
    fseek(f, 300, SEEK_SET);
    fputc(0x55, f);
    fclose(f);
    CHECK(project_load(&B, "/tmp/beat.dsfl") == PRJ_LOADED_BACKUP && B.bpm == 152);
    f = fopen("/tmp/beat.dsfl.tmp", "wb");
    fwrite("DSFL", 1, 4, f);
    fclose(f);
    CHECK(project_load(&B, "/tmp/beat.dsfl") == PRJ_LOADED_BACKUP);
    engine_default_project(&A);
    B = A;
    remove("/tmp/beat.dsfl");
    remove("/tmp/beat.dsfl.bak");
    CHECK(project_load(&A, "/tmp/beat.dsfl") == PRJ_ERR_OPEN);
    CHECK(memcmp(&A, &B, sizeof(A)) == 0);

    uint8_t v2[64];
    memset(v2, 0, sizeof(v2));
    memcpy(v2, "DSFL", 4);
    v2[4] = 2;
    uint32_t crc = project_crc32(v2, 60);
    for (int i = 0; i < 4; i++) v2[60 + i] = (uint8_t)(crc >> (8 * i));
    CHECK(project_deserialize(&B, v2, sizeof(v2)) == PRJ_ERR_CORRUPT);

    for (int it = 0; it < 400; it++) {
        engine_default_project(&A);
        uint32_t m = project_serialize(&A, buf, sizeof(buf));
        for (int k = 0; k < 6; k++) buf[rand() % m] = (uint8_t)rand();
        uint32_t crc2 = project_crc32(buf, m - 4);
        for (int i = 0; i < 4; i++) buf[m - 4 + i] = (uint8_t)(crc2 >> (8 * i));
        project_deserialize(&B, buf, m);
    }
}

static void test_arrange(void)
{
    engine_default_project(&P);
    memset(P.clips, 0, sizeof(P.clips));
    for (int pt = 0; pt < DSFL_PATTERNS; pt++)
        for (int c = 0; c < DSFL_CHANNELS; c++) engine_clear_channel(&P, pt, c);
    P.songMode = 1;
    P.pat[2].lenSteps = 16;
    P.pat[2].steps[0][0].on = 1;
    P.pat[3].lenSteps = 32;
    P.pat[3].steps[1][16].on = 1;
    int a = engine_clip_add(&P, 0, 0, 2);
    CHECK(a >= 0 && engine_clip_bars(&P, &P.clips[a]) == 1 && engine_clip_resize(&P, a, 3));
    CHECK(engine_clip_bars(&P, &P.clips[a]) == 3 && engine_song_bars(&P) == 3);
    int b = engine_clip_add(&P, 1, 0, 3);
    CHECK(engine_clip_split(&P, b, 1) >= 0);
    CHECK(engine_clip_resize(&P, b, 2) == 0);
    Transport t;
    memset(&t, 0, sizeof(t));
    transport_start(&t);
    static Rec r;
    memset(&r, 0, sizeof(r));
    run_ticks(&t, &r, 3 * 384);
    CHECK(r.count[0] == 3);
    CHECK(r.count[1] == 1);
    for (int i = 0; i < r.n; i++)
        if (r.log[i][0] == 1) CHECK(r.log[i][1] == 384);

    Clip proto = P.clips[a];
    int m = engine_clip_place(&P, &proto, 3, 10, a);
    CHECK(m >= 0 && P.clips[m].len == 3 && engine_clip_at(&P, 3, 12) == m && engine_clip_at(&P, 0, 0) < 0);

    engine_default_project(&P);
    memset(P.clips, 0, sizeof(P.clips));
    P.songMode = 1;
    for (int i = 0; i < 8; i++) engine_clip_add(&P, 0, i, 0);
    P.loopStart = 2;
    P.loopEnd = 4;
    memset(&t, 0, sizeof(t));
    transport_start(&t);
    memset(&r, 0, sizeof(r));
    run_ticks(&t, &r, 4 * 384);
    {
        int kb = 0;
        for (int s = 0; s < P.pat[0].lenSteps; s++) kb += P.pat[0].steps[0][s].on != 0;
        int pb = P.pat[0].lenSteps / 16;
        printf("  loop: bar %d, kicks %d (per pattern %d, %d bars)\n", t.bar, r.count[0], kb, pb);
        CHECK(t.bar >= 2 && t.bar < 4 && pb == 2 && r.count[0] == 2 * kb);
    }
    memset(&t, 0, sizeof(t));
    transport_start(&t);
    t.countIn = DSFL_TICKS_PER_BAR;
    memset(&r, 0, sizeof(r));
    run_ticks(&t, &r, 384);
    CHECK(r.n == 0 && t.countIn == 0);
    run_ticks(&t, &r, 1);
    CHECK(r.count[0] == 1);

    engine_default_project(&P);
    memset(P.clips, 0, sizeof(P.clips));
    Note n = { 0, 48, 64, 100, 3, 0, 0, { 0, 0, 0 } };
    engine_note_add(&P, &n);
    engine_clip_add_audio(&P, 2, 0, 4, 1);
    P.pat[0].steps[4][5].on = 1;
    int nc = P.numChannels;
    CHECK(engine_channel_delete(&P, 1));
    CHECK(P.numChannels == nc - 1 && P.notes[0].ch == 2 && P.pat[0].steps[3][5].on == 1 && !strcmp(P.ch[2].name, "Snare"));
    CHECK(P.clips[engine_clip_at(&P, 2, 0)].pat == 3);
    int d = engine_channel_dup(&P, 2);
    CHECK(d == 3 && P.numChannels == nc && P.noteCount == 2 && P.pat[0].steps[4][5].on == 1 && P.notesIn[0][3] == 1);
    CHECK(P.clips[engine_clip_at(&P, 2, 0)].pat == 4);
}

static void test_chop(void)
{
    enum { N = 32000 };
    static int16_t d[N];
    memset(d, 0, sizeof(d));
    const int hits[4] = { 0, 8000, 15000, 24000 };
    for (int h = 0; h < 4; h++)
        for (int i = 0; i < 2500; i++) d[hits[h] + i] = (int16_t)((i & 8 ? 20000 : -20000) * (2500 - i) / 2500);
    uint32_t out[16];
    int n = chop_detect(d, N, 32000, 16, out);
    CHECK(n == 4);
    for (int h = 1; h < 4 && h < n; h++) CHECK((int)out[h] > hits[h] - 300 && (int)out[h] <= hits[h] + 10);
    CHECK(chop_even(N, 8, out) == 8 && out[1] == 4000 && out[7] == 28000);

    static int16_t w[1000];
    for (int i = 0; i < 1000; i++) w[i] = (int16_t)(10000 * sin(i * 2 * 3.14159265 / 100.0 + 0.3));
    uint32_t z = chop_zero(w, 1000, 520, 100);
    CHECK(z > 0 && z < 1000 && ((w[z - 1] < 0) != (w[z] < 0) || w[z] == 0) && z >= 470 && z <= 570);
    CHECK(chop_zero(w, 1000, 0, 100) == 0);
    for (int i = 0; i < 1000; i++) w[i] = 12000;
    chop_fade(w, 1000, 64, 128);
    CHECK(w[0] == 0 && w[999] == 0 && w[32] < 12000 && w[500] == 12000 && w[64] == 12000);
    uint32_t m[16] = { 0, 100, 300 };
    int n2 = 3;
    CHECK(chop_add(m, n2, 16, 200) == 2);
    n2++;
    CHECK(m[0] == 0 && m[1] == 100 && m[2] == 200 && m[3] == 300);
    CHECK(chop_add(m, n2, 16, 200) == -1);
    CHECK(chop_add(m, 16, 16, 900) == -1);
}

#include "../tools/sounds/libout.h"
static void test_adpcm(void)
{
    enum { N = 20000 };
    static int16_t src[N];
    for (int i = 0; i < N; i++) src[i] = (int16_t)(12000 * sin(i * 0.031) + 6000 * sin(i * 0.37) * exp(-i / 9000.0));
    lib_write_adpcm("/tmp/adpcm.wav", src, N, 32768);
    WavSample w;
    CHECK(wav_load("/tmp/adpcm.wav", 1 << 20, &w) == WAV_OK);
    CHECK(w.frames == N && w.rate == 32768);
    double e = 0, s = 0;
    for (int i = 0; i < N && i < (int)w.frames; i++) {
        double d = w.data[i] - src[i];
        e += d * d;
        s += (double)src[i] * src[i];
    }
    double snr = 10 * log10(s / (e + 1));
    printf("  ADPCM round trip: %.1f dB SNR\n", snr);
    CHECK(snr > 30);
    free(w.data);
    uint32_t pb = 0, pr = 0;
    CHECK(wav_probe("/tmp/adpcm.wav", &pb, &pr) == WAV_OK && pr == 32768 && pb >= N * 2);
}

static void test_old_songs(void)
{
    static const char *files[2] = { "fixtures/main_before_audit.dsfl", "fixtures/before_drive_sidechain.dsfl" };
    for (int f = 0; f < 2; f++) {
        static Project p;
        ProjectResult r = project_load(&p, files[f]);
        printf("old song %s: %s\n", files[f], r == PRJ_OK ? "opens" : project_error_str(r));
        CHECK(r == PRJ_OK);
        if (r != PRJ_OK) continue;
        CHECK(!strcmp(p.name, "Fixture") && p.bpm == 143 && p.swing == 11 && p.numChannels == 4);
        CHECK(!strcmp(p.ch[0].name, "Kick") && !strcmp(p.ch[0].samplePath, "kits/03 Trap/01 Kick - Phantom Truck Kick.wav"));
        CHECK(!strcmp(p.ch[1].name, "808") && p.ch[1].pitch == -5 && p.ch[1].vol == 111 && p.ch[1].pan == -20);
        CHECK(p.ch[2].type == CH_ROMPLER && !strcmp(p.ch[2].samplePath, "General MIDI/005 Electric Piano 1"));
        CHECK(p.ch[3].type == CH_SYNTH && p.ch[3].preset == 3);
        CHECK(p.pat[0].steps[0][0].on == 1 && p.pat[0].steps[0][12].on == 1 && p.pat[0].steps[0][14].on == 3 && !p.pat[0].steps[0][1].on);
        CHECK(p.noteCount == 6 && p.notes[5].key == 65 && p.notes[5].start == 240 && p.notes[5].ch == 2);
        CHECK(p.pat[1].lenSteps == 32);
        int clips = 0;
        for (int i = 0; i < DSFL_MAX_CLIPS; i++) clips += p.clips[i].used;
        CHECK(clips == 5);
        CHECK(p.mix[1].vol == 90 && p.mix[1].rev == 33);
        for (int c = 0; c < 4; c++) CHECK(p.ch[c].drive == 0 && p.ch[c].fine == 0);
        CHECK(p.mix[1].duckSrc == 0);
    }
}

static void test_duplicate(void)
{
    static Project p;
    engine_default_project(&p);
    p.pat[0].steps[1][3].on = 1;
    Note n = { .start = 0, .len = 24, .key = 60, .vel = 100, .ch = 1, .pat = 0 };
    engine_note_add(&p, &n);
    int before = p.noteCount;
    int d = engine_pattern_duplicate(&p, 0);
    CHECK(d > 0);
    CHECK(p.pat[d].steps[1][3].on == p.pat[0].steps[1][3].on);
    CHECK(p.noteCount == before * 2);
    CHECK(p.notesIn[d][1] == p.notesIn[0][1]);
    CHECK(strcmp(p.pat[d].name, p.pat[0].name) != 0);
    printf("  duplicated pattern %d into %d with %d notes\n", 0, d, p.notesIn[d][1]);
}

static void test_syrum_lanes(void)
{
    static Project p;
    engine_default_project(&p);
    int sy = p.numChannels++;
    p.ch[sy].type = CH_SYRUM;
    int a = auto_add(&p, P_SYR_CUT, 0), b = auto_add(&p, P_CH_VOL, 0);
    CHECK(a >= 0 && b >= 0 && p.ch[sy].type == CH_SYRUM);
    engine_channel_delete(&p, sy);
    CHECK(auto_find(&p, P_SYR_CUT, 0) < 0);
    CHECK(auto_find(&p, P_CH_VOL, 0) >= 0);
    printf("  deleting the Syrum channel removes its lanes, keeps the others\n");
}

int main(void)
{
    test_syrum_lanes();
    printf("duplicate pattern\n");
    test_duplicate();
    printf("sequencer\n");
    test_sequencer();
    printf("dense\n");
    test_dense();
    printf("timing\n");
    test_timing();
    printf("wav\n");
    test_wav();
    printf("synth\n");
    test_synth();
    printf("project\n");
    test_project();
    printf("arrange\n");
    test_arrange();
    printf("chop\n");
    test_chop();
    printf("adpcm\n");
    test_adpcm();
    test_old_songs();
    printf(fails ? "\n%d FAILURES\n" : "\nALL TESTS PASSED\n", fails);
    return fails != 0;
}
