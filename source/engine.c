#include "engine.h"
#include "automation.h"
#include <string.h>
#include <stdio.h>

#if defined(__arm__) && !defined(DSFL_SIM)
#if __has_include(<nds/ndstypes.h>)
#include <nds/ndstypes.h>
#endif
#pragma GCC target("arm")
#ifdef ITCM_CODE
#define HOT ITCM_CODE
#else
#define HOT
#endif
#else
#define HOT
#endif

static const char *k_names[DSFL_DEFAULT_CHANNELS] = { "Kick", "Clap", "Hat", "Snare", "Perc" };
static const uint8_t k_kitFor[DSFL_DEFAULT_CHANNELS] = { KIT_KICK, KIT_CLAP, KIT_HAT, KIT_SNARE, KIT_PERC };
static const uint8_t k_mixFor[DSFL_DEFAULT_CHANNELS] = { 1, 1, 2, 1, 1 };
static const char *k_mixNames[DSFL_MIX_INSERTS + 1] = { "Master", "Drums", "Hats", "Synth", "Keys", "Audio", "Insert 6", "Insert 7",
    "Insert 8" };

void engine_set_kit_defaults(Channel *c, int kit)
{
    c->kit = (uint8_t)kit;
    c->flags = (kit == KIT_808 || kit == KIT_HAT) ? CH_FLAG_MONO : 0;
}

void engine_init_channel(Channel *c, int i)
{
    memset(c, 0, sizeof(*c));
    if (i < DSFL_DEFAULT_CHANNELS) snprintf(c->name, DSFL_NAME_MAX, "%s", k_names[i]);
    else snprintf(c->name, DSFL_NAME_MAX, "Ch %u", (unsigned)(i + 1) % 100u);
    c->vol = 100;
    c->mixTrack = i < DSFL_DEFAULT_CHANNELS ? k_mixFor[i] : 0;
    c->type = CH_SAMPLER;
    engine_set_kit_defaults(c, i < DSFL_DEFAULT_CHANNELS ? k_kitFor[i] : KIT_NONE);
    c->prm[SP_CUT] = 127;
    c->prm[SP_SUS] = 127;
    c->prm[SP_REL] = 30;
    c->prm[SP_DETUNE] = 64;
    c->prm[SP_OCT2] = 2;
    c->arpRate = 2;
    c->arpOct = 1;
    c->arpGate = 60;
    c->used = 1;
}

void engine_init_pattern(Pattern *pt, int index)
{
    memset(pt, 0, sizeof(*pt));
    snprintf(pt->name, sizeof(pt->name), "Pattern %u", (unsigned)(index + 1) % 100u);
    pt->lenSteps = 16;
    pt->color = (uint8_t)(index % 16);
    for (int c = 0; c < DSFL_CHANNELS; c++)
        for (int s = 0; s < DSFL_MAX_STEPS; s++) pt->steps[c][s].vel = 100;
}

void engine_clear_channel(Project *p, int pat, int ch)
{
    if (pat < 0 || pat >= DSFL_PATTERNS || ch < 0 || ch >= DSFL_CHANNELS) return;
    for (int s = 0; s < DSFL_MAX_STEPS; s++) {
        p->pat[pat].steps[ch][s].on = 0;
        p->pat[pat].steps[ch][s].pitch = 0;
        p->pat[pat].steps[ch][s].vel = 100;
    }
    for (int i = p->noteCount - 1; i >= 0; i--)
        if (p->notes[i].pat == pat && p->notes[i].ch == ch) engine_note_remove(p, i);
}

void engine_rebuild_cache(Project *p)
{
    memset(p->notesIn, 0, sizeof(p->notesIn));
    for (int i = 0; i < p->noteCount; i++) {
        const Note *n = &p->notes[i];
        if (n->pat < DSFL_PATTERNS && n->ch < DSFL_CHANNELS) p->notesIn[n->pat][n->ch]++;
    }
}

