#include "midi_import.h"
#include "project.h"
#include "storage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <limits.h>

static const char *s_root;
const char *storage_root(void) { return s_root; }
int storage_ok(void) { return 1; }
void storage_path(char *out, int len, const char *sub) { snprintf(out, len, "%s/%s", s_root, sub); }

static int fails;
#define CHECK(c, ...)                                                                                                                      \
    do {                                                                                                                                   \
        if (!(c)) {                                                                                                                        \
            fails++;                                                                                                                       \
            printf("  FAIL: ");                                                                                                            \
            printf(__VA_ARGS__);                                                                                                           \
            printf("\n");                                                                                                                  \
        }                                                                                                                                  \
    } while (0)

static void put32(FILE *f, uint32_t v)
{
    fputc(v >> 24, f);
    fputc(v >> 16 & 255, f);
    fputc(v >> 8 & 255, f);
    fputc(v & 255, f);
}

static void make_type0(const char *path)
{
    static uint8_t ev[65536];
    int n = 0;
    uint32_t last = 0;
    typedef struct {
        uint32_t t;
        uint8_t a, b, c;
    } E;
    static E e[8192];
    int ne = 0;
    e[ne++] = (E){ 0, 0xC0, 0, 0 };
    e[ne++] = (E){ 0, 0xC1, 48, 0 };
    for (int bar = 0; bar < 8; bar++) {
        uint32_t b0 = (uint32_t)bar * 384;
        static const int ch[3] = { 60, 64, 67 };
        for (int k = 0; k < 3; k++) {
            e[ne++] = (E){ b0, 0x90, (uint8_t)(ch[k] + (bar & 1) * 2), 90 };
            e[ne++] = (E){ b0 + 380, 0x80, (uint8_t)(ch[k] + (bar & 1) * 2), 0 };
        }
        e[ne++] = (E){ b0, 0x91, 48, 70 };
        e[ne++] = (E){ b0 + 380, 0x81, 48, 0 };
        for (int q = 0; q < 4; q++) {
            uint32_t t = b0 + (uint32_t)q * 96;
            e[ne++] = (E){ t, 0x99, (uint8_t)(q & 1 ? 38 : 36), 110 };
            e[ne++] = (E){ t + 20, 0x89, (uint8_t)(q & 1 ? 38 : 36), 0 };
            for (int h = 0; h < 2; h++) {
                e[ne++] = (E){ t + (uint32_t)h * 48, 0x99, 42, 80 };
                e[ne++] = (E){ t + (uint32_t)h * 48 + 10, 0x89, 42, 0 };
            }
        }
    }
    for (int i = 1; i < ne; i++)
        for (int j = i; j > 0 && e[j].t < e[j - 1].t; j--) {
            E t = e[j];
            e[j] = e[j - 1];
            e[j - 1] = t;
        }
    ev[n++] = 0;
    ev[n++] = 0xFF;
    ev[n++] = 0x51;
    ev[n++] = 3;
    uint32_t us = 60000000 / 140;
    ev[n++] = us >> 16;
    ev[n++] = us >> 8 & 255;
    ev[n++] = us & 255;
    for (int i = 0; i < ne; i++) {
        uint32_t dt = e[i].t - last;
        last = e[i].t;
        uint8_t v[4];
        int k = 0;
        do {
            v[k++] = dt & 127;
            dt >>= 7;
        } while (dt);
        while (k--) ev[n++] = (uint8_t)(v[k] | (k ? 128 : 0));
        ev[n++] = e[i].a;
        ev[n++] = e[i].b;
        if ((e[i].a & 0xF0) != 0xC0) ev[n++] = e[i].c;
    }
    ev[n++] = 0;
    ev[n++] = 0xFF;
    ev[n++] = 0x2F;
    ev[n++] = 0;
    FILE *f = fopen(path, "wb");
    fwrite("MThd", 1, 4, f);
    put32(f, 6);
    fputc(0, f);
    fputc(0, f);
    fputc(0, f);
    fputc(1, f);
    fputc(0, f);
    fputc(96, f);
    fwrite("MTrk", 1, 4, f);
    put32(f, (uint32_t)n);
    fwrite(ev, 1, (size_t)n, f);
    fclose(f);
}

