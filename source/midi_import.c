#include "midi_import.h"
#include "storage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>

enum { MX_DRUMS = 1, MX_BASS = 2, MX_KEYS = 3, MX_LEAD = 4, MX_PAD = 5 };
enum { S_KICK = 1, S_808, S_SNARE, S_CLAP, S_HAT, S_OHAT, S_PERC, S_CRASH };
enum { K_DRUM, K_808, K_BANK };
enum { G_MUSIC, G_BEAT };

#define MAX_PARTS 48
#define MAX_NOTES 16384
#define MAX_FILE (512 * 1024)

typedef struct {
    uint32_t start, len;
    uint8_t key, vel, chan, pad;
} MNote;
typedef struct {
    char name[40];
    int track, chan, program;
    int kind, role;
    int first, count;
    int ch;
} Part;

static MNote *s_pool;
static int s_poolN;
static Part s_part[MAX_PARTS];
static int s_nPart;
static Project *s_p;

static uint32_t vlq(const uint8_t *d, uint32_t *i, uint32_t end)
{
    uint32_t v = 0;
    uint8_t b;
    int k = 0;
    do {
        if (*i >= end) return v;
        b = d[(*i)++];
        v = (v << 7) | (b & 127);
    } while ((b & 128) && ++k < 4);
    return v;
}

static int lower_has(const char *s, const char *w)
{
    char t[48];
    int i = 0;
    for (; s[i] && i < 47; i++) t[i] = (char)tolower((unsigned char)s[i]);
    t[i] = 0;
    return strstr(t, w) != NULL;
}

static void read_track(const uint8_t *d, uint32_t j, uint32_t end, int tr, int *tempo, char *trName)
{
    int prog[16];
    for (int c = 0; c < 16; c++) prog[c] = -1;
    static uint32_t onAt[16][128];
    static uint8_t onVel[16][128];
    memset(onVel, 0, sizeof(onVel));
    uint32_t tick = 0;
    uint8_t run = 0;
    int first = s_poolN;
    trName[0] = 0;
    while (j < end) {
        tick += vlq(d, &j, end);
        if (j >= end) break;
        uint8_t st = d[j];
        if (st == 0xFF) {
            if (end - j < 2) break;
            uint8_t ty = d[j + 1];
            j += 2;
            uint32_t l = vlq(d, &j, end);
            if (l > end - j) break;
            if ((ty == 3 || (ty == 4 && !trName[0])) && l) snprintf(trName, 40, "%.*s", (int)(l < 39 ? l : 39), (const char *)d + j);
            if (ty == 0x51 && l >= 3 && !*tempo) *tempo = (int)(60000000u / (uint32_t)(d[j] << 16 | d[j + 1] << 8 | d[j + 2] | 1));
            j += l;
            continue;
        }
        if (st == 0xF0 || st == 0xF7) {
            j++;
            uint32_t l = vlq(d, &j, end);
            if (l > end - j) break;
            j += l;
            continue;
        }
        if (st & 0x80) {
            run = st;
            j++;
        }
        if (!(run & 0x80)) break;
        int typ = run & 0xF0, c = run & 15, two = typ != 0xC0 && typ != 0xD0;
        if (end - j < (two ? 2u : 1u)) break;
        uint8_t a = d[j] & 127, b = two ? d[j + 1] & 127 : 0;
        j += two ? 2 : 1;
        if (typ == 0xC0) {
            if (prog[c] < 0) prog[c] = a;
            continue;
        }
        int isOn = typ == 0x90 && b, isOff = typ == 0x80 || (typ == 0x90 && !b);
        if (!isOn && !isOff) continue;
        if (onVel[c][a] && s_poolN < MAX_NOTES) s_pool[s_poolN++] = (MNote){ onAt[c][a], tick - onAt[c][a], a, onVel[c][a], (uint8_t)c, 0 };
        onVel[c][a] = 0;
        if (isOn) {
            onAt[c][a] = tick;
            onVel[c][a] = b;
        }
    }
    int n = s_poolN - first;
    if (n <= 0) return;
    MNote *tmp = (MNote *)malloc(sizeof(MNote) * (size_t)n);
    if (!tmp) {
        s_poolN = first;
        return;
    }
    int w = 0;
    for (int c = 0; c < 16; c++) {
        int st = w;
        for (int k = 0; k < n; k++)
            if (s_pool[first + k].chan == c) tmp[w++] = s_pool[first + k];
        if (w == st || s_nPart >= MAX_PARTS) continue;
        Part *p = &s_part[s_nPart++];
        memset(p, 0, sizeof(*p));
        p->track = tr;
        p->chan = c;
        p->program = prog[c];
        p->first = first + st;
        p->count = w - st;
        p->ch = -1;
    }
    memcpy(s_pool + first, tmp, sizeof(MNote) * (size_t)w);
    free(tmp);
}