void engine_default_project(Project *p)
{
    memset(p, 0, sizeof(*p));
    p->bpm = 140;
    p->swing = 0;
    p->clipThresh = 70;
    p->clipPost = 100;
    p->numChannels = DSFL_DEFAULT_CHANNELS;
    p->delayTime = 1;
    p->delayFb = 40;
    p->revSize = 60;
    p->revDamp = 50;
    for (int i = 0; i < DSFL_CHANNELS; i++) engine_init_channel(&p->ch[i], i);
    p->ch[2].vol = 80;
    p->ch[4].vol = 70;
    p->ch[4].pan = 20;
    for (int i = 0; i < DSFL_PATTERNS; i++) engine_init_pattern(&p->pat[i], i);
    for (int m = 0; m <= DSFL_MIX_INSERTS; m++) {
        snprintf(p->mix[m].name, DSFL_NAME_MAX, "%s", k_mixNames[m]);
        p->mix[m].vol = 100;
    }
    p->mix[1].send = 12;
    p->mix[3].rev = 30;
    p->mix[4].rev = 40;

    Pattern *b = &p->pat[0];
    memset(b->name, 0, sizeof(b->name));
    snprintf(b->name, sizeof(b->name), "Beat");
    b->lenSteps = 32;
    const char *kick = "x.........x.....x.....x...x.....";
    const char *clap = "........x...............x.......";
    const char *hats = "x.x.x.x.x.x.x.3.x.x.x.x.x.x.4.x.";
    const char *snare = "...............x...............x";
    const char *perc = "...........x...x...........x....";
    const char *rows[5] = { kick, clap, hats, snare, perc };
    for (int r = 0; r < 5; r++)
        for (int s = 0; s < 32; s++) {
            char ch = rows[r][s];
            b->steps[r][s].on = (ch == 'x') ? 1 : (ch >= '2' && ch <= '4') ? (uint8_t)(ch - '0') : 0;
        }
    for (int s = 1; s < 32; s += 2) b->steps[2][s].vel = 80;
    for (int s = 0; s < 32; s++) b->steps[3][s].vel = 70;
    for (int i = 0; i < 4; i++) engine_clip_add(p, 0, i * 2, 0);
    engine_rebuild_cache(p);
}

int engine_channel_audible(const Project *p, int ch)
{
    int anySolo = 0;
    for (int i = 0; i < p->numChannels; i++)
        if (p->ch[i].solo) {
            anySolo = 1;
            break;
        }
    if (anySolo) return p->ch[ch].solo != 0;
    return p->ch[ch].mute == 0;
}

int engine_mix_audible(const Project *p, int t)
{
    int anySolo = 0;
    for (int i = 1; i <= DSFL_MIX_INSERTS; i++)
        if (p->mix[i].solo) {
            anySolo = 1;
            break;
        }
    if (p->mix[t].mute) return 0;
    if (anySolo && t != 0) return p->mix[t].solo != 0;
    return 1;
}

int engine_clamp_bpm(int bpm)
{
    if (bpm < DSFL_BPM_MIN) return DSFL_BPM_MIN;
    if (bpm > DSFL_BPM_MAX) return DSFL_BPM_MAX;
    return bpm;
}

int engine_clamp_pitch(int s)
{
    if (s < -24) return -24;
    if (s > 24) return 24;
    return s;
}

int engine_note_add(Project *p, const Note *n)
{
    if (p->noteCount >= DSFL_MAX_NOTES || n->pat >= DSFL_PATTERNS || n->ch >= DSFL_CHANNELS) return -1;
    int i = p->noteCount;
    p->notes[i] = *n;
    if (p->notes[i].len < 1) p->notes[i].len = 1;
    p->noteCount++;
    p->notesIn[n->pat][n->ch]++;
    return i;
}

void engine_note_remove(Project *p, int i)
{
    if (i < 0 || i >= p->noteCount) return;
    const Note *n = &p->notes[i];
    if (p->notesIn[n->pat][n->ch]) p->notesIn[n->pat][n->ch]--;
    p->notes[i] = p->notes[p->noteCount - 1];
    p->noteCount--;
}

