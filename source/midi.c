#include "midi.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t on, off;
    uint8_t ch, key, vel, hit;
} Ev;

typedef struct {
    Ev *ev;
    int n, cap, oom;
    const Transport *t;
} Rec;

static void add(Rec *r, int ch, int key, int vel, uint32_t off, int hit)
{
    if (r->oom) return;
    if (r->n == r->cap) {
        int nc = r->cap ? r->cap * 2 : 256;
        Ev *e = (Ev *)realloc(r->ev, (size_t)nc * sizeof(Ev));
        if (!e) {
            r->oom = 1;
            return;
        }
        r->ev = e;
        r->cap = nc;
    }
    if (key < 0) key = 0;
    if (key > 127) key = 127;
    Ev *e = &r->ev[r->n++];
    e->on = r->t->abs;
    e->off = off;
    e->ch = (uint8_t)ch;
    e->key = (uint8_t)key;
    e->vel = (uint8_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel);
    e->hit = (uint8_t)hit;
}

static void on_hit(void *u, int ch, int vel, int semis)
{
    Rec *r = (Rec *)u;
    add(r, ch, DSFL_ROOT_KEY + semis, vel, 0, 1);
}
static void on_note(void *u, int ch, int vel, int semis, uint32_t off)
{
    Rec *r = (Rec *)u;
    add(r, ch, DSFL_ROOT_KEY + semis, vel, off, 0);
}
static void on_slide(void *u, int ch, int semis, uint32_t ticks, uint32_t off)
{
    (void)ticks;
    Rec *r = (Rec *)u;
    add(r, ch, DSFL_ROOT_KEY + semis, 100, off, 0);
}

int midi_patterns(const Project *p, int *out, int max)
{
    int n = 0;
    for (int pi = 0; pi < DSFL_PATTERNS && n < max; pi++) {
        int any = 0;
        for (int c = 0; c < p->numChannels && !any; c++)
            for (int s = 0; s < p->pat[pi].lenSteps && !any; s++)
                if (p->pat[pi].steps[c][s].on) any = 1;
        for (int i = 0; i < p->noteCount && !any; i++)
            if (p->notes[i].pat == pi && p->notes[i].ch < p->numChannels) any = 1;
        if (any) out[n++] = pi;
    }
    return n;
}

typedef struct {
    uint8_t *b;
    uint32_t n, cap;
    int oom;
} Buf;

static void put(Buf *w, const void *d, uint32_t n)
{
    if (w->oom) return;
    if (w->n + n > w->cap) {
        uint32_t nc = w->cap ? w->cap * 2 : 4096;
        while (nc < w->n + n) nc *= 2;
        uint8_t *b = (uint8_t *)realloc(w->b, nc);
        if (!b) {
            w->oom = 1;
            return;
        }
        w->b = b;
        w->cap = nc;
    }
    memcpy(w->b + w->n, d, n);
    w->n += n;
}
static void put8(Buf *w, int v)
{
    uint8_t b = (uint8_t)v;
    put(w, &b, 1);
}
static void put32be(Buf *w, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    put(w, b, 4);
}
static void vlq(Buf *w, uint32_t v)
{
    uint8_t b[5];
    int n = 0;
    b[n++] = (uint8_t)(v & 0x7F);
    while (v >>= 7) b[n++] = (uint8_t)(0x80 | (v & 0x7F));
    while (n) put8(w, b[--n]);
}
static void meta_text(Buf *w, int type, const char *s)
{
    uint32_t l = (uint32_t)strlen(s);
    vlq(w, 0);
    put8(w, 0xFF);
    put8(w, type);
    vlq(w, l);
    put(w, s, l);
}

static uint32_t s_track_len_at;
static void track_begin(Buf *w)
{
    put(w, "MTrk", 4);
    s_track_len_at = w->n;
    put32be(w, 0);
}
static void track_end(Buf *w)
{
    vlq(w, 0);
    put8(w, 0xFF);
    put8(w, 0x2F);
    put8(w, 0);
    if (w->oom) return;
    uint32_t l = w->n - s_track_len_at - 4;
    w->b[s_track_len_at] = (uint8_t)(l >> 24);
    w->b[s_track_len_at + 1] = (uint8_t)(l >> 16);
    w->b[s_track_len_at + 2] = (uint8_t)(l >> 8);
    w->b[s_track_len_at + 3] = (uint8_t)l;
}

typedef struct {
    uint32_t t;
    uint8_t on, key, vel;
} Msg;
static int msg_cmp(const void *a, const void *b)
{
    const Msg *x = (const Msg *)a, *y = (const Msg *)b;
    if (x->t != y->t) return x->t < y->t ? -1 : 1;
    return (int)x->on - (int)y->on;
}

static uint32_t record(const Project *src, int pat, Rec *r, Transport *t, Project **copy)
{
    Project *p = (Project *)malloc(sizeof(Project));
    *copy = p;
    if (!p) return 0;
    *p = *src;
    p->metro = 0;
    p->loopStart = p->loopEnd = 0;
    uint32_t total;
    int song = pat < 0 && engine_song_bars(p) > 0;
    if (song) {
        p->songMode = 1;
        total = (uint32_t)engine_song_bars(p) * DSFL_TICKS_PER_BAR;
    } else {
        if (pat >= 0 && pat < DSFL_PATTERNS) p->curPat = (uint8_t)pat;
        p->songMode = 0;
        total = (uint32_t)(p->pat[p->curPat].lenSteps ? p->pat[p->curPat].lenSteps : 16) * DSFL_TICKS_PER_STEP;
    }
    engine_rebuild_cache(p);
    memset(t, 0, sizeof(*t));
    transport_start(t);
    r->t = t;
    SeqOut out = { on_hit, on_note, on_slide, r, NULL, NULL };
    for (uint32_t i = 0; i < total; i++) transport_tick(t, p, &out);
    return r->oom ? 0 : total;
}

