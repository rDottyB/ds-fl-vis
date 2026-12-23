#include <nds.h>
#include <maxmod9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "audio_ds.h"
#include "mixer.h"
#include "synthkit.h"
#include "wav.h"
#include "export.h"
#include "instr.h"
#include "chop.h"
#include "storage.h"
#include <dirent.h>
#include "syrum_host.h"

#define RATE_DSI 32768
#define RATE_DS 22050
#define STREAM_LEN 512
#define CPU_TIMER 2
#define PREVIEW_MAX (2u * 1024 * 1024)

typedef struct {
    int16_t *data;
    uint32_t bytes, frames, rate;
    int owned;
    char label[40];
    int8_t wave[WAVE_BINS * 2];
    int hasWave;
    uint32_t srcFrames;
} Slot;

static Mixer s_mix;

#ifdef DTCM_BSS
static MixScratch s_scr DTCM_BSS;
#else
static MixScratch s_scr;
#endif
#define PROF_TIMER 3

static uint32_t prof_clock(void) { return timerTick(PROF_TIMER); }

static void attach_fast_paths(void)
{
    s_mix.scr = &s_scr;
    s_mix.clock = prof_clock;
}
static Project *s_proj;
static Transport *s_tr;
static uint32_t s_rate;

static Slot s_slot[DSFL_CHANNELS];
static Slot s_prev;
static int16_t *s_kit[KIT_COUNT];
static uint32_t s_kitBytes[KIT_COUNT], s_kitFrames[KIT_COUNT], s_kitRate[KIT_COUNT];
static int s_kitOwned[KIT_COUNT];
static uint32_t s_kitSrcFrames[KIT_COUNT];
static const char *k_kitLabel[KIT_COUNT] = { "808", "kick", "clap", "hihat", "snare", "perc" };

#define ROM_SLOTS (16 + 16)
typedef struct {
    MixZone z[MIX_ZONES];
    int n;
    uint32_t bytes;
    char key[DSFL_PATH_MAX + 8];
} RomCache;
static RomCache s_rom[ROM_SLOTS];
static char s_packName[16][24];
static int s_packCount;
static int16_t *s_chime;
static uint32_t s_chimeFrames;
static uint32_t s_used, s_budget, s_perSampleMax;

static volatile uint32_t s_cpuAcc, s_cpuBudget;
static int s_cpuSmooth;

#define SCOPE_N 512
static int16_t s_scope[SCOPE_N];
static volatile uint32_t s_scopeW;
static int s_scopeOn;
static int16_t s_side[SCOPE_N];
void audio_scope_enable(int on) { s_scopeOn = on; }
void audio_scope_side(int16_t *out, int n)
{
    uint32_t w = s_scopeW;
    for (int i = 0; i < n; i++) out[i] = s_side[(w - n + i) & (SCOPE_N - 1)];
}
void audio_scope(int16_t *out, int n)
{
    uint32_t w = s_scopeW;
    for (int i = 0; i < n; i++) out[i] = s_scope[(w - n + i) & (SCOPE_N - 1)];
}

static int s_loud;
void audio_set_loud(int on) { s_loud = on; }

static void loud(mm_addr dest, mm_word frames)
{
    enum { KNEE = 16384, ROOM = 32767 - KNEE };
    int16_t *d = (int16_t *)dest;
    for (uint32_t i = 0; i < frames * 2; i++) {
        int32_t x = d[i] * 2, ax = x < 0 ? -x : x;
        if (ax > KNEE) {
            int32_t over = ax - KNEE;
            ax = KNEE + over * ROOM / (over + ROOM);
            x = x < 0 ? -ax : ax;
        }
        d[i] = (int16_t)x;
    }
}

static mm_word stream_cb(mm_word length, mm_addr dest, mm_stream_formats format)
{
    (void)format;
    u16 t0 = timerTick(CPU_TIMER);
    mixer_render(&s_mix, s_proj, s_tr, (int16_t *)dest, length);
    if (s_scopeOn == 2 || (s_scopeOn && s_tr->playing)) {
        const int16_t *d = (const int16_t *)dest;
        uint32_t n = length > SCOPE_N ? SCOPE_N : length, w = s_scopeW;
        for (uint32_t i = length - n; i < length; i++, w++) {
            s_scope[w & (SCOPE_N - 1)] = (int16_t)((d[2 * i] + d[2 * i + 1]) >> 1);
            s_side[w & (SCOPE_N - 1)] = (int16_t)((d[2 * i] - d[2 * i + 1]) >> 1);
        }
        s_scopeW = w;
    }
    if (s_loud) loud(dest, length);
    u16 dt = (u16)(timerTick(CPU_TIMER) - t0);
    uint32_t budget = (uint32_t)length * (BUS_CLOCK >> 10) / s_rate;
    if (dt > budget * 3 / 4) syrum_host_overload();
    s_cpuAcc += dt;
    s_cpuBudget += budget;
    return length;
}

static int s_lockIme, s_lockDepth;
void app_lock(void)
{
    int ime = enterCriticalSection();
    if (s_lockDepth++ == 0) s_lockIme = ime;
}
void app_unlock(void)
{
    if (--s_lockDepth == 0) leaveCriticalSection(s_lockIme);
}