int engine_note_at(const Project *p, int pat, int ch, int tick, int key)
{
    for (int i = p->noteCount - 1; i >= 0; i--) {
        const Note *n = &p->notes[i];
        if (n->pat == pat && n->ch == ch && n->key == key && tick >= n->start && tick < n->start + n->len) return i;
    }
    return -1;
}

int engine_pattern_bars(const Project *p, int pat)
{
    int s = p->pat[pat].lenSteps;
    return s <= 16 ? 1 : (s + 15) / 16;
}

int engine_clip_bars(const Project *p, const Clip *c)
{
    if (c->len) return c->len;
    if (c->flags & CLIP_AUDIO) return 1;
    int b = engine_pattern_bars(p, c->pat) - c->off;
    return b < 1 ? 1 : b;
}

static int track_free(const Project *p, int track, int from, int to, int except)
{
    for (int b = from; b < to; b++) {
        int ci = engine_clip_at(p, track, b);
        if (ci >= 0 && ci != except) return 0;
    }
    return 1;
}

int engine_clip_resize(Project *p, int idx, int bars)
{
    Clip *c = &p->clips[idx];
    if (bars < 1) bars = 1;
    if (bars > 64) bars = 64;
    if (c->bar + bars > DSFL_PL_BARS || !track_free(p, c->track, c->bar, c->bar + bars, idx)) return 0;
    c->len = (uint8_t)bars;
    return 1;
}

int engine_clip_place(Project *p, const Clip *proto, int track, int bar, int except)
{
    int len = engine_clip_bars(p, proto);
    if (track < 0 || track >= DSFL_PL_TRACKS || bar < 0 || bar + len > DSFL_PL_BARS) return -1;
    if (!track_free(p, track, bar, bar + len, except)) return -1;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++)
        if (!p->clips[i].used || i == except) {
            Clip n = *proto;
            n.used = 1;
            n.track = (uint8_t)track;
            n.bar = (uint16_t)bar;
            p->clips[i] = n;
            return i;
        }
    return -1;
}

int engine_clip_split(Project *p, int idx, int at)
{
    Clip *c = &p->clips[idx];
    int len = engine_clip_bars(p, c), end = c->bar + len;
    if (at <= c->bar || at >= end) return -1;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++)
        if (!p->clips[i].used) {
            Clip n = *c;
            n.bar = (uint16_t)at;
            n.off = (uint8_t)(c->off + (at - c->bar));
            n.len = (uint8_t)(end - at);
            c->len = (uint8_t)(at - c->bar);
            p->clips[i] = n;
            return i;
        }
    return -1;
}

int engine_channel_delete(Project *p, int ch)
{
    if (ch < 0 || ch >= p->numChannels || p->numChannels <= 1) return 0;
    for (int i = p->noteCount - 1; i >= 0; i--)
        if (p->notes[i].ch == ch) engine_note_remove(p, i);
    for (int i = 0; i < p->noteCount; i++)
        if (p->notes[i].ch > ch) p->notes[i].ch--;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++) {
        Clip *k = &p->clips[i];
        if (!k->used || !(k->flags & CLIP_AUDIO)) continue;
        if (k->pat == ch) k->used = 0;
        else if (k->pat > ch) k->pat--;
    }
    for (int m = 0; m <= DSFL_MIX_INSERTS; m++) {
        MixTrack *t = &p->mix[m];
        if (t->duckSrc == ch + 1) t->duckSrc = 0;
        else if (t->duckSrc > ch + 1) t->duckSrc--;
    }
    int wasSyrum = p->ch[ch].type == CH_SYRUM;
    auto_channel_deleted(p, ch);
    for (int c = ch; c < DSFL_CHANNELS - 1; c++) {
        p->ch[c] = p->ch[c + 1];
        for (int pt = 0; pt < DSFL_PATTERNS; pt++) memcpy(p->pat[pt].steps[c], p->pat[pt].steps[c + 1], sizeof(p->pat[pt].steps[c]));
    }
    engine_init_channel(&p->ch[DSFL_CHANNELS - 1], DSFL_CHANNELS - 1);
    for (int pt = 0; pt < DSFL_PATTERNS; pt++) engine_clear_channel(p, pt, DSFL_CHANNELS - 1);
    p->numChannels--;
    int syrumLeft = 0;
    for (int c = 0; c < p->numChannels; c++) syrumLeft |= p->ch[c].type == CH_SYRUM;
    if (wasSyrum && !syrumLeft)
        for (int i = DSFL_AUTO_LANES - 1; i >= 0; i--)
            if (p->lane[i].used && auto_syrum_id(p->lane[i].param) >= 0) auto_remove(p, i);
    engine_rebuild_cache(p);
    return 1;
}

