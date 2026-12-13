#include "export.h"
#include "project.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Mixer s_em;
static Project *const s_ep = &project_scratch;

static void put16(uint8_t *b, uint16_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *b, uint32_t v)
{
    put16(b, (uint16_t)v);
    put16(b + 2, (uint16_t)(v >> 16));
}

static void header(uint8_t *h, uint32_t rate, uint32_t frames)
{
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + frames * 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);
    put16(h + 22, 2);
    put32(h + 24, rate);
    put32(h + 28, rate * 4);
    put16(h + 32, 4);
    put16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put32(h + 40, frames * 4);
}

int export_wav(const Project *p, const Mixer *live, const char *path, int songMode, ExportProgress cb, void *user, char *err, int errLen)
{
    *s_ep = *p;
    s_ep->songMode = (uint8_t)(songMode ? 1 : 0);
    s_ep->metro = 0;
    int bars = songMode ? engine_song_bars(s_ep) : 0;
    if (songMode && bars == 0) {
        snprintf(err, errLen, "Playlist is empty");
        return 0;
    }

    mixer_init(&s_em, live->rate);
    if (!s_em.dlyLen) {
        snprintf(err, errLen, "Out of memory");
        return 0;
    }
    MixSample keepMetro = s_em.slot[MIX_METRO];
    memcpy(s_em.slot, live->slot, sizeof(s_em.slot));
    s_em.slot[MIX_METRO] = keepMetro;
    memcpy(s_em.zone, live->zone, sizeof(s_em.zone));
    memcpy(s_em.zoneCount, live->zoneCount, sizeof(s_em.zoneCount));
    mixer_set_clipper(&s_em, s_ep->clipThresh, s_ep->clipPost);
    s_em.masterQ8 = live->masterQ8;

    uint64_t tickQ16 = ((uint64_t)live->rate * 60u << 16) / ((uint64_t)engine_clamp_bpm(s_ep->bpm) * 96u);
    uint32_t ticks =
            songMode ? (uint32_t)(bars + 2) * DSFL_TICKS_PER_BAR : (uint32_t)s_ep->pat[s_ep->curPat].lenSteps * DSFL_TICKS_PER_STEP;
    uint32_t loopFrames = (uint32_t)((ticks * tickQ16) >> 16);
    uint32_t skip = songMode ? 0 : loopFrames;
    uint32_t total = loopFrames;

    char tmp[DSFL_PATH_MAX + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        mixer_free(&s_em);
        snprintf(err, errLen, "Can't write to SD");
        return 0;
    }
    uint8_t h[44];
    header(h, live->rate, total);
    int ok = fwrite(h, 1, 44, f) == 44;

    static Transport t;
    transport_start(&t);
    mixer_start_transport(&s_em);
    const void *owner = mixer_ext_borrow(&s_em);
    enum { BLK = 2048 };
    static int16_t buf[BLK * 2];
    uint32_t done = 0, all = skip + total;
    int lastPct = -1, cancelled = 0;
    while (ok && done < all) {
        uint32_t n = all - done < BLK ? all - done : BLK;
        mixer_render(&s_em, s_ep, &t, buf, n);
        if (done + n > skip) {
            uint32_t from = done >= skip ? 0 : skip - done;
            ok = fwrite(buf + from * 2, 4, n - from, f) == n - from;
        }
        done += n;
        int pct = (int)((uint64_t)done * 100 / all);
        if (cb && pct != lastPct) {
            if (cb(pct, user)) cancelled = 1;
            lastPct = pct;
        }
        if (cancelled) ok = 0;
    }
    mixer_ext_return(owner);
    if (fclose(f) != 0) ok = 0;
    mixer_free(&s_em);
    if (!ok) {
        remove(tmp);
        snprintf(err, errLen, "%s", cancelled ? "Cancelled" : "Write failed (SD full?)");
        return 0;
    }
    remove(path);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        snprintf(err, errLen, "Rename failed");
        return 0;
    }
    return 1;
}

uint32_t export_frames(const Project *p, uint32_t rate, int songMode)
{
    int bars = songMode ? engine_song_bars(p) : 0;
    uint64_t tickQ16 = ((uint64_t)rate * 60u << 16) / ((uint64_t)engine_clamp_bpm(p->bpm) * 96u);
    uint32_t ticks = songMode ? (uint32_t)(bars + 2) * DSFL_TICKS_PER_BAR : (uint32_t)p->pat[p->curPat].lenSteps * DSFL_TICKS_PER_STEP;
    return (uint32_t)((ticks * tickQ16) >> 16);
}