uint32_t audio_ram_used(void) { return s_used; }
uint32_t audio_ram_budget(void) { return s_budget; }
uint32_t audio_rate(void) { return s_rate; }
int audio_is_custom(int ch) { return ch >= 0 && ch < DSFL_CHANNELS && s_slot[ch].owned; }
const char *audio_label(int ch) { return (s_slot[ch].data || s_slot[ch].label[0]) ? s_slot[ch].label : "(empty)"; }
uint32_t audio_frames(int ch) { return s_slot[ch].data ? s_slot[ch].frames : 0; }
uint32_t audio_slice_frames(int ch) { return s_slot[ch].data ? (s_slot[ch].srcFrames ? s_slot[ch].srcFrames : s_slot[ch].frames) : 0; }
uint32_t audio_sample_rate(int ch) { return s_slot[ch].rate; }
const int16_t *audio_mix_data(int ch, uint32_t *frames, uint32_t *rate)
{
    *frames = s_mix.slot[ch].frames;
    *rate = s_mix.slot[ch].rate;
    return s_mix.slot[ch].data;
}
const int8_t *audio_wave(int ch) { return s_slot[ch].hasWave ? s_slot[ch].wave : NULL; }
const int8_t *audio_preview_wave(void) { return s_prev.hasWave ? s_prev.wave : NULL; }
uint32_t audio_preview_frames(void) { return s_prev.frames; }
uint32_t audio_preview_rate(void) { return s_prev.rate; }
uint8_t audio_trig_count(int ch) { return s_mix.trig[ch]; }
int audio_voices(void) { return s_mix.activeVoices; }

static void make_wave(Slot *s)
{
    s->hasWave = 0;
    if (!s->data || s->frames < 2) return;
    for (int b = 0; b < WAVE_BINS; b++) {
        uint32_t a = (uint32_t)((uint64_t)s->frames * b / WAVE_BINS);
        uint32_t e = (uint32_t)((uint64_t)s->frames * (b + 1) / WAVE_BINS);
        int lo = 0, hi = 0;
        uint32_t stepN = (e - a) / 512 + 1;
        for (uint32_t i = a; i < e; i += stepN) {
            int v = s->data[i];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        s->wave[b * 2] = (int8_t)(lo >> 8);
        s->wave[b * 2 + 1] = (int8_t)(hi >> 8);
    }
    s->hasWave = 1;
}

int audio_cpu_percent(void)
{
    uint32_t acc, bud;
    int ime = enterCriticalSection();
    acc = s_cpuAcc;
    bud = s_cpuBudget;
    s_cpuAcc = 0;
    s_cpuBudget = 0;
    leaveCriticalSection(ime);
    if (bud > 0) s_cpuSmooth = (s_cpuSmooth * 3 + (int)(acc * 100u / bud)) / 4;
    return s_cpuSmooth;
}

void audio_cpu_split(int *voices, int *fx, int *master)
{
    static int sv, sf, sm;
    static uint32_t lastTick;
    int ime = enterCriticalSection();
    uint32_t pv = s_mix.prof[0], pf = s_mix.prof[1], pm = s_mix.prof[2];
    s_mix.prof[0] = s_mix.prof[1] = s_mix.prof[2] = 0;
    leaveCriticalSection(ime);
    uint32_t now = timerTick(CPU_TIMER), el = (uint16_t)(now - lastTick);
    lastTick = now;
    if (el) {
        uint32_t den = el * 16;
        uint64_t rv = (uint64_t)pv * 100 / den, rf = (uint64_t)pf * 100 / den, rm = (uint64_t)pm * 100 / den;
        /* The timer wraps after ~2 s. A longer gap between calls gives a short window with a lot of
           work in it, so skip that reading instead of showing thousands of percent. */
        if (rv + rf + rm <= 100) {
            sv = (sv + (int)rv) / 2;
            sf = (sf + (int)rf) / 2;
            sm = (sm + (int)rm) / 2;
        }
    }
    *voices = sv;
    *fx = sf;
    *master = sm;
}

void audio_peaks(uint16_t out[MIX_TRACKS][2], int *clipped)
{
    int ime = enterCriticalSection();
    mixer_take_peaks(&s_mix, out, clipped);
    leaveCriticalSection(ime);
}

static int16_t *resample_to_mix(int16_t *d, uint32_t *frames, uint32_t *rate, uint32_t *bytes)
{
    uint32_t n = *frames, src = *rate, dst = s_rate;
    if (!d || n < 2 || !src || src == dst || (uint64_t)dst * 100 > (uint64_t)src * 105) return d;
    uint32_t inc = (uint32_t)(((uint64_t)src * 65536u) / dst);
    if (!inc) return d;
    uint64_t cnt = (((uint64_t)n << 16) + inc - 1) / inc;
    if (cnt < 2 || cnt > 0x7FFFFFFF) return d;
    int16_t *o = (int16_t *)malloc((size_t)cnt * 2 + 4);
    if (!o) return d;
    uint32_t idx = 0, frac = 0, fi = inc & 0xFFFF, ii = inc >> 16;
    for (uint32_t k = 0; k < cnt; k++) {
        int32_t s0 = d[idx], s1 = idx + 1 < n ? d[idx + 1] : 0;
        o[k] = (int16_t)(s0 + (((s1 - s0) * (int32_t)(frac >> 2)) >> 14));
        frac += fi;
        idx += ii + (frac >> 16);
        frac &= 0xFFFF;
    }
    free(d);
    *frames = (uint32_t)cnt;
    *rate = dst;
    *bytes = (uint32_t)cnt * 2;
    return o;
}

static void attach(int ch)
{
    const Slot *s = &s_slot[ch];
    app_lock();
    mixer_set_sample(&s_mix, ch, s->data, s->frames, s->rate);
    app_unlock();
}

void audio_use_builtin(int ch)
{
    Slot *s = &s_slot[ch];
    app_lock();
    mixer_set_sample(&s_mix, ch, NULL, 0, 0);
    if (s_proj->ch[ch].type == CH_SLICER) mixer_set_zones(&s_mix, ch, NULL, 0);
    app_unlock();
    if (s->owned && s->data) {
        free(s->data);
        s_used -= s->bytes;
    }
    memset(s, 0, sizeof(*s));
    int k = s_proj->ch[ch].kit;
    if ((s_proj->ch[ch].type == CH_SAMPLER || s_proj->ch[ch].type == CH_SLICER) && k < KIT_COUNT && s_kit[k]) {
        s->data = s_kit[k];
        s->bytes = s_kitBytes[k];
        s->frames = s_kitFrames[k];
        s->rate = s_kitRate[k];
        s->srcFrames = s_kitSrcFrames[k];
        snprintf(s->label, sizeof(s->label), "%s", s_kitOwned[k] ? "kit/" : "built-in");
        if (s_kitOwned[k]) snprintf(s->label, sizeof(s->label), "kit/%s.wav", k_kitLabel[k]);
        make_wave(s);
    }
    attach(ch);
}

int audio_rom_pack_count(void) { return s_packCount; }
const char *audio_rom_pack_name(int i) { return (i >= 0 && i < s_packCount) ? s_packName[i] : ""; }

static void scan_packs(void)
{
    s_packCount = 0;
    if (!storage_ok()) return;
    char dir[DSFL_PATH_MAX];
    storage_path(dir, sizeof(dir), "rompler");
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && s_packCount < 16) {
        if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof(s_packName[0])) continue;
        char zf[DSFL_PATH_MAX + 280];
        snprintf(zf, sizeof(zf), "%s/%s/zones.txt", dir, de->d_name);
        FILE *f = fopen(zf, "r");
        if (!f) continue;
        fclose(f);
        strcpy(s_packName[s_packCount++], de->d_name);
    }
    closedir(d);
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x == ' ' || x == '_' || x == '-') {
            if (y == ' ' || y == '_' || y == '-') continue;
            return 0;
        }
        if (x != y) return 0;
    }
    return *a == *b;
}