int engine_channel_dup(Project *p, int ch)
{
    if (ch < 0 || ch >= p->numChannels || p->numChannels >= DSFL_CHANNELS) return -1;
    int d = ch + 1;
    for (int c = DSFL_CHANNELS - 1; c > d; c--) {
        p->ch[c] = p->ch[c - 1];
        for (int pt = 0; pt < DSFL_PATTERNS; pt++) memcpy(p->pat[pt].steps[c], p->pat[pt].steps[c - 1], sizeof(p->pat[pt].steps[c]));
    }
    for (int i = 0; i < p->noteCount; i++)
        if (p->notes[i].ch >= d) p->notes[i].ch++;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++)
        if (p->clips[i].used && (p->clips[i].flags & CLIP_AUDIO) && p->clips[i].pat >= d) p->clips[i].pat++;
    for (int m = 0; m <= DSFL_MIX_INSERTS; m++)
        if (p->mix[m].duckSrc > d) p->mix[m].duckSrc++;
    auto_channel_inserted(p, d);
    p->ch[d] = p->ch[ch];
    for (int pt = 0; pt < DSFL_PATTERNS; pt++) memcpy(p->pat[pt].steps[d], p->pat[pt].steps[ch], sizeof(p->pat[pt].steps[d]));
    int n = p->noteCount;
    for (int i = 0; i < n; i++)
        if (p->notes[i].ch == ch) {
            Note k = p->notes[i];
            k.ch = (uint8_t)d;
            engine_note_add(p, &k);
        }
    p->numChannels++;
    engine_rebuild_cache(p);
    return d;
}

int engine_clip_at(const Project *p, int track, int bar)
{
    for (int i = 0; i < DSFL_MAX_CLIPS; i++) {
        const Clip *c = &p->clips[i];
        if (!c->used || c->track != track) continue;
        if (bar >= c->bar && bar < c->bar + engine_clip_bars(p, c)) return i;
    }
    return -1;
}

static int clip_put(Project *p, int track, int bar, int what, int flags, int bars)
{
    if (track < 0 || track >= DSFL_PL_TRACKS || bar < 0 || bars < 1) return -1;
    if (bar + bars > DSFL_PL_BARS) return -1;
    for (int b = bar; b < bar + bars; b++)
        if (engine_clip_at(p, track, b) >= 0) return -1;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++)
        if (!p->clips[i].used) {
            Clip *c = &p->clips[i];
            memset(c, 0, sizeof(*c));
            c->used = 1;
            c->track = (uint8_t)track;
            c->bar = (uint16_t)bar;
            c->pat = (uint8_t)what;
            c->flags = (uint8_t)flags;
            c->len = (uint8_t)bars;
            return i;
        }
    return -1;
}

int engine_clip_add(Project *p, int track, int bar, int pat)
{
    if (pat < 0 || pat >= DSFL_PATTERNS) return -1;
    int i = clip_put(p, track, bar, pat, 0, engine_pattern_bars(p, pat));
    if (i >= 0) p->clips[i].len = 0;
    return i;
}

int engine_clip_add_audio(Project *p, int track, int bar, int ch, int bars)
{
    if (ch < 0 || ch >= DSFL_CHANNELS) return -1;
    if (bars > 64) bars = 64;
    return clip_put(p, track, bar, ch, CLIP_AUDIO, bars);
}