static int kit_file(const char *kit, int num, char *file, int len)
{
    char p[DSFL_PATH_MAX + 32], line[200];
    snprintf(p, sizeof(p), "%s/kits/%s/kit.txt", storage_root(), kit);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    int k = 0;
    file[0] = 0;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || !strchr(line, '|')) continue;
        if (++k != num) continue;
        char *bar = strchr(line, '|');
        *bar = 0;
        if ((int)strlen(line) < len) strcpy(file, line);
        break;
    }
    fclose(f);
    return file[0] != 0;
}

static void first_kit(char *kit, int len)
{
    char dir[DSFL_PATH_MAX], f[96];
    kit[0] = 0;
    snprintf(dir, sizeof(dir), "%s/kits", storage_root());
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.' || strlen(de->d_name) >= (size_t)len) continue;
        if (kit[0] && strcmp(de->d_name, kit) >= 0) continue;
        if (kit_file(de->d_name, 1, f, sizeof(f))) snprintf(kit, len, "%s", de->d_name);
    }
    closedir(d);
}

static int bank_find(const char *bank, int index, const char *folder, char *outFolder, int outLen, unsigned env[5])
{
    char p[DSFL_PATH_MAX + 32], line[200];
    snprintf(p, sizeof(p), "%s/rompler/%s/bank.txt", storage_root(), bank);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    int k = 0, found = -1;
    while (fgets(line, sizeof(line), f)) {
        char fo[64], g[16];
        unsigned e[5];
        if (line[0] == '#' || sscanf(line, "%63[^|]|%15[^|]|%u|%u|%u|%u|%u", fo, g, &e[0], &e[1], &e[2], &e[3], &e[4]) != 7) continue;
        if ((folder && !strcmp(fo, folder)) || (!folder && k == index)) {
            found = k;
            memcpy(env, e, sizeof(e));
            snprintf(outFolder, outLen, "%s", fo);
            break;
        }
        k++;
    }
    fclose(f);
    return found;
}

static Channel *new_ch(const char *name, int vol, int pan, int mix)
{
    if (s_p->numChannels >= DSFL_CHANNELS) return NULL;
    int i = s_p->numChannels++;
    Channel *c = &s_p->ch[i];
    engine_init_channel(c, i);
    c->kit = KIT_NONE;
    c->vol = (uint8_t)vol;
    c->pan = (int8_t)pan;
    c->mixTrack = (uint8_t)mix;
    snprintf(c->name, DSFL_NAME_MAX, "%s", name);
    return c;
}

static int ch_kit(const char *kit, int num, const char *name, int vol, int mix, int mono)
{
    static const uint8_t builtin[] = { KIT_NONE, KIT_KICK, KIT_808, KIT_SNARE, KIT_CLAP, KIT_HAT, KIT_HAT, KIT_PERC, KIT_PERC };
    char file[96];
    int own = kit[0] && kit_file(kit, num, file, sizeof(file));
    if (!own && kit[0]) return -1;
    Channel *c = new_ch(name, vol, 0, mix);
    if (!c) return -1;
    c->type = CH_SAMPLER;
    if (own) snprintf(c->samplePath, sizeof(c->samplePath), "kits/%s/%s", kit, file);
    else engine_set_kit_defaults(c, builtin[num]);
    if (mono) c->flags |= CH_FLAG_MONO;
    return (int)(c - s_p->ch);
}