static int pack_for_builtin(int idx)
{
    const RomInfo *r = instr_rom(idx);
    for (int i = 0; i < s_packCount; i++)
        if (same_name(s_packName[i], r->name) || same_name(s_packName[i], r->chName)) return i;
    return -1;
}

static void rom_free(RomCache *c)
{
    for (int i = 0; i < c->n; i++)
        if (c->z[i].data) free((void *)c->z[i].data);
    s_used -= c->bytes;
    memset(c, 0, sizeof(*c));
}

static int load_pack(RomCache *c, const char *name, char *err, int errLen)
{
    char dir[DSFL_PATH_MAX], zf[DSFL_PATH_MAX + 16];
    storage_path(dir, sizeof(dir), "rompler");
    snprintf(zf, sizeof(zf), "%s/%s/zones.txt", dir, name);
    FILE *f = fopen(zf, "r");
    if (!f) {
        snprintf(err, errLen, "No zones.txt");
        return 0;
    }
    char line[160];
    c->n = 0;
    while (fgets(line, sizeof(line), f) && c->n < MIX_ZONES) {
        char file[64];
        unsigned root, lo, hi;
        unsigned long ls, le;
        if (line[0] == '#' || sscanf(line, "%63s %u %u %u %lu %lu", file, &root, &lo, &hi, &ls, &le) != 6) continue;
        char wp[DSFL_PATH_MAX + 96];
        snprintf(wp, sizeof(wp), "%s/%s/%s", dir, name, file);
        uint32_t avail = s_budget > s_used ? s_budget - s_used : 0;
        WavSample w;
        WavResult r = wav_load(wp, avail < s_perSampleMax ? avail : s_perSampleMax, &w);
        if (r != WAV_OK) {
            snprintf(err, errLen, "%s: %s", file, wav_error_str(r));
            continue;
        }
        MixZone *z = &c->z[c->n++];
        z->data = w.data;
        z->frames = w.frames;
        z->rate = w.rate;
        z->root = (uint8_t)root;
        z->lo = (uint8_t)lo;
        z->hi = (uint8_t)hi;
        z->loopStart = (uint32_t)ls;
        z->loopEnd = (uint32_t)(le <= w.frames ? le : 0);
        c->bytes += w.bytes;
        s_used += w.bytes;
    }
    fclose(f);
    return c->n > 0;
}

#define BANK_MAX 8
#define BINST_MAX 448
typedef struct {
    char name[24];
    char group[8];
    uint8_t prm[5];
} BankInst;
static BankInst s_binst[BINST_MAX];
static char s_bankName[BANK_MAX][20];
static int s_bankFirst[BANK_MAX], s_bankN[BANK_MAX], s_bankCount, s_binstCount;

static int bank_rank(const char *n) { return strcmp(n, "General MIDI") != 0; }