void engine_clip_remove(Project *p, int i)
{
    if (i >= 0 && i < DSFL_MAX_CLIPS) p->clips[i].used = 0;
}

int engine_song_bars(const Project *p)
{
    int end = 0;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++) {
        const Clip *c = &p->clips[i];
        if (!c->used) continue;
        int e = c->bar + engine_clip_bars(p, c);
        if (e > end) end = e;
    }
    return end;
}

void transport_start(Transport *t)
{
    t->playing = 1;
    t->step = 0;
    t->bar = 0;
    t->tick = 0;
    t->abs = 0;
    t->countIn = 0;
    t->seqOk = 0;
}
void transport_stop(Transport *t)
{
    t->playing = 0;
    t->step = 0;
    t->bar = 0;
    t->tick = 0;
    t->seqOk = 0;
}

static int swing_off(const Project *p, int step, int ch)
{
    if (!(step & 1) || (ch < DSFL_CHANNELS && (p->ch[ch].flags & CH_FLAG_NOSWING))) return 0;
    int sw = p->swing > DSFL_SWING_MAX ? DSFL_SWING_MAX : p->swing;
    return sw * DSFL_TICKS_PER_STEP / 100;
}

HOT static void play_steps(const Project *p, int pi, uint32_t lt, const SeqOut *out)
{
    const Pattern *pt = &p->pat[pi];
    int step = (int)(lt / DSFL_TICKS_PER_STEP);
    int tick = (int)(lt % DSFL_TICKS_PER_STEP);
    if (step >= pt->lenSteps) return;
    int swOff = swing_off(p, step, DSFL_CHANNELS);
    for (int c = 0; c < p->numChannels; c++) {
        const Step *s = &pt->steps[c][step];
        int r = s->on;
        if (r <= 0 || p->notesIn[pi][c]) continue;
        int off = (p->ch[c].flags & CH_FLAG_NOSWING) ? 0 : swOff;
        int rel = tick - off;
        if (rel < 0) continue;
        if (r == 1) {
            if (rel != 0) continue;
        } else {
            if (r > DSFL_MAX_ROLL) r = DSFL_MAX_ROLL;
            int every = (DSFL_TICKS_PER_STEP - off) / r;
            if (every < 1) every = 1;
            if ((rel % every) != 0 || rel / every >= r) continue;
        }
        if (engine_channel_audible(p, c)) out->hit(out->user, c, s->vel, s->pitch);
    }
}

static inline uint32_t note_fire_tick(const Project *p, const Note *n)
{
    uint32_t st = n->start;
    if ((st % DSFL_TICKS_PER_STEP) == 0) st += (uint32_t)swing_off(p, (int)(st / DSFL_TICKS_PER_STEP), n->ch);
    return st;
}

static inline void fire_note(const Transport *t, const Project *p, int ch, int key, int vel, int len, int flags, const SeqOut *out)
{
    if (!engine_channel_audible(p, ch)) return;
    uint32_t offAbs = t->abs + (uint32_t)len;
    int semis = key - DSFL_ROOT_KEY;
    if (flags & NOTE_SLIDE) out->slide(out->user, ch, semis, (uint32_t)len, offAbs);
    else out->noteOn(out->user, ch, vel, semis, offAbs);
}

static void play_notes_scan(const Transport *t, const Project *p, int pi, uint32_t lt, const SeqOut *out)
{
    for (int i = 0; i < p->noteCount; i++) {
        const Note *n = &p->notes[i];
        if (n->pat != pi || n->ch >= p->numChannels) continue;
        if (note_fire_tick(p, n) != lt) continue;
        fire_note(t, p, n->ch, n->key, n->vel, n->len, n->flags, out);
    }
}