static int ch_bank(const char *bank, int index, const char *folder, const char *name, int vol, int mix)
{
    char fo[64];
    unsigned v[5];
    int idx = bank_find(bank, index, folder, fo, sizeof(fo), v);
    if (idx < 0) return -1;
    Channel *c = new_ch(name, vol, 0, mix);
    if (!c) return -1;
    c->type = CH_ROMPLER;
    c->preset = (uint8_t)idx;
    snprintf(c->samplePath, sizeof(c->samplePath), "%s/%s", bank, fo);
    memset(c->prm, 0, SP_COUNT);
    c->prm[SP_ATK] = (uint8_t)v[0];
    c->prm[SP_DEC] = (uint8_t)v[1];
    c->prm[SP_SUS] = (uint8_t)v[2];
    c->prm[SP_REL] = (uint8_t)v[3];
    c->prm[SP_CUT] = (uint8_t)v[4];
    return (int)(c - s_p->ch);
}

static int drum_role(int key)
{
    switch (key) {
    case 35:
    case 36: return S_KICK;
    case 38:
    case 40: return S_SNARE;
    case 39: return S_CLAP;
    case 42:
    case 44:
    case 51:
    case 53:
    case 59: return S_HAT;
    case 46: return S_OHAT;
    case 49:
    case 52:
    case 55:
    case 57: return S_CRASH;
    default: return S_PERC;
    }
}

static int name_role(const char *n)
{
    if (lower_has(n, "kick") || lower_has(n, "bd")) return S_KICK;
    if (lower_has(n, "snare") || lower_has(n, "snr")) return S_SNARE;
    if (lower_has(n, "clap")) return S_CLAP;
    if (lower_has(n, "open")) return S_OHAT;
    if (lower_has(n, "hat") || lower_has(n, "hh")) return S_HAT;
    if (lower_has(n, "crash") || lower_has(n, "cymbal") || lower_has(n, "ride")) return S_CRASH;
    if (lower_has(n, "perc") || lower_has(n, "rim") || lower_has(n, "tom") || lower_has(n, "shaker")) return S_PERC;
    return 0;
}

static int name_program(const char *n)
{
    static const struct {
        const char *w;
        int prog;
    } k[] = {
        { "rhodes", 4 },
        { "electric p", 4 },
        { "ep", 4 },
        { "organ", 16 },
        { "guitar", 24 },
        { "gtr", 24 },
        { "bass", 38 },
        { "string", 48 },
        { "violin", 40 },
        { "cello", 42 },
        { "choir", 52 },
        { "vox", 54 },
        { "voice", 54 },
        { "brass", 61 },
        { "trumpet", 56 },
        { "horn", 60 },
        { "sax", 65 },
        { "flute", 73 },
        { "whistle", 78 },
        { "pad", 89 },
        { "bell", 14 },
        { "vibe", 11 },
        { "marimba", 12 },
        { "xylo", 13 },
        { "kalimba", 108 },
        { "harp", 46 },
        { "pluck", 45 },
        { "pizz", 45 },
        { "lead", 81 },
        { "saw", 81 },
        { "square", 80 },
        { "synth", 81 },
        { "music box", 10 },
        { "celesta", 8 },
        { "harpsi", 6 },
        { "piano", 0 },
        { "keys", 4 },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++)
        if (lower_has(n, k[i].w)) return k[i].prog;
    return 0;
}

static int mix_for_program(int pr)
{
    if (pr >= 32 && pr < 40) return MX_BASS;
    if ((pr >= 48 && pr < 56) || (pr >= 88 && pr < 96)) return MX_PAD;
    if (pr >= 80 && pr < 88) return MX_LEAD;
    return MX_KEYS;
}

static int same_pattern(int a, int b, const int *chans, int nch)
{
    const Project *p = s_p;
    for (int k = 0; k < nch; k++)
        if (memcmp(p->pat[a].steps[chans[k]], p->pat[b].steps[chans[k]], sizeof(p->pat[a].steps[0]))) return 0;
    int na = 0, nb = 0;
    for (int i = 0; i < p->noteCount; i++) {
        na += p->notes[i].pat == a;
        nb += p->notes[i].pat == b;
    }
    if (na != nb) return 0;
    for (int i = 0; i < p->noteCount; i++) {
        const Note *x = &p->notes[i];
        if (x->pat != a) continue;
        int found = 0;
        for (int j = 0; j < p->noteCount && !found; j++) {
            const Note *y = &p->notes[j];
            found = y->pat == b && y->ch == x->ch && y->start == x->start && y->len == x->len && y->key == x->key && y->vel == x->vel;
        }
        if (!found) return 0;
    }
    return 1;
}