static void scan_banks(void)
{
    s_bankCount = s_binstCount = 0;
    if (!storage_ok()) return;
    char dir[DSFL_PATH_MAX], names[BANK_MAX][20];
    int nn = 0;
    storage_path(dir, sizeof(dir), "rompler");
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && nn < BANK_MAX) {
        if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof(names[0])) continue;
        char bf[DSFL_PATH_MAX + 280];
        snprintf(bf, sizeof(bf), "%s/%s/bank.txt", dir, de->d_name);
        FILE *f = fopen(bf, "r");
        if (!f) continue;
        fclose(f);
        strcpy(names[nn++], de->d_name);
    }
    closedir(d);
    for (int i = 1; i < nn; i++)
        for (int j = i; j > 0; j--) {
            int a = bank_rank(names[j - 1]), b = bank_rank(names[j]);
            if (a < b || (a == b && strcmp(names[j - 1], names[j]) <= 0)) break;
            char t[20];
            strcpy(t, names[j]);
            strcpy(names[j], names[j - 1]);
            strcpy(names[j - 1], t);
        }
    for (int b = 0; b < nn && s_binstCount < BINST_MAX; b++) {
        char bf[DSFL_PATH_MAX + 280], line[160];
        snprintf(bf, sizeof(bf), "%s/%s/bank.txt", dir, names[b]);
        FILE *f = fopen(bf, "r");
        if (!f) continue;
        int first = s_binstCount;
        while (fgets(line, sizeof(line), f) && s_binstCount < BINST_MAX) {
            char fo[64], g[16];
            unsigned v[5];
            if (line[0] == '#' || sscanf(line, "%63[^|]|%15[^|]|%u|%u|%u|%u|%u", fo, g, &v[0], &v[1], &v[2], &v[3], &v[4]) != 7) continue;
            if (strlen(fo) >= sizeof(s_binst[0].name)) continue;
            BankInst *bi = &s_binst[s_binstCount++];
            strcpy(bi->name, fo);
            snprintf(bi->group, sizeof(bi->group), "%.7s", g);
            for (int k = 0; k < 5; k++) bi->prm[k] = (uint8_t)(v[k] > 127 ? 127 : v[k]);
        }
        fclose(f);
        if (s_binstCount == first) continue;
        strcpy(s_bankName[s_bankCount], names[b]);
        s_bankFirst[s_bankCount] = first;
        s_bankN[s_bankCount] = s_binstCount - first;
        s_bankCount++;
    }
}

int audio_bank_count(void) { return s_bankCount; }
void audio_rescan_banks(void) { scan_banks(); }
const char *audio_bank_name(int b) { return (b >= 0 && b < s_bankCount) ? s_bankName[b] : ""; }
static int audio_bank_find(const char *name)
{
    for (int b = 0; b < s_bankCount; b++)
        if (!strcmp(s_bankName[b], name)) return b;
    return -1;
}
int audio_bank_size(int b) { return (b >= 0 && b < s_bankCount) ? s_bankN[b] : 0; }
static const BankInst *binst(int b, int i)
{
    return (b >= 0 && b < s_bankCount && i >= 0 && i < s_bankN[b]) ? &s_binst[s_bankFirst[b] + i] : NULL;
}
const char *audio_bank_inst(int b, int i)
{
    const BankInst *x = binst(b, i);
    return x ? x->name : "";
}
const char *audio_bank_group(int b, int i)
{
    const BankInst *x = binst(b, i);
    return x ? x->group : "";
}
const uint8_t *audio_bank_params(int b, int i)
{
    const BankInst *x = binst(b, i);
    return x ? x->prm : NULL;
}
int audio_bank_of(const char *samplePath, int *inst)
{
    const char *sl = strchr(samplePath, '/');
    if (inst) *inst = -1;
    if (!sl) return -1;
    char bn[20];
    int n = (int)(sl - samplePath);
    if (n <= 0 || n >= (int)sizeof(bn)) return -1;
    memcpy(bn, samplePath, n);
    bn[n] = 0;
    int b = audio_bank_find(bn);
    if (b < 0) return -1;
    if (inst)
        for (int i = 0; i < s_bankN[b]; i++)
            if (!strcmp(s_binst[s_bankFirst[b] + i].name, sl + 1)) {
                *inst = i;
                break;
            }
    return b;
}

static void rom_gc(void)
{
    for (int i = 0; i < ROM_SLOTS; i++) {
        if (!s_rom[i].n) continue;
        int used = 0;
        for (int ch = 0; ch < s_proj->numChannels && !used; ch++) {
            const Channel *c = &s_proj->ch[ch];
            char key[DSFL_PATH_MAX + 8];
            if (c->type != CH_ROMPLER) continue;
            else if (c->samplePath[0]) snprintf(key, sizeof(key), "pack:%s", c->samplePath);
            else snprintf(key, sizeof(key), "rom:%d", c->preset);
            used = !strcmp(key, s_rom[i].key);
        }
        if (!used) rom_free(&s_rom[i]);
    }
}

static int setup_rompler(int ch, char *err, int errLen)
{
    Channel *c = &s_proj->ch[ch];
    char key[DSFL_PATH_MAX + 8];
    int pack = -1;
    if (c->samplePath[0]) snprintf(key, sizeof(key), "pack:%s", c->samplePath);
    else {
        pack = pack_for_builtin(c->preset);
        snprintf(key, sizeof(key), "rom:%d", c->preset);
    }
    app_lock();
    mixer_set_zones(&s_mix, ch, NULL, 0);
    app_unlock();
    rom_gc();
    RomCache *hit = NULL, *freeSlot = NULL;
    for (int i = 0; i < ROM_SLOTS; i++) {
        if (s_rom[i].n && !strcmp(s_rom[i].key, key)) hit = &s_rom[i];
        if (!s_rom[i].n && !freeSlot) freeSlot = &s_rom[i];
    }
    if (!hit) {
        if (!freeSlot) {
            snprintf(err, errLen, "Too many instruments");
            return 0;
        }
        hit = freeSlot;
        memset(hit, 0, sizeof(*hit));
        int ok;
        if (c->samplePath[0]) ok = load_pack(hit, c->samplePath, err, errLen);
        else if (pack >= 0 && load_pack(hit, s_packName[pack], err, errLen)) ok = 1;
        else {
            if (s_used + 1200u * 1024 > s_budget) {
                snprintf(err, errLen, "Sample RAM full");
                return 0;
            }
            hit->n = instr_rom_render(c->preset, hit->z, MIX_ZONES, &hit->bytes);
            ok = hit->n > 0;
            if (ok) s_used += hit->bytes;
            else snprintf(err, errLen, "Out of memory");
        }
        if (!ok) {
            rom_free(hit);
            return 0;
        }
        snprintf(hit->key, sizeof(hit->key), "%s", key);
    }
    app_lock();
    mixer_set_zones(&s_mix, ch, hit->z, hit->n);
    app_unlock();
    Slot *s = &s_slot[ch];
    memset(s, 0, sizeof(*s));
    snprintf(s->label, sizeof(s->label), "%s", c->samplePath[0] ? c->samplePath : (pack >= 0 ? "SD pack" : "built-in"));
    const MixZone *mz = &hit->z[hit->n / 2];
    s->data = (int16_t *)mz->data;
    s->frames = mz->frames;
    s->rate = mz->rate;
    make_wave(s);
    s->data = NULL;
    s->hasWave = 1;
    return 1;
}

