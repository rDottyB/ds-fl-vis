#include "project.h"
#include "automation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PRJ_VERSION 4

const char *project_error_str(ProjectResult r)
{
    switch (r) {
    case PRJ_OK: return "OK";
    case PRJ_LOADED_BACKUP: return "Main file bad - loaded backup";
    case PRJ_ERR_OPEN: return "No saved project";
    case PRJ_ERR_WRITE: return "Write failed (SD full?)";
    case PRJ_ERR_CORRUPT: return "Project file corrupt";
    case PRJ_ERR_VERSION: return "Project from newer version";
    case PRJ_ERR_NOMEM: return "Out of memory";
    }
    return "Unknown error";
}

uint32_t project_crc32(const uint8_t *d, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

typedef struct {
    uint8_t *b;
    uint32_t n, cap;
    int bad;
} W;
static void w8(W *w, uint8_t v)
{
    if (w->n < w->cap) w->b[w->n++] = v;
    else w->bad = 1;
}
static void w16(W *w, uint16_t v)
{
    w8(w, (uint8_t)v);
    w8(w, (uint8_t)(v >> 8));
}
static void w32(W *w, uint32_t v)
{
    w16(w, (uint16_t)v);
    w16(w, (uint16_t)(v >> 16));
}
static void wstr(W *w, const char *s, int n)
{
    int i = 0;
    for (; i < n - 1 && s[i]; i++) w8(w, (uint8_t)s[i]);
    for (; i < n; i++) w8(w, 0);
}
static uint32_t chunk_begin(W *w, const char *id)
{
    for (int i = 0; i < 4; i++) w8(w, (uint8_t)id[i]);
    uint32_t at = w->n;
    w32(w, 0);
    return at;
}
static void chunk_end(W *w, uint32_t at)
{
    if (w->bad) return;
    uint32_t len = w->n - at - 4;
    for (int i = 0; i < 4; i++) w->b[at + i] = (uint8_t)(len >> (8 * i));
}

uint32_t project_serialize(const Project *p, uint8_t *buf, uint32_t cap)
{
    W w = { buf, 0, cap, 0 };
    static const char magic[] = "DSFL";
    for (int i = 0; i < 4; i++) w8(&w, (uint8_t)magic[i]);
    w16(&w, PRJ_VERSION);

    uint32_t c = chunk_begin(&w, "HEAD");
    w16(&w, p->bpm);
    w8(&w, p->swing);
    w8(&w, p->clipThresh);
    w8(&w, p->clipPost);
    w8(&w, p->numChannels);
    w8(&w, p->curPat);
    w8(&w, p->songMode);
    w8(&w, p->delayTime);
    w8(&w, p->delayFb);
    w8(&w, p->revSize);
    w8(&w, p->revDamp);
    w8(&w, p->plMute);
    w8(&w, p->metro);
    chunk_end(&w, c);

    c = chunk_begin(&w, "INST");
    w8(&w, DSFL_CHANNELS);
    w8(&w, SP_COUNT);
    for (int i = 0; i < DSFL_CHANNELS; i++) {
        const Channel *ch = &p->ch[i];
        w8(&w, ch->type);
        w8(&w, ch->kit);
        w8(&w, ch->preset);
        for (int k = 0; k < SP_COUNT; k++) w8(&w, ch->prm[k]);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "NAME");
    wstr(&w, p->name, 16);
    chunk_end(&w, c);

    c = chunk_begin(&w, "SONG");
    w16(&w, p->loopStart);
    w16(&w, p->loopEnd);
    w16(&w, p->playFrom);
    chunk_end(&w, c);

    c = chunk_begin(&w, "SLCE");
    w8(&w, DSFL_CHANNELS);
    w8(&w, DSFL_SLICES);
    for (int i = 0; i < DSFL_CHANNELS; i++) {
        w8(&w, p->ch[i].nSlices);
        for (int k = 0; k < DSFL_SLICES; k++) w32(&w, p->ch[i].slice[k]);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "ARPS");
    w8(&w, DSFL_CHANNELS);
    for (int i = 0; i < DSFL_CHANNELS; i++) {
        w8(&w, p->ch[i].arpMode);
        w8(&w, p->ch[i].arpRate);
        w8(&w, p->ch[i].arpOct);
        w8(&w, p->ch[i].arpGate);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "SYNC");
    w8(&w, DSFL_CHANNELS);
    for (int i = 0; i < DSFL_CHANNELS; i++) w16(&w, p->ch[i].srcBpm);
    chunk_end(&w, c);

    c = chunk_begin(&w, "AUTO");
    w8(&w, DSFL_AUTO_LANES);
    for (int i = 0; i < DSFL_AUTO_LANES; i++) {
        const AutoLane *l = &p->lane[i];
        w8(&w, l->used);
        w8(&w, l->param);
        w8(&w, l->idx);
        w8(&w, l->used ? l->n : 0);
        for (int k = 0; l->used && k < l->n; k++) {
            w16(&w, l->pt[k].t);
            w16(&w, (uint16_t)l->pt[k].v);
        }
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "CHAN");
    w8(&w, DSFL_CHANNELS);
    for (int i = 0; i < DSFL_CHANNELS; i++) {
        const Channel *ch = &p->ch[i];
        wstr(&w, ch->name, DSFL_NAME_MAX);
        wstr(&w, ch->samplePath, DSFL_PATH_MAX);
        w8(&w, ch->vol);
        w8(&w, (uint8_t)ch->pan);
        w8(&w, (uint8_t)ch->pitch);
        w8(&w, ch->mute);
        w8(&w, ch->solo);
        w8(&w, ch->mixTrack);
        w8(&w, ch->flags);
        w8(&w, ch->used);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "PATT");
    w8(&w, DSFL_PATTERNS);
    w8(&w, DSFL_CHANNELS);
    w8(&w, DSFL_MAX_STEPS);
    for (int i = 0; i < DSFL_PATTERNS; i++) {
        const Pattern *pt = &p->pat[i];
        wstr(&w, pt->name, 12);
        w8(&w, pt->lenSteps);
        w8(&w, pt->color);
        for (int ch = 0; ch < DSFL_CHANNELS; ch++)
            for (int s = 0; s < DSFL_MAX_STEPS; s++) {
                const Step *st = &pt->steps[ch][s];
                w8(&w, st->on);
                w8(&w, st->vel);
                w8(&w, (uint8_t)st->pitch);
            }
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "NOTE");
    w16(&w, p->noteCount);
    for (int i = 0; i < p->noteCount; i++) {
        const Note *n = &p->notes[i];
        w16(&w, n->start);
        w16(&w, n->len);
        w8(&w, n->key);
        w8(&w, n->vel);
        w8(&w, n->ch);
        w8(&w, n->pat);
        w8(&w, n->flags);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "CLIP");
    int nc = 0;
    for (int i = 0; i < DSFL_MAX_CLIPS; i++) nc += p->clips[i].used;
    w16(&w, (uint16_t)nc);
    for (int i = 0; i < DSFL_MAX_CLIPS; i++) {
        const Clip *cl = &p->clips[i];
        if (!cl->used) continue;
        w8(&w, cl->track);
        w8(&w, cl->pat);
        w16(&w, cl->bar);
        w8(&w, cl->flags);
        w8(&w, cl->len);
        w8(&w, cl->off);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "MIXR");
    w8(&w, DSFL_MIX_INSERTS + 1);
    for (int i = 0; i <= DSFL_MIX_INSERTS; i++) {
        const MixTrack *m = &p->mix[i];
        wstr(&w, m->name, DSFL_NAME_MAX);
        w8(&w, m->vol);
        w8(&w, (uint8_t)m->pan);
        w8(&w, m->mute);
        w8(&w, m->solo);
        w8(&w, m->send);
        w8(&w, (uint8_t)m->eq[0]);
        w8(&w, (uint8_t)m->eq[1]);
        w8(&w, (uint8_t)m->eq[2]);
        w8(&w, m->rev);
    }
    chunk_end(&w, c);

    c = chunk_begin(&w, "FX01");
    w8(&w, DSFL_CHANNELS);
    for (int i = 0; i < DSFL_CHANNELS; i++) w8(&w, p->ch[i].drive);
    w8(&w, DSFL_MIX_INSERTS + 1);
    for (int i = 0; i <= DSFL_MIX_INSERTS; i++) {
        w8(&w, p->mix[i].duckSrc);
        w8(&w, p->mix[i].duckAmt);
        w8(&w, p->mix[i].duckRel);
    }
    w8(&w, DSFL_CHANNELS);
    for (int i = 0; i < DSFL_CHANNELS; i++) w8(&w, (uint8_t)p->ch[i].fine);
    chunk_end(&w, c);

    for (int i = 0; i < p->numChannels; i++)
        if (p->ch[i].type == CH_SYRUM) {
            c = chunk_begin(&w, "SYRM");
            w16(&w, DSFL_SYR_BYTES);
            for (int k = 0; k < DSFL_SYR_BYTES; k++) w8(&w, p->syrum[k]);
            chunk_end(&w, c);
            break;
        }

    if (w.bad || w.n + 4 > cap) return 0;
    uint32_t crc = project_crc32(buf, w.n);
    w32(&w, crc);
    return w.n;
}

typedef struct {
    const uint8_t *b;
    uint32_t n, i;
    int bad;
} R;
static uint8_t r8(R *r)
{
    if (r->i < r->n) return r->b[r->i++];
    r->bad = 1;
    return 0;
}
static uint16_t r16(R *r)
{
    uint16_t a = r8(r);
    return (uint16_t)(a | (r8(r) << 8));
}
static uint32_t r32(R *r)
{
    uint32_t a = r16(r);
    return a | ((uint32_t)r16(r) << 16);
}
static void rstr(R *r, char *dst, int n)
{
    for (int i = 0; i < n; i++) dst[i] = (char)r8(r);
    dst[n - 1] = 0;
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Shared by loads, new projects, MIDI import and export: each runs start to finish on the main loop and none calls another.
Project project_scratch;

static ProjectResult load_v3(Project *t, const uint8_t *b, uint32_t n, int ver)
{
    engine_default_project(t);
    memset(t->notes, 0, sizeof(t->notes));
    t->noteCount = 0;
    memset(t->clips, 0, sizeof(t->clips));
    for (int i = 0; i < DSFL_PATTERNS; i++) engine_init_pattern(&t->pat[i], i);

    R r = { b, n - 4, 6, 0 };
    while (r.i + 8 <= r.n && !r.bad) {
        char id[4];
        for (int k = 0; k < 4; k++) id[k] = (char)r8(&r);
        uint32_t len = r32(&r);
        if (len > r.n - r.i) return PRJ_ERR_CORRUPT;
        R c = { b + r.i, len, 0, 0 };
        r.i += len;

        if (!memcmp(id, "HEAD", 4)) {
            t->bpm = (uint16_t)engine_clamp_bpm(r16(&c));
            t->swing = (uint8_t)clampi(ver < 4 ? (r8(&c) + 1) / 2 : r8(&c), 0, DSFL_SWING_MAX);
            t->clipThresh = (uint8_t)clampi(r8(&c), 5, 100);
            t->clipPost = (uint8_t)clampi(r8(&c), 0, 100);
            t->numChannels = (uint8_t)clampi(r8(&c), 1, DSFL_CHANNELS);
            t->curPat = (uint8_t)clampi(r8(&c), 0, DSFL_PATTERNS - 1);
            t->songMode = r8(&c) ? 1 : 0;
            if (c.i + 2 <= c.n) {
                t->delayTime = (uint8_t)clampi(r8(&c), 0, DELAY_TIMES - 1);
                t->delayFb = (uint8_t)clampi(r8(&c), 0, 90);
            }
            if (c.i + 3 <= c.n) {
                t->revSize = (uint8_t)clampi(r8(&c), 0, 100);
                t->revDamp = (uint8_t)clampi(r8(&c), 0, 100);
                t->plMute = r8(&c);
            }
            if (c.i + 1 <= c.n) t->metro = r8(&c) & 1;
        } else if (!memcmp(id, "NAME", 4)) {
            rstr(&c, t->name, 16);
        } else if (!memcmp(id, "SONG", 4)) {
            t->loopStart = (uint16_t)clampi(r16(&c), 0, DSFL_PL_BARS);
            t->loopEnd = (uint16_t)clampi(r16(&c), 0, DSFL_PL_BARS);
            t->playFrom = (uint16_t)clampi(r16(&c), 0, DSFL_PL_BARS - 1);
        } else if (!memcmp(id, "SLCE", 4)) {
            int cnt = r8(&c), ns = r8(&c);
            for (int i = 0; i < cnt && !c.bad; i++) {
                int nsl = r8(&c);
                for (int k = 0; k < ns; k++) {
                    uint32_t v = r32(&c);
                    if (i < DSFL_CHANNELS && k < DSFL_SLICES) t->ch[i].slice[k] = v;
                }
                if (i < DSFL_CHANNELS) t->ch[i].nSlices = (uint8_t)clampi(nsl, 0, DSFL_SLICES);
            }
        } else if (!memcmp(id, "ARPS", 4)) {
            int cnt = r8(&c);
            for (int i = 0; i < cnt && !c.bad; i++) {
                int m = r8(&c), rt = r8(&c), oc = r8(&c), g = r8(&c);
                if (i < DSFL_CHANNELS) {
                    t->ch[i].arpMode = (uint8_t)(m < ARP_MODES ? m : 0);
                    t->ch[i].arpRate = (uint8_t)(rt < ARP_RATES ? rt : 2);
                    t->ch[i].arpOct = (uint8_t)clampi(oc, 1, 3);
                    t->ch[i].arpGate = (uint8_t)clampi(g, 10, 100);
                }
            }
        } else if (!memcmp(id, "SYNC", 4)) {
            int cnt = r8(&c);
            for (int i = 0; i < cnt && !c.bad; i++) {
                int bpm = r16(&c);
                if (i < DSFL_CHANNELS) t->ch[i].srcBpm = (uint16_t)(bpm >= 40 && bpm <= 300 ? bpm : 0);
            }
        } else if (!memcmp(id, "INST", 4)) {
            int cnt = r8(&c), np = r8(&c);
            for (int i = 0; i < cnt && !c.bad; i++) {
                Channel tmp, *ch = i < DSFL_CHANNELS ? &t->ch[i] : &tmp;
                ch->type = (uint8_t)clampi(r8(&c), 0, CH_TYPES - 1);
                ch->kit = r8(&c);
                if (ch->kit >= KIT_COUNT) ch->kit = KIT_NONE;
                ch->preset = r8(&c);
                for (int k = 0; k < np; k++) {
                    uint8_t v = r8(&c);
                    if (k < SP_COUNT) ch->prm[k] = v & 127;
                }
            }
        } else if (!memcmp(id, "CHAN", 4)) {
            int cnt = r8(&c);
            for (int i = 0; i < cnt && !c.bad; i++) {
                Channel tmp, *ch = i < DSFL_CHANNELS ? &t->ch[i] : &tmp;
                rstr(&c, ch->name, DSFL_NAME_MAX);
                rstr(&c, ch->samplePath, DSFL_PATH_MAX);
                ch->vol = r8(&c) & 127;
                ch->pan = (int8_t)clampi((int8_t)r8(&c), -64, 63);
                ch->pitch = (int8_t)engine_clamp_pitch((int8_t)r8(&c));
                ch->mute = r8(&c) & 1;
                ch->solo = r8(&c) & 1;
                ch->mixTrack = (uint8_t)clampi(r8(&c), 0, DSFL_MIX_INSERTS);
                ch->flags = r8(&c);
                ch->used = r8(&c) & 1;
            }
        } else if (!memcmp(id, "PATT", 4)) {
            int np = r8(&c), nch = r8(&c), ns = r8(&c);
            for (int i = 0; i < np && !c.bad; i++) {
                static Pattern dummy;
                Pattern *pt = i < DSFL_PATTERNS ? &t->pat[i] : &dummy;
                rstr(&c, pt->name, 12);
                int steps = r8(&c);
                pt->lenSteps = (uint8_t)(steps >= 16 && steps <= DSFL_MAX_STEPS && steps % 16 == 0 ? steps : 16);
                pt->color = r8(&c) & 15;
                for (int ch = 0; ch < nch; ch++)
                    for (int s = 0; s < ns; s++) {
                        uint8_t on = r8(&c), vel = r8(&c);
                        int8_t pi = (int8_t)r8(&c);
                        if (ch < DSFL_CHANNELS && s < DSFL_MAX_STEPS) {
                            Step *st = &pt->steps[ch][s];
                            st->on = on > DSFL_MAX_ROLL ? DSFL_MAX_ROLL : on;
                            st->vel = vel & 127;
                            st->pitch = (int8_t)clampi(pi, -12, 12);
                        }
                    }
            }
        } else if (!memcmp(id, "NOTE", 4)) {
            int cnt = r16(&c);
            for (int i = 0; i < cnt && !c.bad; i++) {
                Note nn;
                memset(&nn, 0, sizeof(nn));
                nn.start = r16(&c);
                nn.len = r16(&c);
                nn.key = r8(&c) & 127;
                nn.vel = r8(&c) & 127;
                nn.ch = r8(&c);
                nn.pat = r8(&c);
                nn.flags = r8(&c) & NOTE_SLIDE;
                if (nn.ch < DSFL_CHANNELS && nn.pat < DSFL_PATTERNS && nn.start < DSFL_MAX_STEPS * DSFL_TICKS_PER_STEP && nn.len > 0)
                    engine_note_add(t, &nn);
            }
        } else if (!memcmp(id, "CLIP", 4)) {
            int cnt = r16(&c);
            int per = cnt ? (int)(c.n - 2) / cnt : 4;
            for (int i = 0; i < cnt && !c.bad; i++) {
                uint32_t start = c.i;
                int tr = r8(&c), pat = r8(&c), bar = r16(&c), fl = 0, cl = 0, off = 0;
                if (per >= 6) {
                    fl = r8(&c);
                    cl = r8(&c);
                }
                if (per >= 7) off = r8(&c);
                c.i = start + (uint32_t)per;
                if (c.bad) break;
                if (per >= 7) {
                    if (pat >= ((fl & CLIP_AUDIO) ? DSFL_CHANNELS : DSFL_PATTERNS)) continue;
                    Clip k;
                    memset(&k, 0, sizeof(k));
                    k.pat = (uint8_t)pat;
                    k.flags = (uint8_t)(fl & CLIP_AUDIO);
                    k.len = (uint8_t)cl;
                    k.off = (uint8_t)off;
                    engine_clip_place(t, &k, tr, bar, -1);
                } else if (fl & CLIP_AUDIO) engine_clip_add_audio(t, tr, bar, pat, cl);
                else engine_clip_add(t, tr, bar, pat);
            }
        } else if (!memcmp(id, "FX01", 4)) {
            int nc = r8(&c);
            for (int i = 0; i < nc && !c.bad; i++) {
                uint8_t d = r8(&c) & 127;
                if (i < DSFL_CHANNELS) t->ch[i].drive = d;
            }
            int nm = r8(&c);
            for (int i = 0; i < nm && !c.bad; i++) {
                uint8_t src = r8(&c), amt = r8(&c) & 127, rel = r8(&c) & 127;
                if (i <= DSFL_MIX_INSERTS) {
                    t->mix[i].duckSrc = src <= DSFL_CHANNELS ? src : 0;
                    t->mix[i].duckAmt = amt;
                    t->mix[i].duckRel = rel;
                }
            }
            if (c.i < c.n) {
                int nf = r8(&c);
                for (int i = 0; i < nf && !c.bad; i++) {
                    int8_t f = (int8_t)r8(&c);
                    if (i < DSFL_CHANNELS) t->ch[i].fine = (int8_t)clampi(f, -50, 50);
                }
            }
        } else if (!memcmp(id, "AUTO", 4)) {
            int cnt = r8(&c), at = 0;
            for (int i = 0; i < cnt && !c.bad; i++) {
                AutoLane l;
                memset(&l, 0, sizeof(l));
                l.used = r8(&c) & 1;
                l.param = r8(&c);
                l.idx = r8(&c);
                int np = r8(&c);
                for (int k = 0; k < np && !c.bad; k++) {
                    uint32_t pt = r16(&c);
                    int v = (int16_t)r16(&c);
                    if (k < DSFL_AUTO_POINTS && (l.n == 0 || pt > l.pt[l.n - 1].t)) {
                        l.pt[l.n].t = (uint16_t)pt;
                        l.pt[l.n].v = (int16_t)v;
                        l.n++;
                    }
                }
                int lo, hi, kind = auto_per_channel(l.param);
                if (!l.used || !auto_range(l.param, &lo, &hi) || at >= DSFL_AUTO_LANES) continue;
                if (kind == 1 ? l.idx >= DSFL_CHANNELS : kind == 2 ? l.idx > DSFL_MIX_INSERTS : 0) continue;
                if (kind == 0) l.idx = 0;
                for (int k = 0; k < l.n; k++) l.pt[k].v = (int16_t)clampi(l.pt[k].v, lo, hi);
                t->lane[at++] = l;
            }
        } else if (!memcmp(id, "SYRM", 4)) {
            int nb = r16(&c);
            for (int k = 0; k < nb && !c.bad; k++) {
                uint8_t v = r8(&c);
                if (k < DSFL_SYR_BYTES) t->syrum[k] = v;
            }
        } else if (!memcmp(id, "MIXR", 4)) {
            int cnt = r8(&c);
            int per = cnt ? (int)(c.n - 1) / cnt : 0;
            for (int i = 0; i < cnt && !c.bad; i++) {
                MixTrack tmp, *m = i <= DSFL_MIX_INSERTS ? &t->mix[i] : &tmp;
                uint32_t start = c.i;
                rstr(&c, m->name, DSFL_NAME_MAX);
                m->vol = r8(&c) & 127;
                m->pan = (int8_t)clampi((int8_t)r8(&c), -64, 63);
                m->mute = r8(&c) & 1;
                m->solo = r8(&c) & 1;
                m->send = per >= DSFL_NAME_MAX + 5 ? (r8(&c) & 127) : 0;
                if (per >= DSFL_NAME_MAX + 9) {
                    for (int k = 0; k < 3; k++) m->eq[k] = (int8_t)clampi((int8_t)r8(&c), -12, 12);
                    m->rev = r8(&c) & 127;
                } else {
                    m->eq[0] = m->eq[1] = m->eq[2] = 0;
                    m->rev = 0;
                }
                c.i = start + (uint32_t)per;
            }
        }
        if (c.bad) return PRJ_ERR_CORRUPT;
    }
    if (r.bad) return PRJ_ERR_CORRUPT;
    engine_rebuild_cache(t);
    return PRJ_OK;
}

ProjectResult project_deserialize(Project *p, const uint8_t *b, uint32_t n)
{
    if (n < 14 || memcmp(b, "DSFL", 4) != 0) return PRJ_ERR_CORRUPT;
    uint32_t crc = (uint32_t)b[n - 4] | ((uint32_t)b[n - 3] << 8) | ((uint32_t)b[n - 2] << 16) | ((uint32_t)b[n - 1] << 24);
    if (crc != project_crc32(b, n - 4)) return PRJ_ERR_CORRUPT;
    int ver = b[4] | (b[5] << 8);
    if (ver > PRJ_VERSION) return PRJ_ERR_VERSION;
    if (ver < 3) return PRJ_ERR_CORRUPT;
    return load_v3(p, b, n, ver);
}

static uint8_t *read_file(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > PROJECT_MAX_SIZE) {
        fclose(f);
        *n = 0;
        return NULL;
    }
    uint8_t *b = (uint8_t *)malloc((size_t)sz);
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *n = (uint32_t)sz;
    return b;
}

static ProjectResult load_file(Project *p, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return PRJ_ERR_OPEN;
    fclose(f);
    uint32_t n = 0;
    uint8_t *b = read_file(path, &n);
    if (!b) return PRJ_ERR_CORRUPT;
    ProjectResult r = project_deserialize(p, b, n);
    free(b);
    return r;
}

ProjectResult project_save(const Project *p, const char *path)
{
    char tmp[DSFL_PATH_MAX + 8], bak[DSFL_PATH_MAX + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    snprintf(bak, sizeof(bak), "%s.bak", path);

    uint8_t *buf = (uint8_t *)malloc(PROJECT_MAX_SIZE);
    if (!buf) return PRJ_ERR_NOMEM;
    uint32_t n = project_serialize(p, buf, PROJECT_MAX_SIZE);
    int ok = n > 0;
    if (ok) {
        FILE *f = fopen(tmp, "wb");
        ok = f && fwrite(buf, 1, n, f) == n && fflush(f) == 0;
        if (f && fclose(f) != 0) ok = 0;
    }
    if (ok) {
        uint32_t rn = 0;
        uint8_t *rb = read_file(tmp, &rn);
        ok = rb && rn == n && memcmp(rb, buf, n) == 0;
        free(rb);
    }
    free(buf);
    if (!ok) {
        remove(tmp);
        return PRJ_ERR_WRITE;
    }

    remove(bak);
    FILE *f = fopen(path, "rb");
    int hadOld = f != NULL;
    if (f) fclose(f);
    if (hadOld && rename(path, bak) != 0) {
        remove(tmp);
        return PRJ_ERR_WRITE;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        if (hadOld) rename(bak, path);
        return PRJ_ERR_WRITE;
    }
    return PRJ_OK;
}

ProjectResult project_load(Project *p, const char *path)
{
    ProjectResult r = load_file(p, path);
    if (r == PRJ_OK) return PRJ_OK;
    char bak[DSFL_PATH_MAX + 8];
    snprintf(bak, sizeof(bak), "%s.bak", path);
    if (load_file(p, bak) == PRJ_OK) return PRJ_LOADED_BACKUP;
    return r;
}
