#include <nds.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "views.h"
#include "ui.h"
#include "audio_ds.h"

#define N 512
#define BARS 24

static int16_t s_sin[N / 2 + N / 4];
static int16_t s_win[N];
static uint16_t s_edge[BARS + 1];
static int s_ready;
static int s_bar[BARS], s_peak[BARS], s_peakHold[BARS];

static void vis_init(void)
{
    for (int i = 0; i < N / 2 + N / 4; i++) s_sin[i] = (int16_t)(32767.0 * sin(2 * M_PI * i / N));
    for (int i = 0; i < N; i++) s_win[i] = (int16_t)(32767.0 * (0.5 - 0.5 * cos(2 * M_PI * i / (N - 1))));
    for (int b = 0; b <= BARS; b++) {
        int e = (int)(1.5 * pow(255.0 / 1.5, (double)b / BARS) + 0.5);
        if (b && e <= s_edge[b - 1]) e = s_edge[b - 1] + 1;
        s_edge[b] = (uint16_t)e;
    }
    s_ready = 1;
}

static void fft(int32_t *re, int32_t *im)
{
    for (int i = 1, j = 0; i < N; i++) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            int32_t t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int len = 2, st = N / 2; len <= N; len <<= 1, st >>= 1)
        for (int i = 0; i < N; i += len)
            for (int k = 0; k < len / 2; k++) {
                int32_t wr = s_sin[k * st + N / 4], wi = -s_sin[k * st];
                int a = i + k, b = a + len / 2;
                int32_t tr = (re[b] * wr - im[b] * wi) >> 15, ti = (re[b] * wi + im[b] * wr) >> 15;
                re[b] = (re[a] - tr) >> 1;
                im[b] = (im[a] - ti) >> 1;
                re[a] = (re[a] + tr) >> 1;
                im[a] = (im[a] + ti) >> 1;
            }
}

static int log2q8(uint32_t v)
{
    if (!v) return 0;
    int n = 31 - __builtin_clz(v);
    uint32_t f = n >= 8 ? (v >> (n - 8)) & 255 : (v << (8 - n)) & 255;
    return n * 256 + (int)f;
}

static void spectrum(Surf *s, int x, int y, int w, int h, int mirror)
{
    static int16_t smp[N];
    static int32_t re[N], im[N];
    audio_scope(smp, N);
    for (int i = 0; i < N; i++) {
        re[i] = (smp[i] * s_win[i]) >> 15;
        im[i] = 0;
    }
    fft(re, im);
    int bw = w / BARS, segH = h < 30 ? 2 : 4;
    for (int b = 0; b < BARS; b++) {
        uint32_t m = 0;
        for (int k = s_edge[b]; k < s_edge[b + 1] && k < N / 2; k++) {
            uint32_t ar = (uint32_t)(re[k] < 0 ? -re[k] : re[k]), ai = (uint32_t)(im[k] < 0 ? -im[k] : im[k]);
            uint32_t mag = ar > ai ? ar + ai / 2 : ai + ar / 2;
            if (mag > m) m = mag;
        }
        int lv = (log2q8(m * 16 + 1) - 3 * 256) * h / (11 * 256);
        lv = lv < 0 ? 0 : lv > h ? h : lv;
        int cur = lv * 16;
        s_bar[b] = cur > s_bar[b] ? cur : s_bar[b] - 40;
        if (s_bar[b] < 0) s_bar[b] = 0;
        if (s_bar[b] >= s_peak[b]) {
            s_peak[b] = s_bar[b];
            s_peakHold[b] = 12;
        } else if (s_peakHold[b]) s_peakHold[b]--;
        else s_peak[b] -= 16;
        int bh = s_bar[b] / 16, bx = x + b * bw + 1;
        if (mirror) {
            Col c = bh * 16 / h > 13 ? C_REC : bh * 16 / h > 9 ? C_ACCENT : C_GREEN;
            gfx_fill(s, bx, y + (h - bh) / 2, bw - 1, bh ? bh : 1, c);
            continue;
        }
        for (int sy = 0; sy + segH <= bh; sy += segH) {
            int t = sy * 16 / h;
            Col c = t > 13 ? C_REC : t > 9 ? C_ACCENT : C_GREEN;
            gfx_fill(s, bx, y + h - sy - segH + 1, bw - 1, segH - (segH > 2), c);
        }
        int py = s_peak[b] / 16;
        if (py > 1 && h >= 30) gfx_fill(s, bx, y + h - py, bw - 2, 1, C_TEXT);
    }
}