void audio_slicer_refresh(int ch)
{
    Channel *c = &s_proj->ch[ch];
    const MixSample *sm = &s_mix.slot[ch];
    MixZone z[MIX_ZONES];
    int n = c->nSlices > MIX_ZONES ? MIX_ZONES : c->nSlices;
    if (!sm->data || !sm->frames) n = 0;
    uint32_t sf = s_slot[ch].srcFrames ? s_slot[ch].srcFrames : sm->frames;
    for (int i = 0; i < n; i++) {
        uint32_t st = (uint32_t)((uint64_t)c->slice[i] * sm->frames / sf);
        uint32_t en = i + 1 < n ? (uint32_t)((uint64_t)c->slice[i + 1] * sm->frames / sf) : sm->frames;
        if (st >= sm->frames) st = 0;
        if (en > sm->frames || en <= st) en = sm->frames;
        memset(&z[i], 0, sizeof(z[i]));
        z[i].data = sm->data + st;
        z[i].frames = en - st;
        z[i].rate = sm->rate;
        z[i].root = z[i].lo = z[i].hi = (uint8_t)(DSFL_ROOT_KEY + i);
    }
    app_lock();
    mixer_set_zones(&s_mix, ch, z, n);
    app_unlock();
}

int audio_slicer_make(int ch, int mode)
{
    Channel *c = &s_proj->ch[ch];
    const MixSample *sm = &s_mix.slot[ch];
    if (!sm->data || sm->frames < 64) return 0;
    uint32_t pts[DSFL_SLICES];
    int n = mode <= 0 ? chop_detect(sm->data, sm->frames, sm->rate, DSFL_SLICES, pts) : chop_even(sm->frames, mode, pts);
    uint32_t sf = s_slot[ch].srcFrames ? s_slot[ch].srcFrames : sm->frames;
    for (int i = 0; i < DSFL_SLICES; i++) c->slice[i] = i < n ? (uint32_t)((uint64_t)pts[i] * sf / sm->frames) : 0;
    c->nSlices = (uint8_t)n;
    c->type = CH_SLICER;
    c->prm[SP_ATK] = 0;
    c->prm[SP_DEC] = 0;
    c->prm[SP_SUS] = 127;
    c->prm[SP_REL] = 8;
    audio_slicer_refresh(ch);
    return n;
}

void audio_slicer_off(int ch)
{
    Channel *c = &s_proj->ch[ch];
    c->type = CH_SAMPLER;
    c->nSlices = 0;
    app_lock();
    mixer_set_zones(&s_mix, ch, NULL, 0);
    app_unlock();
}

static MixZone s_drawZ[DSFL_CHANNELS][MIX_ZONES];
static int s_drawN[DSFL_CHANNELS];
static uint32_t s_drawBytes[DSFL_CHANNELS];

static void draw_free(int ch)
{
    for (int k = 0; k < s_drawN[ch]; k++) free((void *)s_drawZ[ch][k].data);
    s_used -= s_drawBytes[ch];
    s_drawN[ch] = 0;
    s_drawBytes[ch] = 0;
}

void audio_channels_shifted(int from)
{
    char err[48];
    app_lock();
    mixer_stop_all(&s_mix);
    app_unlock();
    for (int ch = from < 0 ? 0 : from; ch < DSFL_CHANNELS; ch++) {
        if (ch < s_proj->numChannels) audio_setup_channel(ch, err, sizeof(err));
        else {
            app_lock();
            mixer_set_zones(&s_mix, ch, NULL, 0);
            app_unlock();
            if (s_drawN[ch]) draw_free(ch);
            audio_use_builtin(ch);
        }
    }
    rom_gc();
}

int audio_draw_update(int ch)
{
    if (ch < 0 || ch >= DSFL_CHANNELS || s_proj->ch[ch].type != CH_DRAW) return 0;
    MixZone z[MIX_ZONES];
    uint32_t bytes;
    int n = instr_draw_render(instr_draw_wave(&s_proj->ch[ch]), z, MIX_ZONES, &bytes);
    if (!n) return 0;
    app_lock();
    mixer_set_zones(&s_mix, ch, z, n);
    app_unlock();
    draw_free(ch);
    memcpy(s_drawZ[ch], z, sizeof(z));
    s_drawN[ch] = n;
    s_drawBytes[ch] = bytes;
    s_used += bytes;
    return 1;
}

