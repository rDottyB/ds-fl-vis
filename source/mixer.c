#include "mixer.h"
#include "automation.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sinetab.h"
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

const MixExt *g_mixExt;
const void *g_mixExtOwner;

static const MixExt *ext_of(const Mixer *m) { return g_mixExtOwner == m ? g_mixExt : NULL; }

int mixer_ext_channel(const Project *p)
{
    for (int i = 0; i < p->numChannels; i++)
        if (p->ch[i].type == CH_SYRUM) return i;
    return -1;
}

const void *mixer_ext_borrow(Mixer *m)
{
    const void *owner = g_mixExtOwner;
    if (g_mixExt) {
        g_mixExtOwner = m;
        g_mixExt->reset();
    }
    return owner;
}

void mixer_ext_return(const void *owner)
{
    if (!g_mixExt) return;
    g_mixExt->reset();
    g_mixExtOwner = owner;
}

static int s_tabRate;
static uint32_t s_envAtk[128];
static uint32_t s_envMul[128];
static uint32_t s_envAtk16[128], s_envMul16[128];
static int32_t s_svfG[176];
static int32_t s_eqGain[25];
static int32_t s_eqLo, s_eqHi;
static uint32_t s_c5Inc;

#define DRV_N 4096
static int16_t s_drvTab[DRV_N + 1];
static int32_t s_drvComp[128];
static void build_drive(void)
{
    static int done;
    if (done) return;
    for (int i = 0; i <= DRV_N; i++) {
        double u = (i - DRV_N / 2) * (4.0 / (DRV_N / 2));
        s_drvTab[i] = (int16_t)(32767.0 * tanh(u));
    }
    for (int d = 0; d < 128; d++) s_drvComp[d] = (int32_t)(32768.0 / sqrt((256 + d * 30) / 256.0));
    done = 1;
}

static void build_tables(uint32_t rate)
{
    build_drive();
    if (s_tabRate == (int)rate) return;
    s_tabRate = (int)rate;
    for (int v = 0; v < 128; v++) {
        double ms = 1.0 * pow(2.0, v / 10.0);
        double n = ms * rate / 1000.0;
        if (n < 1) n = 1;
        s_envAtk[v] = (uint32_t)((double)(1 << 24) / n) + 1;
        s_envMul[v] = (uint32_t)(pow(0.001, 1.0 / n) * (1 << 24));
        double a16 = 16.0 * (1 << 24) / n + 1;
        s_envAtk16[v] = (uint32_t)(a16 > (1 << 24) ? (1 << 24) : a16);
        s_envMul16[v] = (uint32_t)(pow(0.001, 16.0 / n) * (1 << 24));
    }
    for (int i = 0; i < 176; i++) {
        double fc = 30.0 * pow(2.0, i / 12.7);
        if (fc > 0.45 * rate) fc = 0.45 * rate;
        s_svfG[i] = (int32_t)(tan(M_PI * fc / rate) * 65536);
    }
    for (int d = -12; d <= 12; d++) s_eqGain[d + 12] = (int32_t)((pow(10.0, d / 20.0) - 1.0) * 4096);
    s_eqLo = (int32_t)((1.0 - exp(-2.0 * M_PI * 250.0 / rate)) * 32768);
    s_eqHi = (int32_t)((1.0 - exp(-2.0 * M_PI * 2500.0 / rate)) * 32768);
    s_c5Inc = (uint32_t)(261.6256 / rate * 4294967296.0);
}

#define WT_N 14
static const uint8_t k_wtHarm[WT_N] = { 127, 96, 64, 48, 32, 24, 16, 12, 8, 6, 4, 3, 2, 1 };
static int16_t s_wt[2][WT_N][257];
static uint8_t s_wtPick[32][2];
static int s_wtReady;