static void waveform(Surf *s, int x, int y, int w, int h)
{
    static int16_t smp[N];
    audio_scope(smp, N);
    int start = 0;
    for (int i = 1; i < N - w; i++)
        if (smp[i - 1] < 0 && smp[i] >= 0) {
            start = i;
            break;
        }
    gfx_hline(s, x, y + h / 2, w, HEXC(0x2A3237));
    int py = y + h / 2, amp = h / 2 - (h < 20 ? 1 : 2);
    for (int i = 0; i < w; i++) {
        int v = smp[start + i] * amp / 32768;
        int ny = y + h / 2 - v;
        if (i) gfx_line(s, x + i - 1, py, x + i, ny, C_ACCENT);
        py = ny;
    }
}

/* one column per frame: the loudest sample, newest on the right */
static void strip_scroll(Surf *s, int x, int y, int w, int h)
{
    static int16_t smp[N];
    static uint8_t hist[256];
    static int head;
    audio_scope(smp, N);
    int pk = 0;
    for (int i = 0; i < N; i++)
        if (abs(smp[i]) > pk) pk = abs(smp[i]);
    hist[head++ & 255] = (uint8_t)(pk > 32767 ? 255 : pk >> 7);
    for (int i = 0; i < w && i < 256; i++) {
        int bh = hist[(head - 1 - i) & 255] * h / 256;
        gfx_fill(s, x + w - 1 - i, y + (h - bh) / 2, 1, bh ? bh : 1, C_ACCENT);
    }
}

void vis_strip(App *a, Surf *s, int x, int y, int w, int h)
{
    if (!s_ready) vis_init();
    gfx_fill(s, x, y, w, h, HEXC(0x1B2125));
    if (a->setVis == 2) waveform(s, x, y, w, h);
    else if (a->setVis == 4) strip_scroll(s, x, y, w, h);
    else spectrum(s, x, y, w, h, a->setVis == 3);
}

/* Full top screen visualizers: R+Up+START toggles, L / R cycles */
#define HW 128
#define HH 96
enum { V_SPEC, V_GRAM, V_SCOPE, V_VECTOR, V_TRANCE, V_WARP, V_FIRE, V_PLASMA, V_SYNTH, V_MANDALA, V_MIRROR, V_SCROLL, V_COUNT };
static const char *const k_name[V_COUNT] = { "Spectrum", "Spectrogram", "Oscilloscope", "Vector", "Psytrance", "Warp", "Fire", "Plasma", "Synthwave", "Mandala", "Mirror", "Scroll" };
static int s_on, s_mode, s_tap, s_label, s_t, s_bass, s_c, s_freeze;
static Col s_hue[256];
static uint8_t s_buf[HH][HW], s_ang[HH][HW], s_dep[HH][HW];

int vis_full_on(void) { return s_on; }

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void vis_full_keys(App *a, int *down, int held)
{
    if ((*down & KEY_START) && (held & KEY_R) && (held & KEY_UP)) {
        *down &= ~(KEY_START | KEY_UP);
        s_on = !s_on;
        s_tap = s_freeze = 0;
        s_label = 45;
        memset(s_buf, 0, sizeof(s_buf));
        audio_scope_enable(s_on ? 2 : a->setVis != 0);
        ui_mark_all(a);
        return;
    }
    if (!s_on) return;
    if ((*down & KEY_START) && (held & KEY_R)) { /* freeze the picture, colours keep moving */
        *down &= ~KEY_START;
        s_freeze = !s_freeze;
        s_tap = 0;
        return;
    }
    /* a tap (press and release with nothing else) cycles, so L+START etc. still work */
    if (*down & (KEY_L | KEY_R)) s_tap = *down & (KEY_L | KEY_R);
    if (s_tap && ((*down & ~s_tap) || (held & (KEY_L | KEY_R)) == (KEY_L | KEY_R))) s_tap = 0;
    if (s_tap && !(held & s_tap)) {
        s_mode = (s_mode + (s_tap == KEY_R ? 1 : V_COUNT - 1)) % V_COUNT;
        s_tap = s_freeze = 0;
        s_label = 45;
        memset(s_buf, 0, sizeof(s_buf));
    }
    *down &= ~(KEY_L | KEY_R);
}