int audio_setup_channel(int ch, char *err, int errLen)
{
    if (ch < 0 || ch >= DSFL_CHANNELS) return 0;
    Channel *c = &s_proj->ch[ch];
    err[0] = 0;
    if (c->type == CH_DRAW) {
        Slot *s = &s_slot[ch];
        app_lock();
        mixer_set_sample(&s_mix, ch, NULL, 0, 0);
        app_unlock();
        if (s->owned && s->data) {
            free(s->data);
            s_used -= s->bytes;
        }
        memset(s, 0, sizeof(*s));
        snprintf(s->label, sizeof(s->label), "Wave Draw");
        rom_gc();
        if (!audio_draw_update(ch)) {
            snprintf(err, errLen, "Out of memory");
            return 0;
        }
        return 1;
    }
    if (c->type == CH_SYRUM) {
        app_lock();
        mixer_set_sample(&s_mix, ch, NULL, 0, 0);
        mixer_set_zones(&s_mix, ch, NULL, 0);
        app_unlock();
        if (s_drawN[ch]) draw_free(ch);
        Slot *s = &s_slot[ch];
        if (s->owned && s->data) {
            free(s->data);
            s_used -= s->bytes;
        }
        memset(s, 0, sizeof(*s));
        snprintf(s->label, sizeof(s->label), "Syrum");
        rom_gc();
        if (!syrum_host_start(s_rate)) {
            snprintf(err, errLen, "Not enough memory for Syrum");
            return 0;
        }
        return 1;
    }
    if (s_drawN[ch]) {
        app_lock();
        mixer_set_zones(&s_mix, ch, NULL, 0);
        app_unlock();
        draw_free(ch);
    }
    if (c->type != CH_ROMPLER) {
        app_lock();
        mixer_set_zones(&s_mix, ch, NULL, 0);
        app_unlock();
    }
    if (c->type == CH_SAMPLER || c->type == CH_SLICER) {
        if (c->samplePath[0]) {
            char keep[DSFL_PATH_MAX];
            snprintf(keep, sizeof(keep), "%s", c->samplePath);
            if (!audio_load_wav(ch, keep, err, errLen)) {
                c->samplePath[0] = 0;
                audio_use_builtin(ch);
            }
        } else audio_use_builtin(ch);
        rom_gc();
        if (c->type == CH_SLICER) audio_slicer_refresh(ch);
        return err[0] == 0;
    }
    Slot *s = &s_slot[ch];
    app_lock();
    mixer_set_sample(&s_mix, ch, NULL, 0, 0);
    app_unlock();
    if (s->owned && s->data) {
        free(s->data);
        s_used -= s->bytes;
    }
    memset(s, 0, sizeof(*s));
    if (c->type == CH_SYNTH) {
        snprintf(s->label, sizeof(s->label), "DS Synth");
        rom_gc();
        return 1;
    }
    return setup_rompler(ch, err, errLen);
}

static void open_stream(void)
{
    mm_stream st = {
        .sampling_rate = s_rate,
        .buffer_length = STREAM_LEN,
        .callback = stream_cb,
        .format = MM_STREAM_16BIT_STEREO,
        .timer = MM_TIMER0,
        .manual = false,
    };
    mmStreamOpen(&st);
}

void audio_init(Project *p, Transport *t)
{
    s_proj = p;
    s_tr = t;
    s_rate = isDSiMode() ? RATE_DSI : RATE_DS;
    if (isDSiMode()) {
        s_budget = 10u * 1024 * 1024;
        s_perSampleMax = 4u * 1024 * 1024;
    } else {
        s_budget = 2u * 1024 * 1024 + 512u * 1024;
        s_perSampleMax = 1u * 1024 * 1024;
    }

    mixer_init(&s_mix, s_rate);
    attach_fast_paths();
    syrum_host_attach(&s_mix);
    mixer_set_clipper(&s_mix, p->clipThresh, p->clipPost);

    for (int k = 0; k < KIT_COUNT; k++) {
        int16_t *d = NULL;
        uint32_t bytes = 0;
        uint32_t n = synth_make(k, &d, &bytes);
        if (n) {
            uint32_t r = SYNTH_RATE;
            s_kitSrcFrames[k] = n;
            d = resample_to_mix(d, &n, &r, &bytes);
            s_kit[k] = d;
            s_kitBytes[k] = bytes;
            s_kitFrames[k] = n;
            s_kitRate[k] = r;
        }
    }
    s_chimeFrames = instr_render_chime(&s_chime);

    timerStart(CPU_TIMER, ClockDivider_1024, 0, NULL);
    timerStart(PROF_TIMER, ClockDivider_64, 0, NULL);
    soundEnable();
    mm_ds_system sys = { .mod_count = 0, .samp_count = 0, .mem_bank = 0, .fifo_channel = FIFO_MAXMOD };
    mmInit(&sys);
    open_stream();
}

void audio_sleep(int waking)
{
    if (!waking) {
        audio_stop();
        audio_preview_stop();
        mmStreamClose();
        app_lock();
        mixer_stop_all(&s_mix);
        if (g_mixExt && g_mixExtOwner == &s_mix) g_mixExt->reset();
        app_unlock();
        return;
    }
    s_cpuAcc = s_cpuBudget = 0;
    s_cpuSmooth = 0;
    soundEnable();
    open_stream();
}

int audio_is_fast(void) { return s_rate != RATE_DSI; }

void audio_set_fast(int fast)
{
    uint32_t rate = (fast || !isDSiMode()) ? RATE_DS : RATE_DSI;
    if (rate == s_rate) return;
    audio_stop();
    mmStreamClose();
    static Mixer keep;
    memcpy(keep.slot, s_mix.slot, sizeof(keep.slot));
    memcpy(keep.zone, s_mix.zone, sizeof(keep.zone));
    memcpy(keep.zoneCount, s_mix.zoneCount, sizeof(keep.zoneCount));
    int sv = s_mix.synthVoices, ml = s_mix.metroLevel;
    mixer_free(&s_mix);
    mixer_init(&s_mix, rate);
    attach_fast_paths();
    syrum_host_attach(&s_mix);
    syrum_host_set_rate(rate);
    MixSample metro = s_mix.slot[MIX_METRO];
    memcpy(s_mix.slot, keep.slot, sizeof(keep.slot));
    s_mix.slot[MIX_METRO] = metro;
    memcpy(s_mix.zone, keep.zone, sizeof(keep.zone));
    memcpy(s_mix.zoneCount, keep.zoneCount, sizeof(keep.zoneCount));
    s_mix.synthVoices = sv;
    s_mix.metroLevel = (uint8_t)ml;
    mixer_set_clipper(&s_mix, s_proj->clipThresh, s_proj->clipPost);
    s_rate = rate;
    s_cpuAcc = s_cpuBudget = 0;
    open_stream();
}