static void build_wavetables(void)
{
    if (s_wtReady) return;
    s_wtReady = 1;
    for (int w = 0; w < 2; w++)
        for (int t = 0; t < WT_N; t++) {
            int nh = k_wtHarm[t];
            for (int i = 0; i < 256; i++) {
                int64_t acc = 0;
                for (int h = 1; h <= nh; h++) {
                    if (w && !(h & 1)) continue;
                    acc += (int64_t)g_sine256[(h * i) & 255] * (65536 / h);
                }
                int64_t v = -(acc * (w ? 20861 : 10430)) / ((int64_t)1 << 31);
                s_wt[w][t][i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            s_wt[w][t][256] = s_wt[w][t][0];
        }
    for (int b = 0; b < 32; b++)
        for (int m = 0; m < 2; m++) {
            double top = (double)((uint64_t)1 << b) * (m ? 2.0 : 1.5);
            double allow = 2147483648.0 / top;
            int t = WT_N - 1;
            for (int k = 0; k < WT_N; k++)
                if (k_wtHarm[k] <= allow) {
                    t = k;
                    break;
                }
            s_wtPick[b][m] = (uint8_t)t;
        }
}

static inline const int16_t *wt_for(int w, uint32_t inc)
{
    if (inc < 2) return s_wt[w][0];
    int b = 31 - __builtin_clz(inc);
    int m = b ? (int)((inc >> (b - 1)) & 1) : 0;
    return s_wt[w][s_wtPick[b][m]];
}

static uint32_t tick_len_q16(uint32_t rate, int bpm)
{
    uint64_t num = (uint64_t)rate * 60u << 16;
    return (uint32_t)(num / ((uint64_t)engine_clamp_bpm(bpm) * (4u * DSFL_TICKS_PER_STEP)));
}

static const uint16_t k_comb[4] = { 1116, 1188, 1277, 1356 };
static const uint16_t k_ap[2] = { 556, 441 };

void mixer_init(Mixer *m, uint32_t rate)
{
    memset(m, 0, sizeof(*m));
    build_tables(rate);
    build_wavetables();
    m->rate = rate;
    m->synthVoices = 4;
    m->metroLevel = 1;
    m->vibCh = -1;
    m->vibInc = (uint32_t)(5.5 / rate * 4294967296.0);
    m->repeatCh = -1;
    m->xyCut = 175;
    m->xyIdx = -1;
    m->masterQ8 = 200;
    mixer_set_clipper(m, 70, 100);
    m->ownScr = (MixScratch *)calloc(1, sizeof(MixScratch));
    m->scr = m->ownScr;
    m->dlyLen = rate;
    m->dly[0] = (int16_t *)calloc(m->dlyLen, sizeof(int16_t));
    m->dly[1] = (int16_t *)calloc(m->dlyLen, sizeof(int16_t));
    if (!m->dly[0] || !m->dly[1]) {
        free(m->dly[0]);
        free(m->dly[1]);
        m->dly[0] = m->dly[1] = NULL;
        m->dlyLen = 0;
    }

    static int16_t click[1024];
    if (!click[10])
        for (int i = 0; i < 1024; i++) {
            int32_t env = 30000 - i * 29;
            click[i] = (int16_t)((g_sine256[(i * 13) & 255] * env) >> 15);
        }
    m->slot[MIX_METRO].data = click;
    m->slot[MIX_METRO].frames = 1024;
    m->slot[MIX_METRO].rate = 32768;

    uint32_t total = 0;
    for (int s = 0; s < 2; s++) {
        for (int i = 0; i < 4; i++) {
            m->combLen[s][i] = (uint16_t)((k_comb[i] + s * 23) * rate / 44100 / 2);
            total += m->combLen[s][i];
        }
        for (int i = 0; i < 2; i++) {
            m->apLen[s][i] = (uint16_t)((k_ap[i] + s * 23) * rate / 44100 / 2);
            total += m->apLen[s][i];
        }
    }
    m->rbuf = (int16_t *)calloc(total, sizeof(int16_t));
    if (m->rbuf) {
        int16_t *q = m->rbuf;
        for (int s = 0; s < 2; s++) {
            for (int i = 0; i < 4; i++) {
                m->comb[s][i] = q;
                q += m->combLen[s][i];
            }
            for (int i = 0; i < 2; i++) {
                m->ap[s][i] = q;
                q += m->apLen[s][i];
            }
        }
    }
}

void mixer_free(Mixer *m)
{
    free(m->dly[0]);
    free(m->dly[1]);
    m->dly[0] = m->dly[1] = NULL;
    m->dlyLen = 0;
    free(m->rbuf);
    m->rbuf = NULL;
    free(m->ownScr);
    m->ownScr = NULL;
    m->scr = NULL;
}

void mixer_set_sample(Mixer *m, int ch, const int16_t *data, uint32_t frames, uint32_t rate)
{
    if (ch < 0 || ch > MIX_PREVIEW) return;
    for (int i = 0; i < MIX_VOICES; i++)
        if (m->v[i].active && m->v[i].ch == ch) m->v[i].active = 0;
    m->slot[ch].data = (frames >= 2) ? data : NULL;
    m->slot[ch].frames = frames;
    m->slot[ch].rate = rate ? rate : 32000;
}

void mixer_set_zones(Mixer *m, int ch, const MixZone *z, int count)
{
    if (ch < 0 || ch >= DSFL_CHANNELS) return;
    for (int i = 0; i < MIX_VOICES; i++)
        if (m->v[i].active && m->v[i].ch == ch) m->v[i].active = 0;
    if (count > MIX_ZONES) count = MIX_ZONES;
    if (count < 0) count = 0;
    if (count) memcpy(m->zone[ch], z, sizeof(MixZone) * (size_t)count);
    m->zoneCount[ch] = (uint8_t)count;
}

static int ext_key(const Channel *c, int semis)
{
    int k = DSFL_ROOT_KEY + semis + c->pitch;
    return k < 0 ? 0 : k > 127 ? 127 : k;
}

static void ext_off(Mixer *m, ExtNote *e)
{
    const MixExt *x = ext_of(m);
    e->on = 0;
    if (!x) return;
    for (int i = 0; i < MIX_EXT_NOTES; i++)
        if (m->ext[i].on && m->ext[i].key == e->key) return;
    x->noteOff(e->key);
}

static void ext_start(Mixer *m, const Channel *c, int ch, int vel, int semis, uint32_t offAbs, uint32_t left, int hold)
{
    const MixExt *x = ext_of(m);
    if (!x) return;
    int key = ext_key(c, semis);
    ExtNote *e = NULL;
    for (int i = 0; i < MIX_EXT_NOTES && !e; i++)
        if (m->ext[i].on && m->ext[i].key == key) e = &m->ext[i];
    for (int i = 0; i < MIX_EXT_NOTES && !e; i++)
        if (!m->ext[i].on) e = &m->ext[i];
    if (!e) return;
    e->on = 1;
    e->key = (uint8_t)key;
    e->ch = (uint8_t)ch;
    e->hold = (uint8_t)hold;
    e->offAbs = offAbs;
    e->left = left;
    x->noteOn(key, vel > 127 ? 127 : vel < 1 ? 1 : vel);
    if (ch < DSFL_CHANNELS) m->trig[ch]++;
}

static void ext_release(Mixer *m, int ch, int semis)
{
    int key = ext_key(&m->proj->ch[ch], semis);
    for (int i = 0; i < MIX_EXT_NOTES; i++) {
        ExtNote *e = &m->ext[i];
        if (e->on && e->hold && e->ch == ch && e->key == key) ext_off(m, e);
    }
}

static int ext_slide(Mixer *m, int ch, int semis, uint32_t offAbs)
{
    ExtNote *e = NULL;
    for (int i = 0; i < MIX_EXT_NOTES; i++)
        if (m->ext[i].on && m->ext[i].ch == ch) e = &m->ext[i];
    const MixExt *x = ext_of(m);
    if (!e || !x) return 0;
    int key = ext_key(&m->proj->ch[ch], semis), old = e->key;
    if (key == old) return 1;
    e->key = (uint8_t)key;
    x->noteOn(key, 100);
    e->key = (uint8_t)old;
    ext_off(m, e);
    e->on = 1;
    e->key = (uint8_t)key;
    if (offAbs > e->offAbs) e->offAbs = offAbs;
    return 1;
}

void mixer_stop_all(Mixer *m)
{
    const MixExt *x = ext_of(m);
    if (x) x->allOff();
    memset(m->ext, 0, sizeof(m->ext));
    for (int i = 0; i < MIX_VOICES; i++) m->v[i].active = 0;
    m->qTail = m->qHead;
    memset(m->arp, 0, sizeof(m->arp));
    if (m->dlyLen) {
        memset(m->dly[0], 0, m->dlyLen * 2);
        memset(m->dly[1], 0, m->dlyLen * 2);
    }
    if (m->rbuf) {
        for (int s = 0; s < 2; s++) {
            for (int i = 0; i < 4; i++) {
                memset(m->comb[s][i], 0, m->combLen[s][i] * 2);
                m->combLp[s][i] = 0;
            }
            for (int i = 0; i < 2; i++) memset(m->ap[s][i], 0, m->apLen[s][i] * 2);
        }
    }
    m->revTail = 0;
    memset(m->eqs, 0, sizeof(m->eqs));
}

void mixer_start_transport(Mixer *m) { m->tickAccQ16 = 0; }

static void queue(Mixer *m, int ch, int semis, int vel, int kind)
{
    uint8_t h = m->qHead, next = (uint8_t)((h + 1) & 31);
    if (next == m->qTail) return;
    m->q[h] = (uint8_t)ch;
    m->qSemis[h] = (int8_t)semis;
    m->qVel[h] = (uint8_t)vel;
    m->qKind[h] = (uint8_t)kind;
    m->qHead = next;
}

void mixer_preview(Mixer *m, int ch, int semis) { queue(m, ch, semis, 110, 0); }
void mixer_hold(Mixer *m, int ch, int semis, int vel, int on) { queue(m, ch, semis, vel, on ? 1 : 2); }

static int32_t soft_q15(int32_t z)
{
    const int64_t K = 32768;
    if (z >= 3 * K) return 32767;
    int64_t z2 = (int64_t)z * z;
    int64_t y = (int64_t)z * (27 * K * K + z2) / (27 * K * K + 9 * z2);
    return y > 32767 ? 32767 : (int32_t)y;
}

void mixer_set_clipper(Mixer *m, int threshPct, int postPct)
{
    if (threshPct < 5) threshPct = 5;
    if (threshPct > 100) threshPct = 100;
    if (postPct < 0) postPct = 0;
    if (postPct > 100) postPct = 100;
    m->clipThresh = (uint8_t)threshPct;
    m->clipPost = (uint8_t)postPct;
    m->postQ8 = postPct * 256 / 100;
    const int32_t T = threshPct * 32767 / 100;
    for (int i = 0; i <= MIX_CLIP_TAB + 1; i++) {
        int32_t u = i * 32, y;
        if (u <= T || T >= 32767) y = u > 32767 ? 32767 : u;
        else {
            int32_t z = (int32_t)(((int64_t)(u - T) << 15) / (32767 - T));
            y = T + (int32_t)(((int64_t)(32767 - T) * soft_q15(z)) >> 15);
        }
        m->clipTab[i] = (int16_t)(y > 32767 ? 32767 : y);
    }
}

static uint32_t inc_rate(const Mixer *m, uint32_t srcRate, int semis)
{
    uint32_t ratio = engine_pitch_ratio_q16(semis);
    uint32_t inc = (uint32_t)(((uint64_t)srcRate * ratio) / m->rate);
    return inc ? inc : 1;
}

static inline uint32_t fine_inc(uint32_t inc, int cents)
{
    return cents ? (uint32_t)(((uint64_t)inc * (uint32_t)(65536 + cents * 38)) >> 16) : inc;
}

static uint32_t synth_inc(int semis) { return (uint32_t)(((uint64_t)s_c5Inc * engine_pitch_ratio_q16(semis)) >> 16); }

static void pan_gains(int vol127, int pan, int32_t *gl, int32_t *gr)
{
    int pp = pan + 64;
    if (pp < 0) pp = 0;
    if (pp > 127) pp = 127;
    int32_t g = vol127 * 4096 / 127;
    int32_t l = 2 * (127 - pp);
    if (l > 127) l = 127;
    int32_t r = 2 * pp;
    if (r > 127) r = 127;
    *gl = g * l / 127;
    *gr = g * r / 127;
}

static Voice *newest_voice(Mixer *m, int ch)
{
    Voice *best = NULL;
    for (int i = 0; i < MIX_VOICES; i++) {
        Voice *v = &m->v[i];
        if (v->active && v->ch == ch && v->fade == 0 && v->envStage != ENV_RELEASE && (!best || v->born > best->born)) best = v;
    }
    return best;
}

static void release_voice(Voice *v)
{
    if (v->kind == VK_SAMPLE) {
        if (v->fade == 0) {
            v->fadeSh = MIX_REL_SH;
            v->fade = 1 << MIX_REL_SH;
        }
    } else v->envStage = ENV_RELEASE;
}

static Voice *grab_voice(Mixer *m)
{
    Voice *v = NULL;
    for (int i = 0; i < MIX_VOICES && !v; i++)
        if (!m->v[i].active) v = &m->v[i];
    if (!v) {
        int32_t best = 0x7FFFFFFF;
        for (int i = 0; i < MIX_VOICES; i++) {
            Voice *o = &m->v[i];
            if (!o->fade && o->envStage != ENV_RELEASE) continue;
            int32_t lvl = o->fade ? 0 : o->env;
            if (lvl < best) {
                best = lvl;
                v = o;
            }
        }
    }
    if (!v) {
        v = &m->v[0];
        for (int i = 1; i < MIX_VOICES; i++)
            if (m->v[i].born < v->born) v = &m->v[i];
    }
    return v;
}

static Voice *start_voice(Mixer *m, const Project *p, int ch, int vel, int semis, uint32_t offAbs, int choke, uint32_t relSamples)
{
    static const Channel k_preview = { .name = "Preview", .vol = 110, .used = 1, .type = CH_SAMPLER, .kit = KIT_NONE };
    if (ch < 0 || ch > MIX_METRO) return NULL;
    const Channel *c = ch < DSFL_CHANNELS ? &p->ch[ch] : &k_preview;
    if (c->type == CH_SYRUM) {
        ext_start(m, c, ch, vel, semis, offAbs, relSamples, 0);
        return NULL;
    }
    int kind = c->type == CH_SYNTH ? VK_SYNTH : c->type == CH_SAMPLER ? VK_SAMPLE : VK_ROM;
    const MixZone *z = NULL;
    if (kind == VK_SAMPLE && !m->slot[ch].data) return NULL;
    if (kind == VK_ROM) {
        int key = DSFL_ROOT_KEY + semis + c->pitch, n = m->zoneCount[ch];
        if (!n) return NULL;
        z = &m->zone[ch][0];
        for (int i = 0; i < n; i++) {
            const MixZone *q = &m->zone[ch][i];
            if (key >= q->lo && key <= q->hi) {
                z = q;
                break;
            }
            if (abs(key - q->root) < abs(key - z->root)) z = q;
        }
        if (!z->data) return NULL;
    }

    if (choke) {
        for (int i = 0; i < MIX_VOICES; i++) {
            Voice *o = &m->v[i];
            if (o->active && o->ch == ch && o->fade == 0) {
                o->fadeSh = MIX_CHOKE_SH;
                o->fade = 1 << MIX_CHOKE_SH;
            }
        }
    } else if (kind != VK_SAMPLE && m->synthVoices) {
        int n = 0;
        Voice *oldest = NULL;
        for (int i = 0; i < MIX_VOICES; i++) {
            Voice *o = &m->v[i];
            if (!o->active || o->ch != ch || o->fade) continue;
            n++;
            if (!oldest || o->born < oldest->born) oldest = o;
        }
        if (n >= m->synthVoices && oldest) {
            oldest->fadeSh = MIX_CHOKE_SH;
            oldest->fade = 1 << MIX_CHOKE_SH;
        }
    }
    Voice *v = grab_voice(m);
    memset(v, 0, sizeof(*v));
    v->kind = (uint8_t)kind;
    v->ch = (uint8_t)ch;
    v->track = c->mixTrack <= DSFL_MIX_INSERTS ? c->mixTrack : 0;
    v->born = ++m->born;
    v->offAbs = offAbs;
    v->relAt = relSamples;
    v->vel = (uint8_t)(vel > 127 ? 127 : vel < 0 ? 0 : vel);
    v->semis = (int8_t)semis;
    int vol = (c->vol > 127 ? 127 : c->vol) * v->vel / 127;
    pan_gains(vol, c->pan, &v->gainL, &v->gainR);
    if (kind == VK_SAMPLE) {
        v->inc = fine_inc(inc_rate(m, m->slot[ch].rate, semis + c->pitch), c->fine);
        if (c->srcBpm && ch < DSFL_CHANNELS) v->inc = (uint32_t)(((uint64_t)v->inc * p->bpm) / c->srcBpm);
        v->data = m->slot[ch].data;
        v->len = m->slot[ch].frames;
    } else if (kind == VK_ROM) {
        v->inc = fine_inc(inc_rate(m, z->rate, DSFL_ROOT_KEY + semis + c->pitch - z->root), c->fine);
        v->data = z->data;
        v->len = z->frames;
        v->loopStart = z->loopStart;
        v->loopEnd = z->loopEnd;
        v->envStage = ENV_ATTACK;
        if (c->flags & CH_FLAG_BOUNCE) {
            v->env = 1 << 24;
            v->envStage = ENV_SUSTAIN;
        }
    } else {
        v->inc = fine_inc(synth_inc(semis + c->pitch), c->fine);
        v->envStage = ENV_ATTACK;
        v->fIdx = -1;
        v->seed = 0x9E3779B9u ^ v->born;
        v->p2 = v->born * 0x5DEECE6u;
        int oct = (c->prm[SP_OCT2] > 4 ? 4 : c->prm[SP_OCT2]) - 2;
        int cents = (c->prm[SP_DETUNE] - 64) * 50 / 64;
        uint32_t r = (uint32_t)(65536 + cents * 38);
        v->ratio2 = oct >= 0 ? r << oct : r >> -oct;
        v->inc2 = (uint32_t)(((uint64_t)v->inc * v->ratio2) >> 16);
    }
    v->active = 1;
    if (ch < DSFL_CHANNELS) m->trig[ch]++;
    return v;
}

static int arp_on(const Mixer *m, int ch) { return ch < DSFL_CHANNELS && m->proj->ch[ch].arpMode && m->proj->ch[ch].type != CH_SAMPLER; }

static void arp_add(Mixer *m, int ch, int semis, int vel, uint32_t ticks)
{
    __typeof__(m->arp[0]) *a = &m->arp[ch];
    uint32_t exp = ticks == 0xFFFFFFFFu ? 0xFFFFFFFFu : m->freeTick + ticks;
    for (int i = 0; i < a->n; i++)
        if (a->note[i] == semis) {
            if (exp > a->expire[i]) a->expire[i] = exp;
            return;
        }
    if (a->n == 0) {
        a->pos = 0;
        a->dir = 1;
    }
    if (a->n >= 8) return;
    int i = a->n++;
    while (i > 0 && a->note[i - 1] > semis) {
        a->note[i] = a->note[i - 1];
        a->expire[i] = a->expire[i - 1];
        i--;
    }
    a->note[i] = (int8_t)semis;
    a->expire[i] = exp;
    a->vel = (uint8_t)vel;
}

static void arp_remove(Mixer *m, int ch, int semis)
{
    __typeof__(m->arp[0]) *a = &m->arp[ch];
    for (int i = 0; i < a->n; i++)
        if (a->note[i] == semis) {
            for (int k = i; k < a->n - 1; k++) {
                a->note[k] = a->note[k + 1];
                a->expire[k] = a->expire[k + 1];
            }
            a->n--;
            return;
        }
}

static Voice *start_voice(Mixer *m, const Project *p, int ch, int vel, int semis, uint32_t offAbs, int choke, uint32_t relSamples);

static void arp_tick(Mixer *m, const Project *p, int playing, uint32_t at)
{
    for (int ch = 0; ch < p->numChannels; ch++) {
        __typeof__(m->arp[0]) *a = &m->arp[ch];
        if (!a->n) continue;
        for (int i = a->n - 1; i >= 0; i--)
            if (a->expire[i] != 0xFFFFFFFFu && (int32_t)(m->freeTick - a->expire[i]) >= 0) {
                for (int k = i; k < a->n - 1; k++) {
                    a->note[k] = a->note[k + 1];
                    a->expire[k] = a->expire[k + 1];
                }
                a->n--;
            }
        const Channel *c = &p->ch[ch];
        if (!a->n || !c->arpMode) {
            if (!c->arpMode) a->n = 0;
            continue;
        }
        uint32_t R = (uint32_t)engine_arp_ticks(c->arpRate);
        if ((playing ? at : m->freeTick) % R) continue;
        int oct = c->arpOct < 1 ? 1 : c->arpOct > 3 ? 3 : c->arpOct, total = a->n * oct, idx;
        switch (c->arpMode) {
        case ARP_DOWN:
            idx = total - 1 - (a->pos % total);
            a->pos++;
            break;
        case ARP_UPDOWN: {
            int span = total > 1 ? 2 * total - 2 : 1, k = a->pos % span;
            idx = k < total ? k : span - k;
            a->pos++;
            break;
        }
        case ARP_RANDOM:
            m->rng = m->rng * 1664525u + 1013904223u;
            idx = (int)((m->rng >> 16) % (uint32_t)total);
            break;
        default:
            idx = a->pos % total;
            a->pos++;
            break;
        }
        int semis = a->note[idx % a->n] + 12 * (idx / a->n);
        uint32_t len = (uint32_t)(((uint64_t)R * m->tickLenQ16 >> 16) * (c->arpGate < 10 ? 10 : c->arpGate) / 100);
        start_voice(m, p, ch, a->vel, semis, 0, 0, len ? len : 1);
    }
}

static uint32_t step_samples(const Mixer *m) { return (uint32_t)(((uint64_t)DSFL_TICKS_PER_STEP * m->tickLenQ16) >> 16); }

static void ev_hit(void *u, int ch, int vel, int semis)
{
    Mixer *m = (Mixer *)u;
    if (arp_on(m, ch)) {
        arp_add(m, ch, semis, vel, DSFL_TICKS_PER_STEP);
        return;
    }
    int inst = m->proj->ch[ch].type != CH_SAMPLER && m->proj->ch[ch].type != CH_SLICER;
    start_voice(m, m->proj, ch, vel, semis, 0, !inst || (m->proj->ch[ch].flags & CH_FLAG_MONO), inst ? step_samples(m) : 0);
}

static void ev_note(void *u, int ch, int vel, int semis, uint32_t offAbs)
{
    Mixer *m = (Mixer *)u;
    if (arp_on(m, ch)) {
        arp_add(m, ch, semis, vel, offAbs > m->absNow ? offAbs - m->absNow : DSFL_TICKS_PER_STEP);
        return;
    }
    start_voice(m, m->proj, ch, vel, semis, offAbs ? offAbs : 1, (m->proj->ch[ch].flags & CH_FLAG_MONO) != 0, 0);
}

static void ev_slide(void *u, int ch, int semis, uint32_t ticks, uint32_t offAbs)
{
    Mixer *m = (Mixer *)u;
    if (m->proj->ch[ch].type == CH_SYRUM && ext_slide(m, ch, semis, offAbs)) return;
    Voice *v = newest_voice(m, ch);
    if (!v) return;
    int d = semis - v->semis;
    uint32_t target = (uint32_t)(((uint64_t)(v->glideLeft ? (uint32_t)((int32_t)v->inc + v->incStep * (int32_t)v->glideLeft) : v->inc) *
                                         engine_pitch_ratio_q16(d)) >>
                                 16);
    v->semis = (int8_t)semis;
    uint32_t samples = (uint32_t)(((uint64_t)ticks * m->tickLenQ16) >> 16);
    if (samples < 1) samples = 1;
    v->incStep = ((int32_t)target - (int32_t)v->inc) / (int32_t)samples;
    v->glideLeft = samples;
    if (v->offAbs && offAbs > v->offAbs) v->offAbs = offAbs;
}

static void ev_beat(void *u, int accent)
{
    Mixer *m = (Mixer *)u;
    static const uint8_t vel[3][2] = { { 45, 65 }, { 80, 120 }, { 110, 127 } };
    int l = m->metroLevel > 2 ? 1 : m->metroLevel;
    start_voice(m, m->proj, MIX_METRO, vel[l][accent], accent ? 7 : 0, 0, 1, 0);
}

static void ev_audio(void *u, int ch, uint32_t offsetTicks, uint32_t offAbs)
{
    Mixer *m = (Mixer *)u;
    if (m->proj->ch[ch].type != CH_SAMPLER) return;
    Voice *v = start_voice(m, m->proj, ch, 100, 0, offAbs, 1, 0);
    if (!v || !offsetTicks) return;
    uint64_t outSamples = ((uint64_t)offsetTicks * m->tickLenQ16) >> 16;
    uint64_t src = (outSamples * v->inc) >> 16;
    if (src >= v->len) v->active = 0;
    else v->idx = (uint32_t)src;
}

HOT static void mix_voice(Voice *v, int32_t *aL, int32_t *aR, uint32_t n)
{
    const int16_t *d = v->data;
    uint32_t idx = v->idx, frac = v->frac, inc = v->inc, len = v->len;
    int32_t gL = v->gainL, gR = v->gainR, fade = v->fade;
    uint32_t glide = v->glideLeft;

    if (!fade && !glide && n) {
        uint64_t last = (uint64_t)idx + (((uint64_t)frac + (uint64_t)inc * (n - 1)) >> 16);
        if (last + 1 < len) {
            if (inc == 0x10000 && !frac) {
                const int16_t *p = d + idx;
                for (uint32_t i = 0; i < n; i++) {
                    int32_t s = p[i];
                    aL[i] += (s * gL) >> 12;
                    aR[i] += (s * gR) >> 12;
                }
                v->idx = idx + n;
                return;
            }
            uint32_t fi = inc & 0xFFFF, ii = inc >> 16;
            for (uint32_t i = 0; i < n; i++) {
                int32_t s0 = d[idx], s1 = d[idx + 1];
                int32_t s = s0 + (((s1 - s0) * (int32_t)(frac >> 2)) >> 14);
                aL[i] += (s * gL) >> 12;
                aR[i] += (s * gR) >> 12;
                frac += fi;
                idx += ii + (frac >> 16);
                frac &= 0xFFFF;
            }
            v->idx = idx;
            v->frac = frac;
            return;
        }
    }

    for (uint32_t i = 0; i < n; i++) {
        if (idx >= len) {
            v->active = 0;
            break;
        }
        int32_t s0 = d[idx];
        int32_t s1 = (idx + 1 < len) ? d[idx + 1] : 0;
        int32_t s = s0 + (((s1 - s0) * (int32_t)(frac >> 2)) >> 14);
        if (fade) {
            s = (s * fade) >> v->fadeSh;
            if (--fade == 0) {
                v->active = 0;
                break;
            }
        }
        aL[i] += (s * gL) >> 12;
        aR[i] += (s * gR) >> 12;
        if (glide) {
            inc = (uint32_t)((int32_t)inc + v->incStep);
            glide--;
        }
        frac += inc & 0xFFFF;
        idx += (inc >> 16) + (frac >> 16);
        frac &= 0xFFFF;
    }
    v->idx = idx;
    v->frac = frac;
    v->fade = fade;
    v->inc = inc;
    v->glideLeft = glide;
}

static inline int32_t env_block(Voice *v, const uint8_t *prm)
{
    int32_t e = v->env, sus = prm[SP_SUS] * 132104;
    switch (v->envStage) {
    case ENV_ATTACK:
        e += (int32_t)s_envAtk16[prm[SP_ATK]];
        if (e >= (1 << 24)) {
            e = 1 << 24;
            v->envStage = ENV_DECAY;
        }
        break;
    case ENV_DECAY:
        e = sus + (int32_t)(((int64_t)(e - sus) * s_envMul16[prm[SP_DEC]]) >> 24);
        if (e - sus < 4096) {
            e = sus;
            v->envStage = ENV_SUSTAIN;
        }
        break;
    case ENV_SUSTAIN: e = sus; break;
    case ENV_RELEASE:
        e = (int32_t)(((int64_t)e * s_envMul16[prm[SP_REL]]) >> 24);
        if (e < 16777) {
            v->envStage = ENV_DONE;
            v->env = 0;
            return -1;
        }
        break;
    default: return -1;
    }
    v->env = e;
    return e;
}

static inline void auto_release(Voice *v, uint32_t bn)
{
    if (!v->relAt) return;
    if (v->relAt > bn) v->relAt -= bn;
    else {
        v->relAt = 0;
        if (v->envStage < ENV_RELEASE) v->envStage = ENV_RELEASE;
    }
}

HOT static void mix_rom(Voice *v, const Channel *c, int32_t *aL, int32_t *aR, uint32_t n)
{
    const int16_t *d = v->data;
    uint32_t idx = v->idx, frac = v->frac, inc = v->inc, len = v->len;
    uint32_t ls = v->loopStart, le = v->loopEnd;
    int loop = le > ls + 16 && le <= len;
    int32_t gL = v->gainL, gR = v->gainR, fade = v->fade, lp = v->lp;
    int32_t bright = 2048 + c->prm[SP_CUT] * 240;
    if (c->prm[SP_CUT] >= 127) bright = 32768;
    for (uint32_t i = 0; i < n; i += 16) {
        uint32_t bn = n - i < 16 ? n - i : 16;
        auto_release(v, bn);
        int32_t e0 = v->env >> 9, e1 = env_block(v, c->prm), done = e1 < 0;
        int32_t eq = e0, de = ((done ? 0 : e1 >> 9) - e0) >> 4;
        uint32_t lastIdx = idx + ((frac + inc * (bn - 1)) >> 16);
        if (!fade && inc < 0x1000000 && (loop ? (idx < le && lastIdx + 1 < le) : (lastIdx + 1 < len))) {
            uint32_t fi = inc & 0xFFFF, ii = inc >> 16;
            for (uint32_t j = i; j < i + bn; j++) {
                int32_t s0 = d[idx], s1 = d[idx + 1];
                int32_t s = s0 + (((s1 - s0) * (int32_t)(frac >> 2)) >> 14);
                lp += ((s - lp) * bright) >> 15;
                eq += de;
                s = (lp * eq) >> 15;
                aL[j] += (s * gL) >> 12;
                aR[j] += (s * gR) >> 12;
                frac += fi;
                idx += ii + (frac >> 16);
                frac &= 0xFFFF;
            }
        } else
            for (uint32_t j = i; j < i + bn; j++) {
                if (loop) {
                    if (idx >= le) idx -= (le - ls);
                } else if (idx >= len) {
                    v->active = 0;
                    goto out;
                }
                int32_t s0 = d[idx], s1 = (idx + 1 < len) ? d[idx + 1] : (loop ? d[ls] : 0);
                int32_t s = s0 + (((s1 - s0) * (int32_t)(frac >> 2)) >> 14);
                lp += ((s - lp) * bright) >> 15;
                eq += de;
                s = (lp * eq) >> 15;
                if (fade) {
                    s = (s * fade) >> v->fadeSh;
                    if (--fade == 0) {
                        v->active = 0;
                        goto out;
                    }
                }
                aL[j] += (s * gL) >> 12;
                aR[j] += (s * gR) >> 12;
                frac += inc & 0xFFFF;
                idx += (inc >> 16) + (frac >> 16);
                frac &= 0xFFFF;
            }
        if (v->glideLeft) {
            uint32_t k = v->glideLeft < bn ? v->glideLeft : bn;
            inc = (uint32_t)((int32_t)inc + v->incStep * (int32_t)k);
            v->glideLeft -= k;
        }
        if (done) {
            v->active = 0;
            break;
        }
    }
out:
    v->idx = idx;
    v->frac = frac;
    v->fade = fade;
    v->lp = lp;
    v->inc = inc;
}

static inline void osc_block(int wave, uint32_t *pp, uint32_t inc, int32_t *o, uint32_t n, uint32_t *seed, int32_t gain)
{
    uint32_t p = *pp;
    switch (wave) {
    case 0:
    case 1: {
        const int16_t *tb = wt_for(wave, inc);
        int sh = wave ? 7 : 6;
        for (uint32_t j = 0; j < n; j++, p += inc) {
            uint32_t i = p >> 24;
            int32_t a = tb[i], b = tb[i + 1];
            o[j] += ((a + (((b - a) * (int32_t)((p >> 8) & 0xFFFF)) >> 16)) * gain) >> sh;
        }
        break;
    }
    case 2:
        for (uint32_t j = 0; j < n; j++, p += inc) {
            int32_t t = (int32_t)(p >> 15);
            o[j] += ((t < 65536 ? t - 32768 : 98303 - t) * gain) >> 7;
        }
        break;
    case 3:
        for (uint32_t j = 0; j < n; j++, p += inc) {
            uint32_t i = p >> 24;
            int32_t a = g_sine256[i], b = g_sine256[(i + 1) & 255];
            o[j] += ((a + (((b - a) * (int32_t)((p >> 8) & 0xFFFF)) >> 16)) * gain) >> 7;
        }
        break;
    default: {
        uint32_t s = *seed;
        for (uint32_t j = 0; j < n; j++, p += inc) {
            s = s * 1664525u + 1013904223u;
            o[j] += (((int16_t)(s >> 16) >> 1) * gain) >> 7;
        }
        *seed = s;
    } break;
    }
    *pp = p;
}

HOT static void mix_synth(Voice *v, const Channel *c, int32_t *aL, int32_t *aR, uint32_t n)
{
    const uint8_t *prm = c->prm;
    int w1 = prm[SP_OSC1], w2 = prm[SP_OSC2];
    int32_t mix = prm[SP_MIX];
    int64_t k = 131072 - (int64_t)prm[SP_RES] * 1000;
    int32_t ic1 = v->low, ic2 = v->band;
    int32_t gL = v->gainL, gR = v->gainR, fade = v->fade;
    uint32_t inc = v->inc, inc2 = v->inc2;
    int32_t o[16];
    for (uint32_t i = 0; i < n; i += 16) {
        uint32_t bn = n - i < 16 ? n - i : 16;
        int idx = prm[SP_CUT] + (int)(((int64_t)v->env * prm[SP_ENV]) >> 24);
        idx = (idx * 11) >> 3;
        if (idx > 175) idx = 175;
        idx |= prm[SP_RES] << 8;
        if (idx != v->fIdx) {
            v->fIdx = (int16_t)idx;
            int64_t g = s_svfG[idx & 255];
            int64_t den = 65536 + ((g * ((g + k))) >> 16);
            int64_t a1 = ((int64_t)1 << 32) / den;
            v->fa1 = (int32_t)a1;
            v->fa2 = (int32_t)((g * a1) >> 16);
            v->fa3 = (int32_t)((g * v->fa2) >> 16);
        }
        if (v->glideLeft) {
            uint32_t kk = v->glideLeft < bn ? v->glideLeft : bn;
            inc = (uint32_t)((int32_t)inc + v->incStep * (int32_t)kk);
            v->glideLeft -= kk;
            inc2 = (uint32_t)(((uint64_t)inc * v->ratio2) >> 16);
        }
        auto_release(v, bn);
        int32_t e0 = v->env >> 9, e1 = env_block(v, prm), done = e1 < 0;
        int32_t eq = e0, de = ((done ? 0 : e1 >> 9) - e0) >> 4;
        memset(o, 0, sizeof(o));
        osc_block(w1, &v->p1, inc, o, bn, &v->seed, 40);
        if (mix) osc_block(w2, &v->p2, inc2, o, bn, &v->seed, (mix * 40) >> 7);
        int64_t a1 = v->fa1, a2 = v->fa2, a3 = v->fa3;
        for (uint32_t j = 0; j < bn; j++) {
            int32_t v3 = o[j] - ic2;
            int32_t v1 = (int32_t)((a1 * ic1 + a2 * v3) >> 16);
            int32_t v2 = ic2 + (int32_t)((a2 * ic1 + a3 * v3) >> 16);
            ic1 = 2 * v1 - ic1;
            ic2 = 2 * v2 - ic2;
            o[j] = v2;
        }
        if (!fade) {
            int32_t *pl = aL + i, *pr = aR + i;
            for (uint32_t j = 0; j < bn; j++) {
                eq += de;
                int32_t s = ((o[j] >> 1) * eq) >> 14;
                if (s > 65535) s = 65535;
                else if (s < -65535) s = -65535;
                pl[j] += (s * gL) >> 12;
                pr[j] += (s * gR) >> 12;
            }
        } else
            for (uint32_t j = 0; j < bn; j++) {
                eq += de;
                int32_t s = ((o[j] >> 1) * eq) >> 14;
                if (s > 65535) s = 65535;
                else if (s < -65535) s = -65535;
                s = (s * fade) >> v->fadeSh;
                if (--fade == 0) {
                    v->active = 0;
                    goto out;
                }
                aL[i + j] += (s * gL) >> 12;
                aR[i + j] += (s * gR) >> 12;
            }
        if (done) {
            v->active = 0;
            break;
        }
    }
out:
    v->low = ic1;
    v->band = ic2;
    v->inc = inc;
    v->inc2 = inc2;
    v->fade = fade;
}

static inline int16_t clip_one(const Mixer *m, int32_t x)
{
    int32_t a = x < 0 ? -x : x, y;
    if (a >= MIX_CLIP_TAB * 32) y = m->clipTab[MIX_CLIP_TAB];
    else {
        int32_t i = a >> 5, f = a & 31;
        y = m->clipTab[i] + (((m->clipTab[i + 1] - m->clipTab[i]) * f) >> 5);
    }
    y = (y * m->postQ8) >> 8;
    if (y > 32767) y = 32767;
    return (int16_t)(x < 0 ? -y : y);
}

static inline uint16_t absu(int32_t x)
{
    if (x < 0) x = -x;
    return (uint16_t)(x > 32767 ? 32767 : x);
}
static inline int16_t sat16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); }