static void make_long(const char *path)
{
    static uint8_t ev[262144];
    int n = 0;
    ev[n++] = 0;
    ev[n++] = 0xC0;
    ev[n++] = 0;
    for (int bar = 0; bar < 64; bar++)
        for (int e8 = 0; e8 < 8; e8++) {
            int k = 40 + (bar * bar * 13 + bar * 3 + e8 * 5) % 37;
            for (int v = 0; v < 3; v++) {
                ev[n++] = 0;
                ev[n++] = 0x90;
                ev[n++] = (uint8_t)(k + v * 4);
                ev[n++] = 90;
            }
            for (int v = 0; v < 3; v++) {
                ev[n++] = v ? 0 : 40;
                ev[n++] = 0x80;
                ev[n++] = (uint8_t)(k + v * 4);
                ev[n++] = 0;
            }
            ev[n++] = 8;
            ev[n++] = 0x90;
            ev[n++] = 0;
            ev[n++] = 0;
        }
    ev[n++] = 0;
    ev[n++] = 0xFF;
    ev[n++] = 0x2F;
    ev[n++] = 0;
    FILE *f = fopen(path, "wb");
    fwrite("MThd", 1, 4, f);
    put32(f, 6);
    fputc(0, f);
    fputc(1, f);
    fputc(0, f);
    fputc(1, f);
    fputc(0, f);
    fputc(96, f);
    fwrite("MTrk", 1, 4, f);
    put32(f, (uint32_t)n);
    fwrite(ev, 1, (size_t)n, f);
    fclose(f);
}

static void make_bad(const char *path, int ntr, uint32_t len, const uint8_t *ev, int n)
{
    FILE *f = fopen(path, "wb");
    fwrite("MThd", 1, 4, f);
    put32(f, 6);
    fputc(0, f);
    fputc(1, f);
    fputc(ntr >> 8, f);
    fputc(ntr & 255, f);
    fputc(0, f);
    fputc(96, f);
    fwrite("MTrk", 1, 4, f);
    put32(f, len);
    fwrite(ev, 1, (size_t)n, f);
    fclose(f);
}

static void check_project(const char *label, Project *p, int expectDrums)
{
    int steps = 0, clips = 0, drums = 0, banks = 0;
    for (int c = 0; c < p->numChannels; c++) {
        drums += p->ch[c].type == CH_SAMPLER;
        banks += p->ch[c].type == CH_ROMPLER;
        CHECK(p->ch[c].samplePath[0] || p->ch[c].kit != KIT_NONE, "%s: channel %d has no sound", label, c);
    }
    for (int q = 0; q < DSFL_PATTERNS; q++)
        for (int c = 0; c < DSFL_CHANNELS; c++)
            for (int s = 0; s < DSFL_MAX_STEPS; s++) steps += p->pat[q].steps[c][s].on != 0;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++) clips += p->clips[i].used;
    printf("  %-22s %3d BPM  %2d ch (%d kit, %d bank)  %4d notes  %4d steps  %2d clips\n", label, p->bpm, p->numChannels, drums, banks,
            p->noteCount, steps, clips);
    CHECK(p->numChannels > 0 && clips > 0, "%s: empty", label);
    CHECK(p->noteCount > 0 || steps > 0, "%s: nothing to play", label);
    if (expectDrums) CHECK(drums > 0 && steps > 0, "%s: no drums", label);
    static Project q;
    CHECK(project_save(p, "/tmp/midi_import_test.dsfl") == PRJ_OK, "%s: save", label);
    CHECK(project_load(&q, "/tmp/midi_import_test.dsfl") == PRJ_OK, "%s: load", label);
    CHECK(q.noteCount == p->noteCount && q.numChannels == p->numChannels && q.bpm == p->bpm, "%s: save/load differs", label);
}