void audio_set_repeat(int ch, int ticks, int vel)
{
    app_lock();
    s_mix.repeatTicks = (uint8_t)ticks;
    s_mix.repeatVel = (uint8_t)vel;
    s_mix.repeatCh = (int8_t)(ticks ? ch : -1);
    app_unlock();
}

void audio_hold(int ch, int semis, int vel, int on) { mixer_hold(&s_mix, ch, semis, vel, on); }
void audio_set_xy(int on, int cut, int res, int thr)
{
    s_mix.xyCut = (uint8_t)cut;
    s_mix.xyRes = (uint8_t)res;
    s_mix.xyThrow = (uint8_t)thr;
    s_mix.xyOn = (uint8_t)on;
}

void audio_set_vibrato(int ch, int cents)
{
    s_mix.vibDepth = (uint8_t)(cents < 0 ? 0 : cents > 80 ? 80 : cents);
    s_mix.vibCh = (int8_t)ch;
}
void audio_set_metro_level(int l) { s_mix.metroLevel = (uint8_t)l; }
void audio_set_meters(int on) { s_mix.trackMeters = (uint8_t)(on != 0); }

void audio_set_synth_voices(int n) { s_mix.synthVoices = (uint8_t)(n < 1 ? 1 : n > 16 ? 16 : n); }
int audio_synth_voices(void) { return s_mix.synthVoices; }

void audio_load_kit_and_channels(char *msg, int msgLen)
{
    static int kitDone;
    msg[0] = 0;
    if (!kitDone) {
        scan_packs();
        scan_banks();
    }
    if (storage_ok() && !kitDone++)
        for (int k = 0; k < KIT_COUNT; k++) {
            char path[DSFL_PATH_MAX];
            snprintf(path, sizeof(path), "%s/kit/%s.wav", storage_root(), k_kitLabel[k]);
            WavSample w;
            WavResult r = wav_load(path, s_perSampleMax, &w);
            if (r == WAV_OK) {
                free(s_kit[k]);
                s_kitSrcFrames[k] = w.frames;
                w.data = resample_to_mix(w.data, &w.frames, &w.rate, &w.bytes);
                s_kit[k] = w.data;
                s_kitBytes[k] = w.bytes;
                s_kitFrames[k] = w.frames;
                s_kitRate[k] = w.rate;
                s_kitOwned[k] = 1;
                s_used += w.bytes;
            } else if (r != WAV_ERR_OPEN && !msg[0]) snprintf(msg, msgLen, "kit/%s.wav: %s", k_kitLabel[k], wav_error_str(r));
        }
    for (int ch = 0; ch < DSFL_CHANNELS; ch++) {
        char err[48];
        if (ch < s_proj->numChannels) {
            if (!audio_setup_channel(ch, err, sizeof(err)) && !msg[0]) snprintf(msg, msgLen, "%s: %s", s_proj->ch[ch].name, err);
        } else {
            app_lock();
            mixer_set_sample(&s_mix, ch, NULL, 0, 0);
            mixer_set_zones(&s_mix, ch, NULL, 0);
            app_unlock();
            if (s_drawN[ch]) draw_free(ch);
            Slot *s = &s_slot[ch];
            if (s->owned && s->data) {
                free(s->data);
                s_used -= s->bytes;
            }
            memset(s, 0, sizeof(*s));
        }
    }
}

void audio_play_chime(void)
{
    if (!s_chime) return;
    app_lock();
    mixer_set_sample(&s_mix, MIX_PREVIEW, s_chime, s_chimeFrames, INSTR_RATE);
    app_unlock();
    mixer_preview(&s_mix, MIX_PREVIEW, 0);
}

void audio_trigger(int ch, int semis) { mixer_preview(&s_mix, ch, semis); }
void audio_play(void) { audio_play_ex(0, 0); }
void audio_play_ex(int countIn, int fromBar)
{
    app_lock();
    transport_start(s_tr);
    if (s_proj->songMode && fromBar > 0) s_tr->tick = (uint32_t)fromBar * DSFL_TICKS_PER_BAR;
    if (countIn) s_tr->countIn = DSFL_TICKS_PER_BAR;
    mixer_start_transport(&s_mix);
    app_unlock();
}
void audio_stop(void)
{
    app_lock();
    transport_stop(s_tr);
    mixer_stop_all(&s_mix);
    app_unlock();
}
void audio_replace_project(const Project *src)
{
    app_lock();
    *s_proj = *src;
    mixer_stop_all(&s_mix);
    app_unlock();
}
void audio_update_clipper(void) { mixer_set_clipper(&s_mix, s_proj->clipThresh, s_proj->clipPost); }

static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *q = path; *q; q++)
        if (*q == '/' || *q == ':') b = q + 1;
    return b;
}