static void drop_pattern(int pat)
{
    for (int i = s_p->noteCount - 1; i >= 0; i--)
        if (s_p->notes[i].pat == pat) engine_note_remove(s_p, i);
    engine_init_pattern(&s_p->pat[pat], pat);
}

static int s_noteFull, s_fullBlk;
static void add_note(int pat, int ch, uint32_t st, uint32_t ln, int key, int vel)
{
    const uint32_t patTicks = DSFL_TICKS_PER_BAR * 4;
    if (st >= patTicks) return;
    if (ln < DSFL_TICKS_PER_STEP / 4) ln = DSFL_TICKS_PER_STEP / 4;
    if (st + ln > patTicks) ln = patTicks - st;
    Note n;
    memset(&n, 0, sizeof(n));
    n.start = (uint16_t)st;
    n.len = (uint16_t)ln;
    n.key = (uint8_t)(key < 0 ? 0 : key > 127 ? 127 : key);
    n.vel = (uint8_t)(vel < 1 ? 1 : vel);
    n.ch = (uint8_t)ch;
    n.pat = (uint8_t)pat;
    if (engine_note_add(s_p, &n) < 0) s_noteFull = 1;
}

static void add_chord(int pat, int ch, MNote *c, int n, uint32_t b0, int ppq, int shift)
{
    int keep[32], nk = 0;
    for (int i = 0; i < n && nk < 32; i++) keep[nk++] = i;
    while (nk > 4) {
        int drop = -1;
        for (int a = 0; a < nk && drop < 0; a++)
            for (int b = 0; b < nk; b++)
                if (a != b && c[keep[b]].key > c[keep[a]].key && (c[keep[b]].key - c[keep[a]].key) % 12 == 0) {
                    drop = a;
                    break;
                }
        if (drop < 0) {
            drop = 0;
            for (int a = 1; a < nk; a++)
                if (c[keep[a]].key < c[keep[drop]].key) drop = a;
        }
        keep[drop] = keep[--nk];
    }
    for (int i = 0; i < nk; i++) {
        const MNote *x = &c[keep[i]];
        add_note(pat, ch, (uint32_t)((uint64_t)(x->start - b0) * 96 / (uint32_t)ppq), (uint32_t)((uint64_t)x->len * 96 / (uint32_t)ppq),
                x->key + shift, x->vel);
    }
}

static int part_group(const Part *p) { return p->kind == K_BANK && s_p->ch[p->ch].mixTrack != MX_BASS ? G_MUSIC : G_BEAT; }

static int cmp_start(const void *a, const void *b)
{
    const MNote *x = (const MNote *)a, *y = (const MNote *)b;
    return x->start < y->start ? -1 : x->start > y->start ? 1 : (int)x->key - (int)y->key;
}

static void fill_block(int pat, int g, uint32_t b0, int ppq, int oneGroup)
{
    const uint32_t b1 = b0 + (uint32_t)ppq * 16, s16 = (uint32_t)ppq / 4;
    static MNote blk[2048];
    for (int i = 0; i < s_nPart; i++) {
        Part *pa = &s_part[i];
        if (pa->ch < 0 || (!oneGroup && part_group(pa) != g)) continue;
        MNote *n = s_pool + pa->first;
        if (pa->kind == K_DRUM) {
            for (int k = 0; k < pa->count; k++) {
                if (n[k].start < b0 || n[k].start >= b1) continue;
                int s = (int)((n[k].start - b0 + s16 / 2) / (s16 ? s16 : 1));
                if (s >= DSFL_MAX_STEPS) continue;
                Step *st = &s_p->pat[pat].steps[pa->ch][s];
                if (st->on) {
                    if (st->on < 4) st->on++;
                    if (n[k].vel > st->vel) st->vel = n[k].vel;
                } else {
                    st->on = 1;
                    st->vel = n[k].vel;
                }
            }
        } else {
            int nb = 0;
            for (int k = 0; k < pa->count && nb < 2048; k++)
                if (n[k].start >= b0 && n[k].start < b1) blk[nb++] = n[k];
            qsort(blk, (size_t)nb, sizeof(MNote), cmp_start);
            int shift = pa->kind == K_808 ? pa->role : 0;
            for (int a = 0; a < nb;) {
                int b = a + 1;
                while (b < nb && blk[b].start == blk[a].start) b++;
                add_chord(pat, pa->ch, blk + a, b - a, b0, ppq, shift);
                a = b;
            }
        }
    }
}