static void type0_checks(const char *label, const Project *p)
{
    int piano = 0, strings = 0, kick = 0, snare = 0, hat = 0;
    for (int c = 0; c < p->numChannels; c++) {
        piano |= strstr(p->ch[c].samplePath, "General MIDI/001") != NULL;
        strings |= strstr(p->ch[c].samplePath, "General MIDI/049") != NULL;
        kick |= !strcmp(p->ch[c].name, "Kick");
        snare |= !strcmp(p->ch[c].name, "Snare");
        hat |= !strcmp(p->ch[c].name, "Hat");
    }
    CHECK(piano && strings, "%s: programs 0 and 48 not picked", label);
    CHECK(kick && snare && hat, "%s: drums not split into kick / snare / hat", label);
    CHECK(p->bpm == 140, "%s: tempo %d", label, p->bpm);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: midi_import_test <library dir>\n");
        return 2;
    }
    static char root[] = "/tmp/midi_import_root", lib[PATH_MAX + 64];
    if (system("rm -rf /tmp/midi_import_root && mkdir -p /tmp/midi_import_root")) return 2;
    char abs[PATH_MAX];
    if (!realpath(argv[1], abs)) return 2;
    snprintf(lib, sizeof(lib), "ln -s \"%s/rompler\" /tmp/midi_import_root/rompler", abs);
    if (system(lib)) return 2;
    s_root = root;
    static Project p;
    char msg[96];

    make_type0("/tmp/type0_test.mid");
    printf("made-up type 0 file, no kits on the card:\n");
    CHECK(midi_import(&p, "/tmp/type0_test.mid", NULL, msg, sizeof(msg)), "type 0: %s", msg);
    printf("  %s\n", msg);
    check_project("type0 built-in", &p, 1);
    type0_checks("type0 built-in", &p);
    int builtin = 0;
    for (int c = 0; c < p.numChannels; c++) builtin += p.ch[c].type == CH_SAMPLER && p.ch[c].kit != KIT_NONE && !p.ch[c].samplePath[0];
    CHECK(builtin >= 3, "built-in drums: %d channels", builtin);

    printf("made-up type 0 file, with a kit of your own:\n");
    if (system("mkdir -p '/tmp/midi_import_root/kits/My Kit' '/tmp/midi_import_root/kits/Zed Kit'")) return 2;
    FILE *kf = fopen("/tmp/midi_import_root/kits/My Kit/kit.txt", "w");
    fprintf(kf,
            "# kit\nk.wav|Kick|0\n8.wav|808|60\ns.wav|Snare|0\nc.wav|Clap|0\nh.wav|Hat|0\no.wav|OpenHat|0\np.wav|Perc|0\nx.wav|Crash|0\n");
    fclose(kf);
    kf = fopen("/tmp/midi_import_root/kits/Zed Kit/kit.txt", "w");
    fprintf(kf, "z.wav|Kick|0\n");
    fclose(kf);
    CHECK(midi_import(&p, "/tmp/type0_test.mid", NULL, msg, sizeof(msg)), "type 0 + kit: %s", msg);
    check_project("type0 own kit", &p, 1);
    type0_checks("type0 own kit", &p);
    int own = 0;
    for (int c = 0; c < p.numChannels; c++) own += !strncmp(p.ch[c].samplePath, "kits/My Kit/", 12);
    CHECK(own >= 3, "own kit (first A-Z): %d channels", own);

    printf("a long MIDI file (64 bars, every bar different):\n");
    make_long("/tmp/long_test.mid");
    CHECK(midi_import(&p, "/tmp/long_test.mid", NULL, msg, sizeof(msg)), "long: %s", msg);
    printf("  %s\n", msg);
    check_project("long", &p, 0);
    CHECK(p.noteCount > 1024 && strstr(msg, "Imported 64 bars") && !strstr(msg, "limit"), "long: %d notes, %s", p.noteCount, msg);

    printf("broken MIDI files (must stop, not hang or read past the end):\n");
    static const uint8_t bigMeta[] = { 0, 0xFF, 0x01, 0x8F, 0xFF, 0xFF, 0xFF, 0x78, 'h', 'i', 0, 0xFF, 0x2F, 0 };
    make_bad("/tmp/bad_test.mid", 1, sizeof(bigMeta), bigMeta, sizeof(bigMeta));
    CHECK(!midi_import(&p, "/tmp/bad_test.mid", NULL, msg, sizeof(msg)), "5-byte meta length imported");
    static const uint8_t bigSysex[] = { 0, 0xF0, 0x8F, 0xFF, 0xFF, 0xFF, 0x79, 0, 0xFF, 0x2F, 0 };
    make_bad("/tmp/bad_test.mid", 1, sizeof(bigSysex), bigSysex, sizeof(bigSysex));
    CHECK(!midi_import(&p, "/tmp/bad_test.mid", NULL, msg, sizeof(msg)), "5-byte SysEx length imported");
    static const uint8_t wrapLen[] = { 0, 0xFF, 0x01, 0x83, 0x80, 0x80, 0x80, 0, 0xFF, 0x2F, 0, 0, 0, 0, 0, 0 };
    make_bad("/tmp/bad_test.mid", 65535, 0xFFFFFFF8u, wrapLen, sizeof(wrapLen));
    CHECK(!midi_import(&p, "/tmp/bad_test.mid", NULL, msg, sizeof(msg)), "track length near 2^32 imported");
    static const uint8_t cut[] = { 0, 0xC0, 0, 0, 0x90, 60, 100, 0, 0xFF, 0x51, 3, 7, 0xA1, 0, 0xFF };
    make_bad("/tmp/bad_test.mid", 3, 4096, cut, sizeof(cut));
    CHECK(!midi_import(&p, "/tmp/bad_test.mid", NULL, msg, sizeof(msg)), "cut-off track imported");

    CHECK(!midi_import(&p, "/etc/hostname", NULL, msg, sizeof(msg)), "a text file imported");
    printf(fails ? "MIDI IMPORT: %d FAILED\n" : "ALL MIDI IMPORT TESTS PASSED\n", fails);
    return fails ? 1 : 0;
}