int bounce_has_part(const Project *p, int ch, int pat)
{
    if (p->notesIn[pat][ch]) return 1;
    for (int s = 0; s < p->pat[pat].lenSteps; s++)
        if (p->pat[pat].steps[ch][s].on) return 1;
    return 0;
}

uint32_t bounce_render(const Project *p, const Mixer *live, int ch, const int *pats, int npats, int16_t **out, uint32_t *segStart,
        ExportProgress cb, void *user, char *err, int errLen)
{
    *out = NULL;
    *s_ep = *p;
    s_ep->songMode = 0;
    s_ep->metro = 0;
    for (int c = 0; c < DSFL_CHANNELS; c++) {
        s_ep->ch[c].solo = 0;
        s_ep->ch[c].mute = (uint8_t)(c != ch);
    }
    Channel *c = &s_ep->ch[ch];
    c->vol = 127;
    c->pan = 0;
    c->mixTrack = 0;
    s_ep->mix[0].vol = 100;
    s_ep->mix[0].mute = 0;
    s_ep->mix[0].solo = 0;
    for (int k = 1; k <= DSFL_MIX_INSERTS; k++) s_ep->mix[k].solo = 0;

    uint64_t tickQ16 = ((uint64_t)live->rate * 60u << 16) / ((uint64_t)engine_clamp_bpm(s_ep->bpm) * 96u);
    uint32_t total = 0, len[DSFL_PATTERNS];
    for (int i = 0; i < npats; i++) {
        len[i] = (uint32_t)(((uint64_t)s_ep->pat[pats[i]].lenSteps * DSFL_TICKS_PER_STEP * tickQ16) >> 16);
        segStart[i] = total;
        total += len[i];
    }
    if (!total) {
        snprintf(err, errLen, "Nothing to bounce");
        return 0;
    }
    int16_t *o = (int16_t *)malloc((size_t)total * 2 + 4);
    if (!o) {
        snprintf(err, errLen, "Out of memory");
        return 0;
    }

    mixer_init(&s_em, live->rate);
    if (!s_em.scr) {
        free(o);
        snprintf(err, errLen, "Out of memory");
        return 0;
    }
    memcpy(s_em.slot, live->slot, sizeof(s_em.slot));
    memcpy(s_em.zone, live->zone, sizeof(s_em.zone));
    memcpy(s_em.zoneCount, live->zoneCount, sizeof(s_em.zoneCount));
    s_em.synthVoices = live->synthVoices;
    mixer_set_clipper(&s_em, 100, 100);
    s_em.masterQ8 = 256;

    const void *owner = mixer_ext_borrow(&s_em);
    enum { BLK = 1024 };
    static int16_t buf[BLK * 2];
    uint32_t doneAll = 0;
    int lastPct = -1;
    for (int i = 0; i < npats; i++) {
        s_ep->curPat = (uint8_t)pats[i];
        mixer_stop_all(&s_em);
        static Transport t;
        transport_start(&t);
        mixer_start_transport(&s_em);
        uint32_t skip = len[i], all = 2 * len[i], done = 0;
        while (done < all) {
            uint32_t n = all - done < BLK ? all - done : BLK;
            mixer_render(&s_em, s_ep, &t, buf, n);
            for (uint32_t k = 0; k < n; k++)
                if (done + k >= skip) o[segStart[i] + done + k - skip] = buf[k * 2 + 1];
            done += n;
            doneAll += n;
            int pct = (int)((uint64_t)doneAll * 100 / (2 * (uint64_t)total));
            if (cb && pct != lastPct) {
                cb(pct, user);
                lastPct = pct;
            }
        }
    }
    mixer_ext_return(owner);
    mixer_free(&s_em);
    *out = o;
    return total;
}

int wav_write_mono16(const char *path, const int16_t *d, uint32_t frames, uint32_t rate)
{
    uint8_t h[44];
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + frames * 2);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);
    put16(h + 22, 1);
    put32(h + 24, rate);
    put32(h + 28, rate * 2);
    put16(h + 32, 2);
    put16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put32(h + 40, frames * 2);
    char tmp[DSFL_PATH_MAX + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    int ok = fwrite(h, 1, 44, f) == 44 && fwrite(d, 2, frames, f) == frames;
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        remove(tmp);
        return 0;
    }
    remove(path);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return 0;
    }
    return 1;
}