/* s_sin only holds 3/4 of a cycle, so mirror the second half */
static int wave(int i)
{
    i &= N - 1;
    return i < N / 2 ? s_sin[i] : -s_sin[i - N / 2];
}

static void full_init(void)
{
    if (!s_ready) vis_init();
    for (int i = 0; i < 256; i++) {
        int p = i * 6, f = p & 255, q = 255 - f;
        const int c[6][3] = { {255, f, 0}, {q, 255, 0}, {0, 255, f}, {0, q, 255}, {f, 0, 255}, {255, 0, q} };
        s_hue[i] = RGBC(c[p >> 8][0], c[p >> 8][1], c[p >> 8][2]);
    }
    for (int y = 0; y < HH; y++)
        for (int x = 0; x < HW; x++) {
            float dx = x - HW / 2 + 0.5f, dy = y - HH / 2 + 0.5f;
            s_ang[y][x] = (uint8_t)(int)(atan2f(dy, dx) * 128 / (float)M_PI);
            s_dep[y][x] = (uint8_t)(int)(1400 / (sqrtf(dx * dx + dy * dy) + 3));
        }
}

static void px2(Surf *s, int x, int y, Col c)
{
    Col *p = s->px + y * 2 * GW + x * 2;
    p[0] = p[1] = p[GW] = p[GW + 1] = c;
}

static Col shade(Col c, int v) /* v 0..16 */
{
    int r = (c & 31) * v >> 4, g = ((c >> 5) & 31) * v >> 4, b = ((c >> 10) & 31) * v >> 4;
    return (Col)(r | g << 5 | b << 10 | 0x8000);
}