// One pass over the notes for all sources: bit s of want[pat] is set when source s plays that pattern from tick from[s].
HOT static void seq_collect(Transport *t, const Project *p, const uint8_t *want, const uint32_t *from)
{
    uint32_t to[DSFL_PL_TRACKS];
    for (int s = 0; s < DSFL_PL_TRACKS; s++) to[s] = (from[s] / DSFL_TICKS_PER_STEP + 1) * DSFL_TICKS_PER_STEP;
    for (int i = 0; i < p->noteCount; i++) {
        const Note *n = &p->notes[i];
        unsigned m = n->pat < DSFL_PATTERNS ? want[n->pat] : 0;
        if (!m || n->ch >= p->numChannels) continue;
        uint32_t st = note_fire_tick(p, n);
        for (int s = 0; m; s++, m >>= 1) {
            if (!(m & 1) || st < from[s] || st >= to[s]) continue;
            if (t->nEv >= sizeof(t->ev) / sizeof(t->ev[0])) {
                t->seqFull = 1;
                return;
            }
            t->ev[t->nEv].src = (uint8_t)s;
            t->ev[t->nEv].at = (uint8_t)(st % DSFL_TICKS_PER_STEP);
            t->ev[t->nEv].key = n->key;
            t->ev[t->nEv].vel = n->vel;
            t->ev[t->nEv].ch = n->ch;
            t->ev[t->nEv].flags = n->flags;
            t->ev[t->nEv].len = n->len;
            t->nEv++;
        }
    }
}

HOT static void play_notes(const Transport *t, const Project *p, int src, int pi, uint32_t lt, const SeqOut *out)
{
    if (t->seqFull) {
        play_notes_scan(t, p, pi, lt, out);
        return;
    }
    uint32_t at = lt % DSFL_TICKS_PER_STEP;
    for (int i = 0; i < t->nEv; i++)
        if (t->ev[i].src == src && t->ev[i].at == at)
            fire_note(t, p, t->ev[i].ch, t->ev[i].key, t->ev[i].vel, t->ev[i].len, t->ev[i].flags, out);
}