static int build(int nBlk, int ppq, int oneGroup)
{
    Project *p = s_p;
    for (int i = 0; i < DSFL_PATTERNS; i++) engine_init_pattern(&p->pat[i], i);
    p->noteCount = 0;
    memset(p->clips, 0, sizeof(p->clips));
    int patOf[2][16], next = 0, groups = oneGroup ? 1 : 2;
    int chans[2][DSFL_CHANNELS], nch[2] = { 0, 0 };
    for (int i = 0; i < s_nPart; i++) {
        if (s_part[i].ch < 0) continue;
        int g = oneGroup ? 0 : part_group(&s_part[i]), dup = 0;
        for (int k = 0; k < nch[g]; k++) dup |= chans[g][k] == s_part[i].ch;
        if (!dup) chans[g][nch[g]++] = s_part[i].ch;
    }
    for (int g = 0; g < groups; g++)
        for (int k = 0; k < nBlk; k++) {
            patOf[g][k] = -1;
            if (!nch[g]) continue;
            if (next >= DSFL_PATTERNS) return 0;
            int pat = next++;
            Pattern *pt = &p->pat[pat];
            snprintf(pt->name, sizeof(pt->name), "%s %c", oneGroup ? "Part" : g == G_MUSIC ? "Music" : "Beat", 'A' + k);
            pt->lenSteps = DSFL_MAX_STEPS;
            fill_block(pat, g, (uint32_t)k * (uint32_t)ppq * 16, ppq, oneGroup);
            if (s_noteFull && s_fullBlk < 0) s_fullBlk = k;
            int empty = 1;
            for (int c = 0; c < nch[g] && empty; c++)
                for (int s = 0; s < DSFL_MAX_STEPS && empty; s++) empty = !pt->steps[chans[g][c]][s].on;
            for (int i = 0; i < p->noteCount && empty; i++) empty = p->notes[i].pat != pat;
            if (empty) {
                engine_init_pattern(pt, pat);
                next--;
                continue;
            }
            for (int q = 0; q < pat; q++)
                if (!strncmp(p->pat[q].name, pt->name, 4) && same_pattern(pat, q, chans[g], nch[g])) {
                    drop_pattern(pat);
                    next--;
                    pat = q;
                    break;
                }
            patOf[g][k] = pat;
        }
    for (int g = 0; g < groups; g++)
        for (int k = 0; k < nBlk; k++)
            if (patOf[g][k] >= 0) engine_clip_add(p, g, k * 4, patOf[g][k]);
    p->curPat = 0;
    return 1;
}