HOT static void eq_track(Mixer *m, const MixTrack *t, int k, int32_t *buf, int side, uint32_t n)
{
    int32_t gl = s_eqGain[t->eq[0] + 12], gm = s_eqGain[t->eq[1] + 12], gh = s_eqGain[t->eq[2] + 12];
    int32_t lo = m->eqs[k][side][0], hp = m->eqs[k][side][1];
    for (uint32_t i = 0; i < n; i++) {
        int32_t x = buf[i];
        lo += (int32_t)(((int64_t)(x - lo) * s_eqLo) >> 15);
        hp += (int32_t)(((int64_t)(x - hp) * s_eqHi) >> 15);
        int32_t low = lo, mid = hp - lo, high = x - hp;
        buf[i] = x + (int32_t)(((int64_t)low * gl + (int64_t)mid * gm + (int64_t)high * gh) >> 12);
    }
    m->eqs[k][side][0] = lo;
    m->eqs[k][side][1] = hp;
}

HOT static void reverb(Mixer *m, const Project *p, uint32_t n)
{
    int32_t fb = 23000 + (p->revSize > 100 ? 100 : p->revSize) * 92;
    int32_t damp = 1600 + (p->revDamp > 100 ? 100 : p->revDamp) * 180;
    int32_t nd = 32768 - (int32_t)(((int64_t)damp * damp) >> 15);
    MixScratch *S = m->scr;
    int32_t *dec = S->trk[1] + MIX_CHUNK / 2, *acc = S->trk[0], *xs[2] = { S->trk[0] + MIX_CHUNK / 2, S->trk[1] };
    const int32_t *rs = S->rsend;
    uint32_t nk = 0;
    int ph = m->revPh;
    int32_t hold = m->revIn;
    for (uint32_t i = 0; i < n; i++) {
        if (!ph) {
            hold = rs[i];
            ph = 1;
        } else {
            dec[nk++] = (hold + rs[i]) >> 4;
            ph = 0;
        }
    }
    m->revIn = hold;
    memset(acc, 0, nk * 4);
    for (int c = 0; c < 4; c++) {
        int16_t *bf = m->comb[0][c];
        uint32_t pos = m->combPos[0][c], len = m->combLen[0][c];
        int32_t lp = m->combLp[0][c];
        for (uint32_t k = 0; k < nk; k++) {
            int32_t y = bf[pos];
            lp += ((y - lp) * nd) >> 15;
            bf[pos] = sat16(dec[k] + ((lp * fb) >> 15));
            if (++pos >= len) pos = 0;
            acc[k] += y;
        }
        m->combPos[0][c] = (uint16_t)pos;
        m->combLp[0][c] = lp;
    }
    for (int s = 0; s < 2; s++) {
        int32_t *x = xs[s];
        memcpy(x, acc, nk * 4);
        for (int k2 = 0; k2 < 2; k2++) {
            int16_t *bf = m->ap[s][k2];
            uint32_t pos = m->apPos[s][k2], len = m->apLen[s][k2];
            for (uint32_t k = 0; k < nk; k++) {
                int32_t bo = bf[pos];
                bf[pos] = sat16(x[k] + (bo >> 1));
                x[k] = bo - x[k];
                if (++pos >= len) pos = 0;
            }
            m->apPos[s][k2] = (uint16_t)pos;
        }
    }
    for (int s = 0; s < 2; s++) {
        int32_t *ms = S->mst[s], *x = xs[s], prev = m->revPrev[s], cur = m->revCur[s];
        uint32_t k = 0;
        int q = m->revPh;
        for (uint32_t i = 0; i < n; i++) {
            if (!q) {
                ms[i] += ((prev + cur) >> 1) >> 1;
                q = 1;
            } else {
                ms[i] += cur >> 1;
                prev = cur;
                cur = x[k++];
                q = 0;
            }
        }
        m->revPrev[s] = prev;
        m->revCur[s] = cur;
    }
    m->revPh = (uint8_t)ph;
}