int midi_active(const Project *p, uint8_t used[DSFL_CHANNELS])
{
    memset(used, 0, DSFL_CHANNELS);
    Rec r = { NULL, 0, 0, 0, NULL };
    static Transport t;
    Project *cp;
    record(p, -1, &r, &t, &cp);
    int n = 0;
    for (int i = 0; i < r.n; i++)
        if (r.ev[i].ch < DSFL_CHANNELS && !used[r.ev[i].ch]) {
            used[r.ev[i].ch] = 1;
            n++;
        }
    if (cp && cp->songMode)
        for (int i = 0; i < DSFL_MAX_CLIPS; i++)
            if (cp->clips[i].used && (cp->clips[i].flags & CLIP_AUDIO) && cp->clips[i].pat < DSFL_CHANNELS && !used[cp->clips[i].pat]) {
                used[cp->clips[i].pat] = 1;
                n++;
            }
    free(r.ev);
    free(cp);
    return n;
}

uint8_t *midi_export(const Project *src, int pat, uint32_t *len)
{
    *len = 0;
    Rec r = { NULL, 0, 0, 0, NULL };
    static Transport t;
    Project *p;
    uint32_t total = record(src, pat, &r, &t, &p);
    if (!total) {
        free(r.ev);
        free(p);
        return NULL;
    }

    for (int i = 0; i < r.n; i++) {
        Ev *e = &r.ev[i];
        if (!e->hit) {
            if (e->off <= e->on) e->off = e->on + 1;
            if (e->off > total) e->off = total;
            continue;
        }
        uint32_t end = e->on + DSFL_TICKS_PER_STEP;
        for (int j = i + 1; j < r.n; j++)
            if (r.ev[j].ch == e->ch && r.ev[j].on > e->on) {
                if (r.ev[j].on < end) end = r.ev[j].on;
                break;
            }
        e->off = end > total ? total : end;
        if (e->off <= e->on) e->off = e->on + 1;
    }

    Buf w = { NULL, 0, 0, 0 };
    int used[DSFL_CHANNELS] = { 0 }, ntr = 0;
    for (int i = 0; i < r.n; i++)
        if (r.ev[i].ch < DSFL_CHANNELS && !used[r.ev[i].ch]) {
            used[r.ev[i].ch] = 1;
            ntr++;
        }
    put(&w, "MThd", 4);
    put32be(&w, 6);
    put8(&w, 0);
    put8(&w, 1);
    put8(&w, 0);
    put8(&w, ntr + 1);
    put8(&w, 0);
    put8(&w, DSFL_TICKS_PER_STEP * 4);

    track_begin(&w);
    meta_text(&w, 0x03, p->name[0] ? p->name : "DS-FL beat");
    uint32_t us = 60000000u / (uint32_t)(p->bpm ? p->bpm : 140);
    vlq(&w, 0);
    put8(&w, 0xFF);
    put8(&w, 0x51);
    put8(&w, 3);
    put8(&w, (int)(us >> 16));
    put8(&w, (int)(us >> 8));
    put8(&w, (int)us);
    vlq(&w, 0);
    put8(&w, 0xFF);
    put8(&w, 0x58);
    put8(&w, 4);
    put8(&w, 4);
    put8(&w, 2);
    put8(&w, 24);
    put8(&w, 8);
    track_end(&w);

    Msg *m = (Msg *)malloc((size_t)(r.n * 2 + 1) * sizeof(Msg));
    if (!m) w.oom = 1;
    int midiCh = 0;
    for (int c = 0; c < DSFL_CHANNELS && !w.oom; c++) {
        if (!used[c]) continue;
        int nm = 0;
        for (int i = 0; i < r.n; i++) {
            if (r.ev[i].ch != c) continue;
            m[nm].t = r.ev[i].on;
            m[nm].on = 1;
            m[nm].key = r.ev[i].key;
            m[nm].vel = r.ev[i].vel;
            nm++;
            m[nm].t = r.ev[i].off;
            m[nm].on = 0;
            m[nm].key = r.ev[i].key;
            m[nm].vel = 0;
            nm++;
        }
        qsort(m, (size_t)nm, sizeof(Msg), msg_cmp);
        int mc = midiCh == 9 ? ++midiCh : midiCh;
        midiCh = (mc + 1) % 16;
        track_begin(&w);
        meta_text(&w, 0x03, p->ch[c].name[0] ? p->ch[c].name : "Channel");
        uint32_t last = 0;
        int depth[128] = { 0 };
        for (int i = 0; i < nm; i++) {
            if (!m[i].on && --depth[m[i].key] > 0) continue;
            if (m[i].on && depth[m[i].key]++ > 0) {
                vlq(&w, m[i].t - last);
                last = m[i].t;
                put8(&w, 0x80 | mc);
                put8(&w, m[i].key);
                put8(&w, 0);
            }
            vlq(&w, m[i].t - last);
            last = m[i].t;
            put8(&w, (m[i].on ? 0x90 : 0x80) | mc);
            put8(&w, m[i].key);
            put8(&w, m[i].on ? m[i].vel : 0);
        }
        track_end(&w);
    }
    free(m);
    free(r.ev);
    free(p);
    if (w.oom || !ntr) {
        free(w.b);
        return NULL;
    }
    *len = w.n;
    return w.b;
}