HOT void transport_tick(Transport *t, const Project *p, const SeqOut *out)
{
    if (!t->playing) return;
    if (t->countIn) {
        uint32_t done = DSFL_TICKS_PER_BAR - t->countIn;
        if (done % (DSFL_TICKS_PER_STEP * 4) == 0 && out->beat) out->beat(out->user, done == 0);
        t->countIn--;
        return;
    }
    const Pattern *cur = &p->pat[p->curPat < DSFL_PATTERNS ? p->curPat : 0];
    uint32_t curLen = (uint32_t)(cur->lenSteps ? cur->lenSteps : 16) * DSFL_TICKS_PER_STEP;

    if (!p->songMode) {
        uint32_t lt = t->tick % curLen;
        if (p->metro && out->beat && lt % (DSFL_TICKS_PER_STEP * 4) == 0) out->beat(out->user, lt % DSFL_TICKS_PER_BAR == 0);
        if (lt % DSFL_TICKS_PER_STEP == 0 || !t->seqOk || t->seqSong || t->seqPat != p->curPat) {
            t->nEv = 0;
            t->seqFull = 0;
            t->seqOk = 1;
            t->seqSong = 0;
            t->seqPat = p->curPat;
            uint8_t want[DSFL_PATTERNS] = { 0 };
            uint32_t from[DSFL_PL_TRACKS] = { lt };
            if (p->curPat < DSFL_PATTERNS) want[p->curPat] = 1;
            seq_collect(t, p, want, from);
        }
        t->pos = lt;
        play_steps(p, p->curPat, lt, out);
        play_notes(t, p, 0, p->curPat, lt, out);
        t->step = (int)(lt / DSFL_TICKS_PER_STEP);
        t->tick = (lt + 1) % curLen;
    } else {
        int rebuild = (t->tick % DSFL_TICKS_PER_STEP) == 0 || !t->seqOk || !t->seqSong;
        if (rebuild) t->songBars = (uint16_t)engine_song_bars(p);
        int bars = t->songBars;
        uint32_t songLen = (uint32_t)(bars ? bars : 1) * DSFL_TICKS_PER_BAR;
        int jumped = 0;
        if (p->loopEnd > p->loopStart) {
            uint32_t ls = (uint32_t)p->loopStart * DSFL_TICKS_PER_BAR, le = (uint32_t)p->loopEnd * DSFL_TICKS_PER_BAR;
            if (le > songLen) songLen = le;
            if (t->tick >= le || t->tick < ls) {
                t->tick = ls;
                jumped = 1;
                rebuild = 1;
            }
        }
        uint32_t st = t->tick % songLen;
        t->pos = st;
        int bar = (int)(st / DSFL_TICKS_PER_BAR);
        if (p->metro && out->beat && st % (DSFL_TICKS_PER_STEP * 4) == 0) out->beat(out->user, st % DSFL_TICKS_PER_BAR == 0);
        if (rebuild) {
            t->nSrc = 0;
            t->nEv = 0;
            t->seqFull = 0;
            t->seqOk = 1;
            t->seqSong = 1;
            uint8_t want[DSFL_PATTERNS] = { 0 };
            uint32_t from[DSFL_PL_TRACKS] = { 0 };
            for (int i = 0; i < DSFL_MAX_CLIPS && bars && t->nSrc < DSFL_PL_TRACKS; i++) {
                const Clip *c = &p->clips[i];
                if (!c->used) continue;
                int cb = engine_clip_bars(p, c);
                if (bar < c->bar || bar >= c->bar + cb) continue;
                int s = t->nSrc++;
                t->srcClip[s] = (int16_t)i;
                if (c->flags & CLIP_AUDIO) continue;
                uint32_t lt = st - (uint32_t)c->bar * DSFL_TICKS_PER_BAR + (uint32_t)c->off * DSFL_TICKS_PER_BAR;
                uint32_t plen = (uint32_t)p->pat[c->pat].lenSteps * DSFL_TICKS_PER_STEP;
                want[c->pat] |= (uint8_t)(1u << s);
                from[s] = lt % plen;
            }
            seq_collect(t, p, want, from);
        }
        for (int s = 0; s < t->nSrc; s++) {
            const Clip *c = &p->clips[t->srcClip[s]];
            if (!c->used || (p->plMute >> c->track) & 1) continue;
            uint32_t lt = st - (uint32_t)c->bar * DSFL_TICKS_PER_BAR;
            uint32_t offT = (uint32_t)c->off * DSFL_TICKS_PER_BAR;
            if (c->flags & CLIP_AUDIO) {
                int resume = t->abs == 0 || jumped;
                uint32_t endT = (uint32_t)engine_clip_bars(p, c) * DSFL_TICKS_PER_BAR;
                if ((lt == 0 || resume) && lt < endT && c->pat < p->numChannels && engine_channel_audible(p, c->pat) && out->audio)
                    out->audio(out->user, c->pat, lt + offT, t->abs + (endT - lt));
                continue;
            }
            uint32_t plen = (uint32_t)p->pat[c->pat].lenSteps * DSFL_TICKS_PER_STEP;
            uint32_t pl = (lt + offT) % plen;
            play_steps(p, c->pat, pl, out);
            play_notes(t, p, s, c->pat, pl, out);
        }
        t->bar = bar;
        t->step = (int)((st / DSFL_TICKS_PER_STEP) % (curLen / DSFL_TICKS_PER_STEP));
        t->tick = (st + 1) % songLen;
    }
    t->abs++;
}

static const uint32_t k_semi[12] = { 65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715 };

uint32_t engine_pitch_ratio_q16(int semis)
{
    if (semis < -48) semis = -48;
    if (semis > 36) semis = 36;
    int oct = 0;
    while (semis < 0) {
        semis += 12;
        oct--;
    }
    while (semis >= 12) {
        semis -= 12;
        oct++;
    }
    uint32_t r = k_semi[semis];
    return oct >= 0 ? r << oct : r >> -oct;
}

int engine_delay_ticks(int idx)
{
    static const int t[DELAY_TIMES] = { 96, 72, 48, 24, 32 };
    return t[idx < 0 ? 0 : idx >= DELAY_TIMES ? DELAY_TIMES - 1 : idx];
}