static inline __attribute__((always_inline)) void insert_body(Mixer *m, MixScratch *S, int k, const int32_t *l, const int32_t *r,
        int32_t gl, int32_t gr, int32_t sg, int32_t rg, uint32_t n, int doS, int doR, int meter)
{
    uint16_t pl = m->peak[k][0], pr = m->peak[k][1];
    int32_t *ml = S->mst[0], *mr = S->mst[1];
    for (uint32_t i = 0; i < n; i++) {
        int32_t a = (int32_t)(((int64_t)l[i] * gl) >> 12), b = (int32_t)(((int64_t)r[i] * gr) >> 12);
        ml[i] += a;
        mr[i] += b;
        if (doS) {
            S->send[0][i] += (a * sg) >> 7;
            S->send[1][i] += (b * sg) >> 7;
        }
        if (doR) S->rsend[i] += ((a + b) * rg) >> 8;
        if (meter) {
            uint16_t ua = absu(a), ub = absu(b);
            if (ua > pl) pl = ua;
            if (ub > pr) pr = ub;
        }
    }
    if (meter) {
        m->peak[k][0] = pl;
        m->peak[k][1] = pr;
    }
}

static void drive_add(int32_t *dst, const int32_t *src, uint32_t n, int drive)
{
    drive &= 127;
    int32_t g = 256 + drive * 30;
    int32_t comp = s_drvComp[drive];
    for (uint32_t i = 0; i < n; i++) {
        int32_t u = (src[i] * g) >> 8;
        u = u > 131071 ? 131071 : u < -131071 ? -131071 : u;
        uint32_t x = (uint32_t)(u + 131072);
        uint32_t k = x >> 6, f = x & 63;
        int32_t y = s_drvTab[k] + (((s_drvTab[k + 1] - s_drvTab[k]) * (int32_t)f) >> 6);
        dst[i] += (y * comp) >> 15;
    }
}