int midi_import(Project *p, const char *path, const char *kitHint, char *msg, int msgLen)
{
    msg[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(msg, msgLen, "Can't open the MIDI file");
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 22 || sz > MAX_FILE) {
        fclose(f);
        snprintf(msg, msgLen, sz > MAX_FILE ? "MIDI file too big (512 KB max)" : "Not a MIDI file");
        return 0;
    }
    uint8_t *d = (uint8_t *)malloc((size_t)sz);
    s_pool = (MNote *)malloc(sizeof(MNote) * MAX_NOTES);
    if (!d || !s_pool) {
        free(d);
        free(s_pool);
        fclose(f);
        snprintf(msg, msgLen, "Not enough memory");
        return 0;
    }
    int okRead = fread(d, 1, (size_t)sz, f) == (size_t)sz;
    fclose(f);
    if (!okRead || memcmp(d, "MThd", 4)) {
        free(d);
        free(s_pool);
        snprintf(msg, msgLen, "Not a MIDI file");
        return 0;
    }
    int ntr = d[10] << 8 | d[11], ppq = d[12] << 8 | d[13];
    if (ppq & 0x8000 || ppq < 24) {
        free(d);
        free(s_pool);
        snprintf(msg, msgLen, "MIDI timing not supported");
        return 0;
    }

    s_poolN = 0;
    s_nPart = 0;
    s_p = p;
    s_noteFull = 0;
    int tempo = 0;
    uint32_t fsz = (uint32_t)sz, hl = (uint32_t)d[4] << 24 | d[5] << 16 | d[6] << 8 | d[7];
    uint32_t i = hl > fsz - 8 ? fsz : 8 + hl;
    char trName[40];
    for (int t = 0; t < ntr && i <= fsz - 8; t++) {
        uint32_t len = (uint32_t)d[i + 4] << 24 | d[i + 5] << 16 | d[i + 6] << 8 | d[i + 7];
        uint32_t j = i + 8, end = len > fsz - j ? fsz : j + len;
        int before = s_nPart;
        if (!memcmp(d + i, "MTrk", 4)) read_track(d, j, end, t, &tempo, trName);
        for (int k = before; k < s_nPart; k++) snprintf(s_part[k].name, sizeof(s_part[k].name), "%s", trName);
        i = end;
    }
    free(d);
    if (!s_nPart) {
        free(s_pool);
        snprintf(msg, msgLen, "No notes in that MIDI file");
        return 0;
    }

    int bpm = tempo ? tempo : 120;
    if (bpm > DSFL_BPM_MAX) {
        bpm = (bpm + 1) / 2;
        ppq *= 2;
    }
    if (bpm < DSFL_BPM_MIN) {
        bpm *= 2;
        ppq /= 2;
        if (ppq < 4) ppq = 4;
    }

    char kit[40];
    kit[0] = 0;
    if (kitHint && kitHint[0]) {
        char fl[96];
        if (kit_file(kitHint, 1, fl, sizeof(fl))) snprintf(kit, sizeof(kit), "%s", kitHint);
    }
    if (!kit[0]) first_kit(kit, sizeof(kit));
    engine_default_project(p);
    p->noteCount = 0;
    for (int k = 0; k < DSFL_CHANNELS; k++) {
        engine_init_channel(&p->ch[k], k);
        p->ch[k].used = 0;
    }
    p->numChannels = 0;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(p->name, sizeof(p->name), "%.*s", (int)(strcspn(base, ".") < 15 ? strcspn(base, ".") : 15), base);
    p->bpm = (uint16_t)engine_clamp_bpm(bpm);
    p->swing = 0;
    p->songMode = 1;
    static const char *mx[] = { "Master", "Drums", "Bass", "Keys", "Lead", "Pad", "Ins 6", "Ins 7", "Ins 8" };
    for (int m = 0; m <= DSFL_MIX_INSERTS; m++) {
        memset(&p->mix[m], 0, sizeof(p->mix[m]));
        snprintf(p->mix[m].name, DSFL_NAME_MAX, "%s", mx[m]);
        p->mix[m].vol = 100;
    }
    p->mix[MX_KEYS].rev = 30;
    p->mix[MX_LEAD].rev = 35;
    p->mix[MX_LEAD].send = 18;
    p->mix[MX_PAD].rev = 50;
    p->mix[MX_PAD].vol = 84;

    uint32_t endTick = 0;
    for (int k = 0; k < s_nPart; k++) {
        Part *pa = &s_part[k];
        MNote *n = s_pool + pa->first;
        for (int q = 0; q < pa->count; q++)
            if (n[q].start + n[q].len > endTick) endTick = n[q].start + n[q].len;
        int role = name_role(pa->name);
        if (pa->chan == 9 || role) {
            pa->kind = K_DRUM;
            pa->role = role;
        } else if (lower_has(pa->name, "808")) pa->kind = K_808;
        else pa->kind = K_BANK;
    }
    int nOrig = s_nPart;
    for (int k = 0; k < nOrig; k++) {
        Part *pa = &s_part[k];
        if (pa->kind != K_DRUM || pa->role) continue;
        MNote *n = s_pool + pa->first;
        qsort(n, (size_t)pa->count, sizeof(MNote), cmp_start);
        static MNote tmp[MAX_NOTES / 4];
        int cnt = pa->count < MAX_NOTES / 4 ? pa->count : MAX_NOTES / 4, w = 0, firstRole = 0;
        for (int r = S_KICK; r <= S_CRASH; r++) {
            int st = w;
            for (int q = 0; q < cnt; q++)
                if (drum_role(n[q].key) == r) tmp[w++] = n[q];
            if (w == st) continue;
            if (!firstRole) {
                firstRole = r;
                pa->role = r;
                pa->count = w - st;
                continue;
            }
            if (s_nPart < MAX_PARTS) {
                Part *q = &s_part[s_nPart++];
                *q = *pa;
                q->role = r;
                q->first = pa->first + st;
                q->count = w - st;
            }
        }
        memcpy(n, tmp, sizeof(MNote) * (size_t)w);
        if (!firstRole) pa->count = 0;
    }

    int order[MAX_PARTS];
    for (int k = 0; k < s_nPart; k++) order[k] = k;
    for (int a = 0; a < s_nPart; a++)
        for (int b = a + 1; b < s_nPart; b++) {
            const Part *x = &s_part[order[a]], *y = &s_part[order[b]];
            int kx = x->kind == K_DRUM ? 0 : 1, ky = y->kind == K_DRUM ? 0 : 1;
            if (ky < kx || (ky == kx && y->count > x->count)) {
                int t = order[a];
                order[a] = order[b];
                order[b] = t;
            }
        }
    int dropped = 0, roleCh[S_CRASH + 1];
    for (int r = 0; r <= S_CRASH; r++) roleCh[r] = -1;
    static const char *roleName[] = { "", "Kick", "808", "Snare", "Clap", "Hat", "OpenHat", "Perc", "Crash" };
    static const int roleVol[] = { 0, 104, 100, 92, 92, 74, 64, 62, 54 };
    for (int a = 0; a < s_nPart; a++) {
        Part *pa = &s_part[order[a]];
        pa->ch = -1;
        if (!pa->count) continue;
        if (pa->kind == K_DRUM) {
            if (roleCh[pa->role] < 0)
                roleCh[pa->role] =
                        ch_kit(kit, pa->role, roleName[pa->role], roleVol[pa->role], MX_DRUMS, pa->role == S_HAT || pa->role == S_OHAT);
            pa->ch = roleCh[pa->role];
        } else if (pa->kind == K_808) {
            pa->ch = ch_kit(kit, S_808, "808", 100, MX_BASS, 1);
            MNote *n = s_pool + pa->first;
            long sum = 0;
            for (int q = 0; q < pa->count; q++) sum += n[q].key;
            int mid = (int)(sum / pa->count), sh = 0;
            while (mid + sh < 54) sh += 12;
            while (mid + sh > 66) sh -= 12;
            pa->role = sh;
        } else {
            int pr = pa->program >= 0 ? pa->program : name_program(pa->name);
            char nm[DSFL_NAME_MAX + 4];
            int generic = !pa->name[0] || lower_has(pa->name, "track") || lower_has(pa->name, "untitled");
            if (!generic) snprintf(nm, sizeof(nm), "%s", pa->name);
            else {
                static const char *fam[16] = { "Piano", "Bells", "Organ", "Guitar", "Bass", "Strings", "Choir", "Brass", "Reed", "Flute",
                    "Lead", "Pad", "SynthFX", "World", "Perc", "FX" };
                snprintf(nm, sizeof(nm), "%s", fam[(pr >> 3) & 15]);
            }
            int mix = pa->kind == K_BANK && lower_has(pa->name, "bass") ? MX_BASS : mix_for_program(pr);
            pa->ch = ch_bank("General MIDI", pr, NULL, nm, 84, mix);
            if (pa->ch < 0) pa->ch = ch_bank("General MIDI", 0, NULL, nm, 84, mix);
        }
        if (pa->ch < 0) dropped++;
    }
    if (!p->numChannels) {
        free(s_pool);
        snprintf(msg, msgLen, "No sounds found: run SETUP.bat");
        return 0;
    }

    int bars = (int)((endTick + (uint32_t)ppq * 4 - 1) / ((uint32_t)ppq * 4));
    if (bars < 1) bars = 1;
    int cut = bars > 64;
    if (cut) bars = 64;
    int nBlk = (bars + 3) / 4, noteCut = 0;
    for (int tries = 0; tries < 3; tries++) {
        s_noteFull = 0;
        s_fullBlk = -1;
        if (!build(nBlk, ppq, 0)) {
            s_noteFull = 0;
            s_fullBlk = -1;
            build(nBlk, ppq, 1);
        }
        if (!s_noteFull || nBlk <= 1) break;
        nBlk = s_fullBlk > 0 ? s_fullBlk : nBlk - 1;
        noteCut = 1;
    }
    free(s_pool);
    s_pool = NULL;

    snprintf(msg, msgLen, "Imported %d bars, %d sounds%s", nBlk * 4, p->numChannels,
            noteCut   ? " (the first bars: note limit)"
            : dropped ? " (16 sounds max)"
            : cut     ? " (first 64 bars)"
                      : "");
    return 1;
}