const char *engine_delay_name(int idx)
{
    static const char *n[DELAY_TIMES] = { "1/4", "1/8.", "1/8", "1/16", "1/8T" };
    return n[idx < 0 ? 0 : idx >= DELAY_TIMES ? DELAY_TIMES - 1 : idx];
}

int engine_guess_bpm(const char *name, uint32_t ms, int projectBpm)
{
    for (const char *s = name; *s; s++) {
        if (*s < '0' || *s > '9' || (s > name && s[-1] >= '0' && s[-1] <= '9')) continue;
        int v = 0, n = 0;
        while (s[n] >= '0' && s[n] <= '9' && n < 4) v = v * 10 + (s[n++] - '0');
        if ((n == 2 || n == 3) && v >= 60 && v <= 200) {
            char nx = s[n];
            if (!(nx == 'k' || nx == 'K' || nx == 'h' || nx == 'H')) return v;
        }
    }
    if (ms < 1000 || projectBpm <= 0) return 0;
    uint32_t beatsX100 = ms * (uint32_t)projectBpm / 600;
    int bars = 1;
    while (bars < 64 && (uint32_t)bars * 4 * 100 * 3 / 2 < beatsX100) bars *= 2;
    int bpm = (int)((uint32_t)bars * 4 * 60000u / ms);
    while (bpm > 200) bpm /= 2;
    while (bpm < 60 && bpm > 0) bpm *= 2;
    return bpm;
}

int engine_pattern_empty(const Project *p, int pat)
{
    for (int c = 0; c < DSFL_CHANNELS; c++) {
        if (p->notesIn[pat][c]) return 0;
        for (int s = 0; s < DSFL_MAX_STEPS; s++)
            if (p->pat[pat].steps[c][s].on) return 0;
    }
    for (int i = 0; i < DSFL_MAX_CLIPS; i++)
        if (p->clips[i].used && !(p->clips[i].flags & CLIP_AUDIO) && p->clips[i].pat == pat) return 0;
    return 1;
}

void engine_pattern_clear(Project *p, int pat)
{
    for (int c = 0; c < DSFL_CHANNELS; c++) engine_clear_channel(p, pat, c);
}

int engine_pattern_duplicate(Project *p, int src)
{
    if (src < 0 || src >= DSFL_PATTERNS) return -1;
    int d = -1;
    for (int k = 0; k < DSFL_PATTERNS && d < 0; k++)
        if (k != src && engine_pattern_empty(p, k)) d = k;
    if (d < 0) return -1;
    int need = 0;
    for (int i = 0; i < p->noteCount; i++) need += p->notes[i].pat == src;
    if (p->noteCount + need > DSFL_MAX_NOTES) return -2;
    char name[sizeof(p->pat[0].name)];
    snprintf(name, sizeof(name), "%.8s 2", p->pat[src].name);
    p->pat[d] = p->pat[src];
    memcpy(p->pat[d].name, name, sizeof(name));
    p->pat[d].color = (uint8_t)(d % 16);
    int n = p->noteCount;
    for (int i = 0; i < n; i++)
        if (p->notes[i].pat == src) {
            Note c = p->notes[i];
            c.pat = (uint8_t)d;
            engine_note_add(p, &c);
        }
    engine_rebuild_cache(p);
    return d;
}

int engine_arp_ticks(int i)
{
    static const int t[ARP_RATES] = { 96, 48, 24, 16, 12 };
    return t[i < 0 ? 0 : i >= ARP_RATES ? ARP_RATES - 1 : i];
}
const char *engine_arp_rate_name(int i)
{
    static const char *n[ARP_RATES] = { "1/4", "1/8", "1/16", "1/16T", "1/32" };
    return n[i < 0 ? 0 : i >= ARP_RATES ? ARP_RATES - 1 : i];
}
const char *engine_arp_mode_name(int m)
{
    static const char *n[ARP_MODES] = { "Off", "Up", "Down", "Up/Dn", "Random" };
    return n[m < 0 ? 0 : m >= ARP_MODES ? ARP_MODES - 1 : m];
}