static void duck_apply(Mixer *m, const MixTrack *mt, int k, int32_t *l, int32_t *r, uint32_t n, int apply)
{
    int src = mt->duckSrc - 1;
    if (src < 0 || src >= DSFL_CHANNELS || !mt->duckAmt) {
        m->duckEnv[k] = 0;
        return;
    }
    uint8_t hits = m->trig[src];
    if (hits != m->duckSeen[k]) {
        m->duckSeen[k] = hits;
        m->duckAtk[k] = 1;
    }
    int32_t e = m->duckEnv[k], amt = mt->duckAmt;
    int32_t atkStep = (int32_t)(32768u * 16u / (m->rate / 500u + 1));
    uint32_t mul = s_envMul16[mt->duckRel > 127 ? 127 : mt->duckRel];
    for (uint32_t i = 0; i < n; i += 16) {
        uint32_t bn = n - i < 16 ? n - i : 16;
        int32_t e0 = e;
        if (m->duckAtk[k]) {
            e += atkStep;
            if (e >= 32767) {
                e = 32767;
                m->duckAtk[k] = 0;
            }
        } else e = (int32_t)(((int64_t)e * mul) >> 24);
        if (!apply) continue;
        int32_t g0 = 32768 - ((e0 * amt) >> 7), g1 = 32768 - ((e * amt) >> 7);
        for (uint32_t j = 0; j < bn; j++) {
            int32_t g = g0 + (((g1 - g0) * (int32_t)j) >> 4);
            l[i + j] = (int32_t)(((int64_t)l[i + j] * g) >> 15);
            r[i + j] = (int32_t)(((int64_t)r[i + j] * g) >> 15);
        }
    }
    m->duckEnv[k] = e;
}