int audio_load_wav(int ch, const char *path, char *err, int errLen)
{
    if (ch < 0 || ch >= DSFL_CHANNELS) return 0;
    char full[DSFL_PATH_MAX + 32];
    if (path[0] != '/' && !strchr(path, ':')) {
        snprintf(full, sizeof(full), "%s/%s", storage_root(), path);
        path = full;
    } else {
        const char *in = strstr(path, "/dsfl/");
        FILE *f = in ? NULL : fopen(path, "rb");
        if (f) fclose(f);
        else if (in) {
            snprintf(full, sizeof(full), "%s/%s", storage_root(), in + 6);
            f = fopen(full, "rb");
            if (f) {
                fclose(f);
                path = full;
            }
        }
    }
    Slot *s = &s_slot[ch];
    uint32_t need = 0, rate = 0;
    WavResult r = wav_probe(path, &need, &rate);
    if (r != WAV_OK) {
        snprintf(err, errLen, "%s", wav_error_str(r));
        return 0;
    }

    uint32_t freed = s->owned ? s->bytes : 0;
    uint32_t avail = s_budget - (s_used - freed);
    uint32_t limit = avail < s_perSampleMax ? avail : s_perSampleMax;
    if (need > limit) {
        snprintf(err, errLen, "%luK > %luK max", (unsigned long)(need / 1024), (unsigned long)(limit / 1024));
        return 0;
    }
    app_lock();
    mixer_set_sample(&s_mix, ch, NULL, 0, 0);
    mixer_set_zones(&s_mix, ch, NULL, 0);
    app_unlock();
    if (s->owned && s->data) {
        free(s->data);
        s_used -= s->bytes;
        s->data = NULL;
        s->owned = 0;
    }

    WavSample w;
    r = wav_load(path, limit, &w);
    if (r != WAV_OK) {
        snprintf(err, errLen, "%s", wav_error_str(r));
        audio_use_builtin(ch);
        return 0;
    }
    memset(s, 0, sizeof(*s));
    s->srcFrames = w.frames;
    if (s_budget - s_used >= w.frames / 16 + 64) w.data = resample_to_mix(w.data, &w.frames, &w.rate, &w.bytes);
    s->data = w.data;
    s->bytes = w.bytes;
    s->frames = w.frames;
    s->rate = w.rate;
    s->owned = 1;
    snprintf(s->label, sizeof(s->label), "%.39s", base_name(path));
    s_used += w.bytes;
    make_wave(s);
    attach(ch);
    if (s_proj->ch[ch].type == CH_SLICER) audio_slicer_refresh(ch);
    return 1;
}

int audio_preview_file(const char *path, char *err, int errLen)
{
    app_lock();
    mixer_set_sample(&s_mix, MIX_PREVIEW, NULL, 0, 0);
    app_unlock();
    if (s_prev.data) { free(s_prev.data); }
    memset(&s_prev, 0, sizeof(s_prev));
    WavSample w;
    WavResult r = wav_load(path, PREVIEW_MAX, &w);
    if (r != WAV_OK) {
        snprintf(err, errLen, "%s", r == WAV_ERR_TOO_BIG ? "Too big to preview" : wav_error_str(r));
        return 0;
    }
    s_prev.data = w.data;
    s_prev.bytes = w.bytes;
    s_prev.frames = w.frames;
    s_prev.rate = w.rate;
    make_wave(&s_prev);
    app_lock();
    mixer_set_sample(&s_mix, MIX_PREVIEW, s_prev.data, s_prev.frames, s_prev.rate);
    app_unlock();
    mixer_preview(&s_mix, MIX_PREVIEW, 0);
    return 1;
}

void audio_preview_mem(const int16_t *d, uint32_t frames, uint32_t rate)
{
    app_lock();
    mixer_set_sample(&s_mix, MIX_PREVIEW, d, frames, rate);
    app_unlock();
    if (d) mixer_preview(&s_mix, MIX_PREVIEW, 0);
}

void audio_preview_stop(void)
{
    app_lock();
    mixer_set_sample(&s_mix, MIX_PREVIEW, NULL, 0, 0);
    app_unlock();
    if (s_prev.data) free(s_prev.data);
    memset(&s_prev, 0, sizeof(s_prev));
}

int audio_bounce(
        int ch, const char *path, const int *pats, int npats, uint32_t *segStart, int (*cb)(int, void *), void *user, char *err, int errLen)
{
    int16_t *d = NULL;
    uint32_t n = bounce_render(s_proj, &s_mix, ch, pats, npats, &d, segStart, cb, user, err, errLen);
    if (!n) return 0;
    int ok = wav_write_mono16(path, d, n, s_rate);
    free(d);
    if (!ok) snprintf(err, errLen, "Write failed (SD full?)");
    return ok;
}

int audio_export_proj(const Project *src, int solo, const char *path, int (*cb)(int, void *), void *user, char *err, int errLen)
{
    Project *p = (Project *)malloc(sizeof(Project));
    if (!p) {
        snprintf(err, errLen, "Out of memory");
        return 0;
    }
    *p = *src;
    if (solo >= 0) {
        for (int i = 0; i < DSFL_CHANNELS; i++) p->ch[i].solo = (uint8_t)(i == solo);
        p->ch[solo].mute = 0;
    }
    engine_rebuild_cache(p);
    int ok = export_wav(p, &s_mix, path, engine_song_bars(p) > 0, cb, user, err, errLen);
    free(p);
    return ok;
}

int audio_export_with(const Project *p, const char *path, int songMode, int (*cb)(int, void *), void *user, char *err, int errLen)
{
    return export_wav(p, &s_mix, path, songMode, cb, user, err, errLen);
}

int audio_export(const char *path, int songMode, int (*cb)(int, void *), void *user, char *err, int errLen)
{
    return export_wav(s_proj, &s_mix, path, songMode, cb, user, err, errLen);
}