void vis_full(App *a, Surf *s)
{
    static int16_t smp[N], side[N];
    static int32_t re[N], im[N];
    static int init, star[96][3];
    (void)a;
    if (!init) { full_init(); init = 1; }
    if (!s_freeze) {
        audio_scope(smp, N);
        audio_scope_side(side, N);
    }
    for (int i = 0; i < N; i++) re[i] = (smp[i] * s_win[i]) >> 15, im[i] = 0;
    fft(re, im);
    int lv[HH], low = 0; /* 0..255 per band, low to high */
    for (int k = 0; k < HH; k++) {
        int bin = 1 + k + k * k / 60;
        int ar = abs((int)re[bin]), ai = abs((int)im[bin]);
        lv[k] = clamp((log2q8((ar > ai ? ar + ai / 2 : ai + ar / 2) * 16 + 1) - 3 * 256) / 11, 0, 255);
        if (k < 6 && lv[k] > low) low = lv[k];
    }
    s_c += 2 + s_bass / 40;
    if (!s_freeze) {
        s_bass = low > s_bass ? low : s_bass * 7 / 8;
        s_t += 2 + s_bass / 40;
    }

    if (s_mode <= V_VECTOR) gfx_fill(s, 0, 0, GW, GH, HEXC(0x05060A));
    if (s_mode == V_SPEC) {
        for (int b = 0; b < 32; b++) {
            int h = lv[b * 3] * GH / 256;
            for (int y = 0; y < h; y += 4) gfx_fill(s, b * 8, GH - 3 - y, 7, 3, s_hue[(b * 6 + y / 3 + s_c) & 255]);
        }
    } else if (s_mode == V_GRAM) {
        for (int y = 0; y < HH; y++) {
            if (!s_freeze) {
                memmove(s_buf[y], s_buf[y] + 1, HW - 1);
                s_buf[y][HW - 1] = (uint8_t)lv[HH - 1 - y];
            }
            for (int x = 0; x < HW; x++) {
                int v = s_buf[y][x];
                px2(s, x, y, shade(s_hue[(170 - v * 170 / 255 + s_c) & 255], clamp(v / 10, 0, 16)));
            }
        }
    } else if (s_mode == V_SCOPE) {
        int st = 0, py = GH / 2;
        for (int i = 1; i < N - GW; i++)
            if (smp[i - 1] < 0 && smp[i] >= 0) { st = i; break; }
        for (int x = 0; x < GW; x++) {
            int y = clamp(GH / 2 - smp[st + x] * (GH / 2) / 24000, 1, GH - 2);
            if (x) gfx_line(s, x - 1, py, x, y, s_hue[(x + s_c) & 255]);
            py = y;
        }
    } else if (s_mode == V_VECTOR) {
        int ox = GW / 2, oy = GH / 2;
        for (int i = 0; i < N; i++) {
            int x = clamp(GW / 2 + side[i] / 150, 0, GW - 1), y = clamp(GH / 2 - smp[i] / 260, 0, GH - 1);
            if (i) gfx_line(s, ox, oy, x, y, s_hue[(i / 3 + s_c) & 255]);
            ox = x, oy = y;
        }
    } else if (s_mode == V_TRANCE) {
        for (int y = 0; y < HH; y++)
            for (int x = 0; x < HW; x++) {
                int d = s_dep[y][x], an = s_ang[y][x];
                int k = abs(((an * 8 + d * 2 + s_t) & 255) - 128); /* mirrored petals */
                int rings = abs((((d + s_t) * 6) & 255) - 128);
                px2(s, x, y, shade(s_hue[(d * 3 + k + s_c * 2) & 255], clamp((k + rings + s_bass / 2) / 16 - 2, 0, 16)));
            }
    } else if (s_mode == V_WARP) {
        gfx_fill(s, 0, 0, GW, GH, HEXC(0x000004));
        for (int i = 0; i < 96; i++) {
            int *p = star[i];
            if (p[2] <= 8) p[0] = rand() % 512 - 256, p[1] = rand() % 384 - 192, p[2] = 64 + rand() % 192;
            int oz = p[2] + 4 + s_bass / 12;
            if (!s_freeze) p[2] -= 2 + s_bass / 24;
            if (p[2] <= 8) continue;
            gfx_line(s, GW / 2 + p[0] * 64 / oz, GH / 2 + p[1] * 64 / oz, GW / 2 + p[0] * 64 / p[2], GH / 2 + p[1] * 64 / p[2], s_hue[(i * 11 + s_c) & 255]);
        }
    } else if (s_mode == V_PLASMA) {
        for (int y = 0; y < HH; y++)
            for (int x = 0; x < HW; x++) {
                int v = (wave(x * 6 + s_t * 3) + wave(y * 8 + s_t * 2) + wave((x + y) * 4 + s_t)) >> 9;
                px2(s, x, y, shade(s_hue[(v + s_c) & 255], clamp(8 + s_bass / 28, 0, 16)));
            }
    } else if (s_mode == V_SYNTH) {
        const int hz = 112;
        gfx_grad(s, 0, 0, GW, hz, HEXC(0x0B0030), HEXC(0xC0207A));
        int r = 34 + s_bass / 14; /* sun pumps with the bass */
        for (int y = -r; y < 0; y += 1) {
            if (y > -r / 2 && (y & 7) < 2) continue;
            int w = (int)sqrtf((float)(r * r - y * y));
            gfx_hline(s, GW / 2 - w, hz + y, w * 2, s_hue[(40 + y / 2 + s_c / 4) & 255]);
        }
        gfx_fill(s, 0, hz, GW, GH - hz, HEXC(0x0A0016));
        for (int i = -10; i <= 10; i++) gfx_line(s, GW / 2 + i * 8, hz, clamp(GW / 2 + i * 48, 0, GW - 1), GH - 1, HEXC(0x00E5FF));
        for (int i = 0; i < 8; i++) {
            int d = i * 32 + (s_t * 2 & 31);
            gfx_hline(s, 0, hz + d * d * (GH - hz - 1) / (256 * 256), GW, HEXC(0xFF2BD6));
        }
        for (int b = 0; b < 32; b++) { /* skyline */
            int h = lv[b * 3] / 6;
            gfx_fill(s, b * 8, hz - h, 7, h, HEXC(0x12002A));
            gfx_hline(s, b * 8, hz - h, 7, s_hue[(b * 8 + s_c) & 255]);
        }
    } else if (s_mode == V_MANDALA) {
        for (int y = 0; y < HH; y++)
            for (int x = 0; x < HW; x++) {
                int an = s_ang[y][x], rad = 1400 / (s_dep[y][x] + 1); /* roughly the radius */
                int petal = abs(((an * 6 + s_t) & 255) - 128);
                int band = lv[clamp(rad, 0, HH - 1)];
                int ring = abs(((rad * 12 + petal - s_t * 3) & 255) - 128);
                px2(s, x, y, shade(s_hue[(rad * 4 + petal / 2 + s_c) & 255], clamp((ring + band - 110) / 10, 0, 16)));
            }
    } else if (s_mode == V_MIRROR) {
        gfx_fill(s, 0, 0, GW, GH, HEXC(0x05060A));
        for (int b = 0; b < 32; b++) {
            int h = lv[b * 3] * (GH / 2) / 256;
            for (int y = 0; y <= h; y += 4) {
                Col c = s_hue[(b * 6 + y + s_c) & 255];
                gfx_fill(s, b * 8, GH / 2 - y - 3, 7, 3, c);
                gfx_fill(s, b * 8, GH / 2 + y, 7, 3, c);
            }
        }
    } else if (s_mode == V_SCROLL) {
        static uint8_t hist[GW];
        if (!s_freeze) { /* two new columns a frame, newest on the right */
            memmove(hist, hist + 2, GW - 2);
            for (int h = 0; h < 2; h++) {
                int pk = 0;
                for (int i = h * N / 2; i < (h + 1) * N / 2; i++)
                    if (abs(smp[i]) > pk) pk = abs(smp[i]);
                hist[GW - 2 + h] = (uint8_t)clamp(pk >> 8, 0, 127);
            }
        }
        gfx_fill(s, 0, 0, GW, GH, HEXC(0x05060A));
        for (int x = 0; x < GW; x++) {
            int h = hist[x] * (GH / 2 - 2) / 128;
            gfx_fill(s, x, GH / 2 - h, 1, h * 2 + 1, s_hue[(x + s_c) & 255]);
        }
    } else {
        for (int x = 0; !s_freeze && x < HW; x++) s_buf[HH - 1][x] = (uint8_t)clamp(lv[x * 48 / HW] + rand() % 120 - 40, 0, 255);
        for (int y = 0; !s_freeze && y < HH - 1; y++)
            for (int x = 0; x < HW; x++) {
                int v = (s_buf[y + 1][(x + HW - 1) % HW] + s_buf[y + 1][x] * 2 + s_buf[y + 1][(x + 1) % HW]) / 4 - (rand() & 3);
                s_buf[y][x] = (uint8_t)(v < 0 ? 0 : v);
            }
        for (int y = 0; y < HH; y++)
            for (int x = 0; x < HW; x++) {
                int v = s_buf[y][x];
                px2(s, x, y, shade(s_hue[(v / 4 + s_c / 4) & 255], clamp(v / 8, 0, 16)));
            }
    }
    if (s_label) {
        s_label--;
        gfx_fill(s, 0, 0, GW, 14, HEXC(0x000000));
        gfx_text_c(s, F_SMALL, 0, GW, 2, k_name[s_mode], HEXC(0xFFFFFF));
    }
}