HOT static void insert_out(
        Mixer *m, MixScratch *S, int k, const int32_t *l, const int32_t *r, int32_t gl, int32_t gr, int32_t sg, int32_t rg, uint32_t n)
{
    int mt = m->trackMeters;
    if (!sg && !rg) {
        if (mt) insert_body(m, S, k, l, r, gl, gr, 0, 0, n, 0, 0, 1);
        else insert_body(m, S, k, l, r, gl, gr, 0, 0, n, 0, 0, 0);
    } else if (sg && !rg) insert_body(m, S, k, l, r, gl, gr, sg, 0, n, 1, 0, mt);
    else if (!sg) insert_body(m, S, k, l, r, gl, gr, 0, rg, n, 0, 1, mt);
    else insert_body(m, S, k, l, r, gl, gr, sg, rg, n, 1, 1, mt);
}

static void regain(Mixer *m, const Project *p)
{
    for (int i = 0; i < MIX_VOICES; i++) {
        Voice *v = &m->v[i];
        if (!v->active || v->ch >= DSFL_CHANNELS) continue;
        const Channel *c = &p->ch[v->ch];
        int vol = (c->vol > 127 ? 127 : c->vol) * v->vel / 127;
        pan_gains(vol, c->pan, &v->gainL, &v->gainR);
    }
}

HOT void mixer_render(Mixer *m, const Project *p, Transport *t, int16_t *out, uint32_t frames)
{
    SeqOut so = { ev_hit, ev_note, ev_slide, m, ev_audio, ev_beat };
    m->proj = p;

    if (p->bpm != m->lastBpm || m->tickLenQ16 == 0) {
        m->tickLenQ16 = tick_len_q16(m->rate, p->bpm);
        m->lastBpm = p->bpm;
        if (m->tickAccQ16 > m->tickLenQ16) m->tickAccQ16 = m->tickLenQ16;
    }
    while (m->qTail != m->qHead) {
        uint8_t i = m->qTail;
        int ch = m->q[i], semis = m->qSemis[i], kind = m->qKind[i];
        if (ch <= MIX_PREVIEW) {
            int inst = ch < DSFL_CHANNELS && p->ch[ch].type != CH_SAMPLER && p->ch[ch].type != CH_SLICER;
            if (kind == 0) {
                if (inst && arp_on(m, ch)) arp_add(m, ch, semis, m->qVel[i], 96);
                else start_voice(m, p, ch, m->qVel[i], semis, 0, !inst, inst ? m->rate * 2 / 5 : 0);
            } else if (kind == 1) {
                if (inst && arp_on(m, ch)) arp_add(m, ch, semis, m->qVel[i], 0xFFFFFFFFu);
                else if (ch < DSFL_CHANNELS && p->ch[ch].type == CH_SYRUM) ext_start(m, &p->ch[ch], ch, m->qVel[i], semis, 0, 0, 1);
                else {
                    Voice *v = start_voice(m, p, ch, m->qVel[i], semis, 0, !inst, 0);
                    if (v) v->hold = 1;
                }
            } else {
                if (ch < DSFL_CHANNELS) {
                    arp_remove(m, ch, semis);
                    ext_release(m, ch, semis);
                }
                for (int k = 0; k < MIX_VOICES; k++) {
                    Voice *v = &m->v[k];
                    if (v->active && v->hold && v->ch == ch && v->semis == semis) {
                        v->hold = 0;
                        release_voice(v);
                    }
                }
            }
        }
        m->qTail = (uint8_t)((i + 1) & 31);
    }

    int32_t trkGL[MIX_TRACKS], trkGR[MIX_TRACKS];
    for (int k = 0; k < MIX_TRACKS; k++) {
        int vol = engine_mix_audible(p, k) ? (p->mix[k].vol > 127 ? 127 : p->mix[k].vol) : 0;
        pan_gains(vol, k ? p->mix[k].pan : 0, &trkGL[k], &trkGR[k]);
        trkGL[k] = trkGL[k] * 127 / 100;
        trkGR[k] = trkGR[k] * 127 / 100;
    }

    int clipped = 0;
    const int32_t T = m->clipThresh * 327;
    while (frames > 0) {
        while (m->tickAccQ16 < 0x10000) {
            m->absNow = t->abs;
            uint32_t abs0 = t->abs;
            transport_tick(t, p, &so);
            if (t->abs != abs0 && p->songMode && (auto_apply((Project *)p, t->pos) & AUTO_CH_GAIN)) regain(m, p);
            m->freeTick++;
            arp_tick(m, p, t->playing, t->abs - 1);
            if (m->repeatCh >= 0 && m->repeatTicks) {
                uint32_t at = t->playing ? t->abs - 1 : m->freeTick;
                if (at % m->repeatTicks == 0 && m->repeatCh < p->numChannels) ev_hit(m, m->repeatCh, m->repeatVel, 0);
            }
            if (t->playing) {
                for (int i = 0; i < MIX_VOICES; i++) {
                    Voice *v = &m->v[i];
                    if (v->active && v->offAbs && v->fade == 0 && v->envStage < ENV_RELEASE && t->abs >= v->offAbs) release_voice(v);
                }
                for (int i = 0; i < MIX_EXT_NOTES; i++) {
                    ExtNote *e = &m->ext[i];
                    if (e->on && !e->hold && e->offAbs && t->abs >= e->offAbs) ext_off(m, e);
                }
            }
            m->tickAccQ16 += m->tickLenQ16;
        }
        uint32_t n = m->tickAccQ16 >> 16;
        if (n > frames) n = frames;
        if (n > MIX_CHUNK) n = MIX_CHUNK;

        MixScratch *S = m->scr;
        uint32_t c0 = m->clock ? m->clock() : 0, c1, c2;
        memset(S->mst, 0, sizeof(S->mst[0][0]) * n);
        memset(S->mst[1], 0, sizeof(S->mst[1][0]) * n);
        memset(S->send[0], 0, n * 4);
        memset(S->send[1], 0, n * 4);
        memset(S->rsend, 0, n * 4);

        if (m->vibCh >= 0 || m->vibDepth) {
            m->vibPhase += n * m->vibInc;
            int32_t frac = (g_sine256[m->vibPhase >> 24] * (int32_t)m->vibDepth * 38) >> 15;
            for (int i = 0; i < MIX_VOICES; i++) {
                Voice *v = &m->v[i];
                if (!v->active) continue;
                if (v->hold && v->ch == m->vibCh && m->vibDepth) {
                    if (!v->vibBase) v->vibBase = v->inc;
                    v->inc = v->vibBase + (uint32_t)(((int64_t)v->vibBase * frac) >> 16);
                } else if (v->vibBase) {
                    v->inc = v->vibBase;
                    v->vibBase = 0;
                } else continue;
                if (v->kind == VK_SYNTH) v->inc2 = (uint32_t)(((uint64_t)v->inc * v->ratio2) >> 16);
            }
        }

        uint32_t busy = 0;
        int act = 0;
        for (int i = 0; i < MIX_VOICES; i++)
            if (m->v[i].active) {
                busy |= 1u << m->v[i].track;
                act++;
            }
        const MixExt *X = ext_of(m);
        int extCh = X ? mixer_ext_channel(p) : -1, extTrack = -1;
        if (X && extCh < 0) {
            int held = 0;
            for (int i = 0; i < MIX_EXT_NOTES; i++) held |= m->ext[i].on;
            if (held || X->busy()) {
                memset(m->ext, 0, sizeof(m->ext));
                X->reset();
            }
        }
        if (X) {
            for (int i = 0; i < MIX_EXT_NOTES; i++) {
                ExtNote *e = &m->ext[i];
                if (!e->on) continue;
                act++;
                if (e->left) {
                    if (e->left > n) e->left -= n;
                    else ext_off(m, e);
                }
            }
            if (extCh >= 0 && X->busy()) {
                extTrack = p->ch[extCh].mixTrack <= DSFL_MIX_INSERTS ? p->ch[extCh].mixTrack : 0;
                busy |= 1u << extTrack;
            }
        }
        m->activeVoices = (uint8_t)act;

        int anyRev = 0, anySend = 0;
        uint32_t tFx = 0, ducked = 0;
        for (int k = 0; k < MIX_TRACKS; k++) {
            if (!(busy & (1u << k))) continue;
            int32_t *l = k ? S->trk[0] : S->mst[0], *r = k ? S->trk[1] : S->mst[1];
            if (k) {
                memset(l, 0, n * 4);
                memset(r, 0, n * 4);
            }
            uint32_t driven = 0;
            for (int i = 0; i < MIX_VOICES; i++) {
                Voice *v = &m->v[i];
                if (!v->active || v->track != k) continue;
                const Channel *c = v->ch < DSFL_CHANNELS ? &p->ch[v->ch] : NULL;
                if (c && c->drive) {
                    driven |= 1u << v->ch;
                    continue;
                }
                if (v->kind == VK_SYNTH && c) mix_synth(v, c, l, r, n);
                else if (v->kind == VK_ROM && c) mix_rom(v, c, l, r, n);
                else mix_voice(v, l, r, n);
            }
            if (k == extTrack) {
                const Channel *c = &p->ch[extCh];
                X->render(m->extBuf, n);
                if (engine_channel_audible(p, extCh)) {
                    int32_t gl, gr;
                    pan_gains(c->vol > 127 ? 127 : c->vol, c->pan, &gl, &gr);
                    int32_t *dl = l, *dr = r;
                    if (c->drive) {
                        memset(S->drv[0], 0, n * 4);
                        memset(S->drv[1], 0, n * 4);
                        dl = S->drv[0];
                        dr = S->drv[1];
                    }
                    for (uint32_t i = 0; i < n; i++) {
                        dl[i] += (m->extBuf[2 * i] * gl) >> 12;
                        dr[i] += (m->extBuf[2 * i + 1] * gr) >> 12;
                    }
                    if (c->drive) {
                        drive_add(l, S->drv[0], n, c->drive);
                        drive_add(r, S->drv[1], n, c->drive);
                    }
                }
            }
            while (driven) {
                int ch = __builtin_ctz(driven);
                driven &= driven - 1;
                const Channel *c = &p->ch[ch];
                memset(S->drv[0], 0, n * 4);
                memset(S->drv[1], 0, n * 4);
                for (int i = 0; i < MIX_VOICES; i++) {
                    Voice *v = &m->v[i];
                    if (!v->active || v->track != k || v->ch != ch) continue;
                    if (v->kind == VK_SYNTH) mix_synth(v, c, S->drv[0], S->drv[1], n);
                    else if (v->kind == VK_ROM) mix_rom(v, c, S->drv[0], S->drv[1], n);
                    else mix_voice(v, S->drv[0], S->drv[1], n);
                }
                drive_add(l, S->drv[0], n, c->drive);
                drive_add(r, S->drv[1], n, c->drive);
            }
            if (!k) continue;
            uint32_t f0 = m->clock ? m->clock() : 0;
            const MixTrack *mt = &p->mix[k];
            if (mt->eq[0] || mt->eq[1] || mt->eq[2]) {
                eq_track(m, mt, k, l, 0, n);
                eq_track(m, mt, k, r, 1, n);
            }
            if (mt->duckSrc) {
                duck_apply(m, mt, k, l, r, n, 1);
                ducked |= 1u << k;
            }
            int32_t gl = trkGL[k], gr = trkGR[k];
            int aud = engine_mix_audible(p, k);
            int32_t sg = aud ? mt->send : 0, rg = (aud && m->rbuf) ? mt->rev : 0;
            if (sg) anySend = 1;
            if (rg) anyRev = 1;
            insert_out(m, S, k, l, r, gl, gr, sg, rg, n);
            if (m->clock) tFx += (uint16_t)(m->clock() - f0);
        }
        for (int k = 1; k < MIX_TRACKS; k++)
            if (p->mix[k].duckSrc && !(ducked & (1u << k))) duck_apply(m, &p->mix[k], k, NULL, NULL, n, 0);
        c1 = m->clock ? m->clock() : 0;

        if (m->xyOn && m->xyThrow) {
            int32_t tg = m->xyThrow;
            for (uint32_t i = 0; i < n; i++) {
                int32_t a = S->mst[0][i], b = S->mst[1][i];
                S->send[0][i] += (a * tg) >> 7;
                S->send[1][i] += (b * tg) >> 7;
                if (m->rbuf) S->rsend[i] += ((a + b) * tg) >> 8;
            }
            anySend = 1;
            if (m->rbuf) anyRev = 1;
        }
        if (anyRev) m->revTail = m->rate * 4;
        if (anySend) m->dlyTail = m->rate * 6;
        if (m->revTail && m->rbuf) {
            reverb(m, p, n);
            m->revTail = m->revTail > n ? m->revTail - n : 0;
        }

        if (m->dlyLen && m->dlyTail) {
            if (m->dlyTail > n) m->dlyTail -= n;
            else {
                m->dlyTail = 0;
                memset(m->dly[0], 0, m->dlyLen * 2);
                memset(m->dly[1], 0, m->dlyLen * 2);
            }
            uint32_t D = (uint32_t)(((uint64_t)engine_delay_ticks(p->delayTime) * m->tickLenQ16) >> 16);
            if (D >= m->dlyLen) D = m->dlyLen - 1;
            if (D < 1) D = 1;
            int32_t fb = (p->delayFb > 90 ? 90 : p->delayFb) * 256 / 100;
            uint32_t pos = m->dlyPos, len = m->dlyLen;
            int16_t *dl = m->dly[0], *dr = m->dly[1];
            for (uint32_t i = 0; i < n; i++) {
                uint32_t rd = pos >= D ? pos - D : pos + len - D;
                int32_t yl = dl[rd], yr = dr[rd];
                int32_t wl = S->send[0][i] + ((yr * fb) >> 8), wr = S->send[1][i] + ((yl * fb) >> 8);
                dl[pos] = sat16(wl);
                dr[pos] = sat16(wr);
                S->mst[0][i] += yl;
                S->mst[1][i] += yr;
                if (++pos >= len) pos = 0;
            }
            m->dlyPos = pos;
        }

        if (m->xyOn && m->xyCut < 175) {
            int idx = m->xyCut | (m->xyRes << 8);
            if (idx != m->xyIdx) {
                m->xyIdx = (int16_t)idx;
                int64_t g = s_svfG[m->xyCut], k = 131072 - (int64_t)m->xyRes * 900;
                int64_t a1 = ((int64_t)1 << 32) / (65536 + ((g * (g + k)) >> 16));
                m->xyA[0] = (int32_t)a1;
                m->xyA[1] = (int32_t)((g * a1) >> 16);
                m->xyA[2] = (int32_t)((g * m->xyA[1]) >> 16);
            }
            int64_t a1 = m->xyA[0], a2 = m->xyA[1], a3 = m->xyA[2];
            for (int s = 0; s < 2; s++) {
                int32_t ic1 = m->xyIc[s][0], ic2 = m->xyIc[s][1], *b = S->mst[s];
                for (uint32_t i = 0; i < n; i++) {
                    int32_t v3 = b[i] - ic2;
                    int32_t v1 = (int32_t)((a1 * ic1 + a2 * v3) >> 16);
                    int32_t v2 = ic2 + (int32_t)((a2 * ic1 + a3 * v3) >> 16);
                    ic1 = 2 * v1 - ic1;
                    ic2 = 2 * v2 - ic2;
                    b[i] = v2;
                }
                m->xyIc[s][0] = ic1;
                m->xyIc[s][1] = ic2;
            }
        } else {
            m->xyIc[0][0] = m->xyIc[0][1] = m->xyIc[1][0] = m->xyIc[1][1] = 0;
        }

        c2 = m->clock ? m->clock() : 0;
        int32_t mgl = (trkGL[0] * m->masterQ8) >> 8, mgr = (trkGR[0] * m->masterQ8) >> 8;
        uint16_t pkL = m->peak[0][0], pkR = m->peak[0][1];
        for (uint32_t i = 0; i < n; i++) {
            int32_t l = (int32_t)(((int64_t)S->mst[0][i] * mgl) >> 12);
            int32_t r = (int32_t)(((int64_t)S->mst[1][i] * mgr) >> 12);
            int16_t ol, orr;
            if ((uint32_t)(l + T) <= (uint32_t)(2 * T) && (uint32_t)(r + T) <= (uint32_t)(2 * T)) {
                ol = (int16_t)((l * m->postQ8) >> 8);
                orr = (int16_t)((r * m->postQ8) >> 8);
            } else {
                clipped = 1;
                ol = clip_one(m, l);
                orr = clip_one(m, r);
            }
            *out++ = ol;
            *out++ = orr;
            uint16_t al = absu(ol), ar = absu(orr);
            if (al > pkL) pkL = al;
            if (ar > pkR) pkR = ar;
        }
        m->peak[0][0] = pkL;
        m->peak[0][1] = pkR;
        if (m->clock) {
            uint32_t c3 = m->clock();
            uint32_t all = (uint16_t)(c1 - c0);
            m->prof[0] += all > tFx ? all - tFx : 0;
            m->prof[1] += tFx + (uint16_t)(c2 - c1);
            m->prof[2] += (uint16_t)(c3 - c2);
        }
        m->tickAccQ16 -= n << 16;
        frames -= n;
    }
    if (clipped) m->clipped = 1;
}

void mixer_take_peaks(Mixer *m, uint16_t out[MIX_TRACKS][2], int *clipped)
{
    for (int k = 0; k < MIX_TRACKS; k++) {
        out[k][0] = m->peak[k][0];
        out[k][1] = m->peak[k][1];
        m->peak[k][0] = m->peak[k][1] = 0;
    }
    *clipped = m->clipped;
    m->clipped = 0;
}
