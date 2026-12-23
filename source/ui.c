#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "ui.h"
#include "views.h"
#include "audio_ds.h"
#include "storage.h"
#include "instr.h"
#include "logo_data.h"

static Col s_botPx[GW * GH], s_topPx[GW * GH];
Surf g_bot = { s_botPx }, g_top = { s_topPx };

void ui_mark_all(App *a) { a->dirtyBot = a->dirtyTop = 1; }

static int s_bn[2], s_b0[2][2], s_b1[2][2];
void ui_rows(const Surf *s, int y0, int y1)
{
#ifdef DSFL_SIM
    extern void sim_full_repaint(const Surf *);
    if (y0 <= 0 && y1 >= GH) sim_full_repaint(s);
#endif
    int k = s == &g_top;
    if (y1 <= y0) return;
    for (int i = 0; i < s_bn[k]; i++)
        if (y0 <= s_b1[k][i] + 8 && y1 >= s_b0[k][i] - 8) {
            if (y0 < s_b0[k][i]) s_b0[k][i] = y0;
            if (y1 > s_b1[k][i]) s_b1[k][i] = y1;
            if (s_bn[k] == 2 && s_b0[k][0] <= s_b1[k][1] + 8 && s_b1[k][0] >= s_b0[k][1] - 8) {
                if (s_b0[k][1] < s_b0[k][0]) s_b0[k][0] = s_b0[k][1];
                if (s_b1[k][1] > s_b1[k][0]) s_b1[k][0] = s_b1[k][1];
                s_bn[k] = 1;
            }
            return;
        }
    if (s_bn[k] < 2) {
        s_b0[k][s_bn[k]] = y0;
        s_b1[k][s_bn[k]] = y1;
        s_bn[k]++;
        return;
    }
    int g[2];
    for (int i = 0; i < 2; i++) {
        int n0 = y0 < s_b0[k][i] ? y0 : s_b0[k][i], n1 = y1 > s_b1[k][i] ? y1 : s_b1[k][i];
        g[i] = (n1 - n0) - (s_b1[k][i] - s_b0[k][i]);
    }
    int i = g[1] < g[0];
    if (y0 < s_b0[k][i]) s_b0[k][i] = y0;
    if (y1 > s_b1[k][i]) s_b1[k][i] = y1;
}
int ui_take_bands(int k, int y0[2], int y1[2])
{
    int n = s_bn[k];
    if (!n) {
        y0[0] = 0;
        y1[0] = GH;
        n = 1;
    } else
        for (int i = 0; i < n; i++) {
            y0[i] = s_b0[k][i];
            y1[i] = s_b1[k][i];
        }
    s_bn[k] = 0;
    return n;
}
int ui_at(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }

static const char *k_noteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const char *key_name(int key, char *buf)
{
    sprintf(buf, "%s%d", k_noteNames[key % 12], key / 12);
    return buf;
}
int key_is_black(int key)
{
    int k = key % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

void ui_titlebar(Surf *s, const char *title, const char *sub) { ui_titlebar_to(s, title, sub, GW - 4); }

void ui_titlebar_to(Surf *s, const char *title, const char *sub, int right)
{
    gfx_grad(s, 0, 0, GW, TITLE_H - 1, C_TITLE_TOP, C_TITLE_BOT);
    gfx_hline(s, 0, 0, GW, C_HILITE);
    gfx_hline(s, 0, TITLE_H - 1, GW, C_BORDER);
    ui_fruit(s, 1, 1);
    int w = gfx_text(s, F_BODY, 16, 2, title, C_TEXT);
    int sx = 16 + w + 6, sw = right - sx;
    if (sw > 120) sw = 120;
    if (sub && *sub && sw > 8) gfx_text_fit(s, F_SMALL, sx, 3, sw, sub, C_TEXT);
}

#ifdef DSFL_SIM
extern void sim_obj_add(const Surf *s, int x, int y, int w, int h, const char *what);
#endif
void ui_button(Surf *s, int x, int y, int w, int h, const char *label, int active)
{
#ifdef DSFL_SIM
    sim_obj_add(s, x, y, w, h, "(button)");
#endif
    gfx_round(s, x, y, w, h, C_BORDER);
    gfx_grad(s, x + 1, y + 1, w - 2, h - 2, active ? HEXC(0x4E4434) : HEXC(0x56616A), active ? HEXC(0x3E3628) : HEXC(0x464F56));
    gfx_hline(s, x + 1, y + 1, w - 2, active ? HEXC(0x6A5C44) : HEXC(0x65707A));
    if (label) gfx_text_c(s, F_SMALL, x, w, y + (h - 12) / 2, label, active ? HEXC(0xFFB04A) : C_TEXT);
}

void ui_panel(Surf *s, int x, int y, int w, int h)
{
    gfx_fill(s, x, y, w, h, HEXC(0x232A2E));
    gfx_hline(s, x, y, w, C_BORDER);
    gfx_vline(s, x, y, h, C_BORDER);
    gfx_hline(s, x, y + h - 1, w, HEXC(0x46515A));
    gfx_vline(s, x + w - 1, y, h, HEXC(0x46515A));
}

void ui_window(Surf *s, int x, int y, int w, int h, const char *title)
{
    gfx_fill(s, x, y, w, h, C_BORDER);
    gfx_fill(s, x + 1, y + 1, w - 2, h - 2, C_WIN);
    gfx_grad(s, x + 1, y + 1, w - 2, 13, C_TITLE_TOP, C_TITLE_BOT);
    gfx_hline(s, x + 1, y + 14, w - 2, C_BORDER);
    gfx_round(s, x + 4, y + 4, 6, 6, C_ACCENT);
    gfx_text_fit(s, F_SMALL, x + 13, y + 2, w - 18, title, C_TEXT);
}

void ui_rec_button(App *a, Surf *s, int x, int y)
{
    int on = a->autoRec;
    ui_button(s, x, y, 38, 13, NULL, on);
    gfx_disc(s, x + 8, y + 6, 3, on ? C_REC : HEXC(0x7D868C));
    gfx_text(s, F_SMALL, x + 14, y + 1, "REC", on ? HEXC(0xFFB04A) : C_TEXT);
}

void app_popup(App *a, const char *title, const char *l1, const char *l2, const char *l3)
{
    snprintf(a->popTitle, sizeof(a->popTitle), "%s", title);
    snprintf(a->popText[0], sizeof(a->popText[0]), "%s", l1 ? l1 : "");
    snprintf(a->popText[1], sizeof(a->popText[1]), "%s", l2 ? l2 : "");
    snprintf(a->popText[2], sizeof(a->popText[2]), "%s", l3 ? l3 : "");
    a->popup = 1;
    a->dirtyBot = 1;
}

#define POP_X 28
#define POP_W 200
#define POP_Y 50
#define POP_H 84

void popup_draw(App *a, Surf *s)
{
    gfx_blend(s, 0, 0, GW, DOCK_Y, HEXC(0x000000), 8);
    ui_window(s, POP_X, POP_Y, POP_W, POP_H, a->popTitle);
    for (int i = 0; i < 3; i++)
        if (a->popText[i][0]) gfx_text_c(s, F_SMALL, POP_X + 4, POP_W - 8, POP_Y + 20 + i * 12, a->popText[i], C_TEXT);
    ui_button(s, POP_X + POP_W / 2 - 24, POP_Y + POP_H - 20, 48, 15, "OK", 0);
}

const char *ui_fit_name(const char *n, int w, char *out, int len)
{
    snprintf(out, len, "%s", n);
    if (gfx_text_w(F_SMALL, out) <= w) return out;
    const char *sp = strchr(n, ' ');
    if (sp && sp[1] && sp > n && strspn(n, "0123456789") == (size_t)(sp - n)) {
        snprintf(out, len, "%s", sp + 1);
        if (gfx_text_w(F_SMALL, out) <= w) return out;
        n = sp + 1;
        sp = strchr(n, ' ');
    }
    if (sp && sp[1] && strspn(sp + 1, "0123456789") == strlen(sp + 1)) {
        int l1 = (int)(sp - n);
        for (int k1 = l1 < 3 ? l1 : 3; k1 >= 1; k1--) {
            snprintf(out, len, "%.*s %s", k1, n, sp + 1);
            if (gfx_text_w(F_SMALL, out) <= w) return out;
        }
    }
    if (sp && sp[1]) {
        int l1 = (int)(sp - n);
        for (int k1 = l1 < 3 ? l1 : 3, k2 = 3; k2 >= 1; k2--) {
            snprintf(out, len, "%.*s %.*s", k1, n, k2, sp + 1);
            if (gfx_text_w(F_SMALL, out) <= w) return out;
        }
    }
    int k = (int)strlen(n);
    if (k > len - 1) k = len - 1;
    for (; k > 0; k--) {
        snprintf(out, len, "%.*s", k, n);
        if (gfx_text_w(F_SMALL, out) <= w) break;
    }
    while (k > 1 && out[k - 1] == ' ') out[--k] = 0;
    return out;
}

Col ui_ink(Col bg)
{
    int r = bg & 31, g = (bg >> 5) & 31, b = (bg >> 10) & 31;
    return (r * 77 + g * 150 + b * 29) >> 8 > 17 ? HEXC(0x1A1F22) : HEXC(0xFFFFFF);
}

void ui_close(Surf *s, int cx, int cy)
{
    gfx_disc(s, cx, cy, 5, HEXC(0x7D868C));
    gfx_line(s, cx - 2, cy - 2, cx + 2, cy + 2, HEXC(0xFFFFFF));
    gfx_line(s, cx + 2, cy - 2, cx - 2, cy + 2, HEXC(0xFFFFFF));
}

void ui_fruit(Surf *s, int x, int y)
{
    for (int j = 0; j < ICON_H; j++)
        for (int i = 0; i < ICON_W; i++) {
            uint16_t c = k_icon[j * ICON_W + i];
            if ((c & 0x8000) && (unsigned)(x + i) < GW && (unsigned)(y + j) < GH) s->px[(y + j) * GW + x + i] = (Col)c;
        }
}

void ui_close_win(Surf *s, int wx, int wy, int ww)
{
    int x = wx + ww - 10, y = wy + 4;
    gfx_round(s, x, y, 6, 6, HEXC(0x7D868C));
    gfx_line(s, x + 1, y + 1, x + 4, y + 4, HEXC(0xFFFFFF));
    gfx_line(s, x + 4, y + 1, x + 1, y + 4, HEXC(0xFFFFFF));
}

void ui_knob(Surf *s, int cx, int cy, int r, const char *label, const char *value, int val, int min, int max, int bipolar, int focus)
{
    gfx_knob(s, cx, cy, r, val, min, max, bipolar, focus);
    if (label) gfx_text_c(s, F_SMALL, cx - 24, 48, cy + r + 5, label, focus ? C_ACCENT : C_TEXT_DIM);
    if (value) gfx_text_c(s, F_SMALL, cx - 24, 48, cy - r - 17, value, C_TEXT);
}

void ui_knob_cell(Surf *s, int cx, int cy, const char *label, const char *value, int val, int min, int max, int bipolar, int focus)
{
    gfx_knob(s, cx - 17, cy, 5, val, min, max, bipolar, 0);
    if (label) gfx_text_fit(s, F_SMALL, cx - 6, cy - 11, 28, label, focus ? C_ACCENT : C_TEXT_DIM);
    if (value) gfx_text_fit(s, F_SMALL, cx - 6, cy, 28, value, focus ? HEXC(0xFFC27A) : C_TEXT);
}

int ui_col_cx(int cols, int i) { return COL_X + (COL_W * (2 * i + 1) + cols) / (2 * cols); }

void ui_kcell(Surf *s, int cx, int cy, const char *label, const char *value, int val, int min, int max, int bipolar, int focus)
{
    gfx_knob(s, cx, cy, KC_R, val, min, max, bipolar, 0);
    char b[24];
    if (value) {
        snprintf(b, sizeof(b), "%s", value);
        while (gfx_text_w(F_SMALL, b) > 32 && strlen(b) > 1) b[strlen(b) - 1] = 0;
        gfx_text_c(s, F_SMALL, cx - 17, 35, cy - KC_UP, b, focus ? HEXC(0xFFC27A) : C_TEXT);
    }
    if (label) {
        snprintf(b, sizeof(b), "%s", label);
        while (gfx_text_w(F_SMALL, b) > 32 && strlen(b) > 1) b[strlen(b) - 1] = 0;
        gfx_text_c(s, F_SMALL, cx - 17, 35, cy + KC_R + 4, b, focus ? C_ACCENT : C_TEXT);
    }
}

void ui_topwin(Surf *s, const char *name, const char *kind)
{
    gfx_fill(s, TOP_WX, TOP_WY, TOP_WW, TOP_WH, C_BORDER);
    gfx_fill(s, TOP_WX + 1, TOP_WY + 1, TOP_WW - 2, TOP_WH - 2, C_WIN);
    gfx_grad(s, TOP_WX + 1, TOP_WY + 1, TOP_WW - 2, 13, C_TITLE_TOP, C_TITLE_BOT);
    gfx_hline(s, TOP_WX + 1, TOP_WY + 14, TOP_WW - 2, C_BORDER);
    gfx_round(s, COL_X, TOP_WY + 4, 6, 6, C_ACCENT);
    int kw = kind && *kind ? gfx_text_w(F_SMALL, kind) : 0;
    gfx_text_fit(s, F_SMALL, COL_X + 10, TOP_WY + 2, COL_W - 10 - (kw ? kw + 8 : 0), name, C_TEXT);
    if (kw) gfx_text_r(s, F_SMALL, COL_X + COL_W, TOP_WY + 2, kind, C_TEXT);
}

void ui_info(Surf *s, int y, const char *left, Col lc, const char *right)
{
    int rw = right && *right ? gfx_text_w(F_SMALL, right) : 0;
    if (left) gfx_text_fit(s, F_SMALL, COL_X, y, COL_W - (rw ? rw + 8 : 0), left, lc);
    if (rw) gfx_text_r(s, F_SMALL, COL_X + COL_W, y, right, C_TEXT);
}

void ui_deck(Surf *s, int cy)
{
    int y = cy - KC_UP - 1, h = 2 * KC_UP + 3;
    gfx_fill(s, COL_X, y, COL_W, h, C_WIN_DARK);
    gfx_hline(s, COL_X, y, COL_W, C_BORDER);
    gfx_hline(s, COL_X, y + h - 1, COL_W, HEXC(0x46515A));
}

int ui_top_page(const App *a, const int *prm, int n, int cols)
{
    for (int i = 0; i < n; i++)
        if (prm[i] == a->param) return i / cols;
    return 0;
}

void ui_group(Surf *s, int y, int cols, int first, int count, const char *name)
{
    int x0 = COL_X + COL_W * first / cols + 3, x1 = COL_X + COL_W * (first + count) / cols - 3;
    int tw = gfx_text_w(F_SMALL, name), tx = (x0 + x1 - tw) / 2;
    gfx_text(s, F_SMALL, tx, y, name, C_TEXT);
    if (tx - 4 > x0) gfx_hline(s, x0, y + 6, tx - 4 - x0, HEXC(0x56626A));
    if (x1 > tx + tw + 4) gfx_hline(s, tx + tw + 4, y + 6, x1 - (tx + tw + 4), HEXC(0x56626A));
}

int ui_top_knobs(App *a, Surf *s, const int *prm, const char *const *lab, int n, int cols)
{
    int pages = (n + cols - 1) / cols, page = ui_top_page(a, prm, n, cols);
    ui_deck(s, TOP_KY);
    for (int j = 0; j < cols && page * cols + j < n; j++) {
        int k = page * cols + j;
        ParamInfo pi;
        param_info(a, prm[k], &pi);
        ui_kcell(s, ui_col_cx(cols, j), TOP_KY, lab && lab[k] ? lab[k] : pi.label, pi.text, pi.val, pi.min, pi.max, pi.bipolar,
                a->param == prm[k]);
    }
    if (pages > 1) {
        for (int p = 0; p < pages; p++)
            gfx_round(s, 128 - pages * 4 + p * 8 + 1, TOP_WY + TOP_WH - 4, 6, 2, p == page ? C_ACCENT : HEXC(0x56626A));
    }
    return pages;
}

void ui_scrollbar(Surf *s, int x, int y, int w, int h, int first, int visible, int total)
{
    gfx_fill(s, x, y, w, h, HEXC(0x262E33));
    if (total <= visible || total <= 0) return;
    int th = h * visible / total;
    if (th < 6) th = 6;
    int ty = y + (h - th) * first / (total - visible);
    gfx_round(s, x, ty, w, th, HEXC(0x66727A));
}

void ui_wave(Surf *s, int x, int y, int w, int h, const int8_t *wave, Col c)
{
#ifdef DSFL_SIM
    sim_obj_add(s, x, y, w, h, "(waveform)");
#endif
    int mid = y + h / 2;
    gfx_hline(s, x, mid, w, gfx_mix(c, HEXC(0x000000), 8));
    if (!wave) return;
    for (int i = 0; i < w; i++) {
        int b = i * WAVE_BINS / w;
        int lo = wave[b * 2], hi = wave[b * 2 + 1];
        int y0 = mid - hi * (h / 2) / 128, y1 = mid - lo * (h / 2) / 128;
        if (y1 < y0) {
            int t = y0;
            y0 = y1;
            y1 = t;
        }
        gfx_vline(s, x + i, y0, y1 - y0 + 1, c);
    }
}

static void dock_icon(Surf *s, View v, int cx, int cy, Col c)
{
    switch (v) {
    case VIEW_PLAYLIST:
        gfx_fill(s, cx - 7, cy - 5, 8, 3, c);
        gfx_fill(s, cx - 3, cy - 1, 9, 3, c);
        gfx_fill(s, cx - 6, cy + 3, 6, 3, c);
        break;
    case VIEW_RACK:
        for (int r = 0; r < 2; r++)
            for (int i = 0; i < 4; i++) gfx_fill(s, cx - 8 + i * 4, cy - 4 + r * 5, 3, 4, (i + r) & 1 ? gfx_mix(c, C_TEXT_DARK, 6) : c);
        break;
    case VIEW_PIANO: {
        Col gap = gfx_mix(c, C_TEXT_DARK, 7), blk = gfx_mix(c, C_TEXT_DARK, 14);
        gfx_round(s, cx - 8, cy - 6, 17, 13, c);
        for (int i = 1; i < 4; i++) gfx_vline(s, cx - 8 + i * 4, cy - 5, 11, gap);
        gfx_fill(s, cx - 5, cy - 6, 3, 8, blk);
        gfx_fill(s, cx + 3, cy - 6, 3, 8, blk);
        break;
    }
    case VIEW_MIXER:
        for (int i = 0; i < 3; i++) {
            gfx_vline(s, cx - 6 + i * 6, cy - 6, 13, c);
            gfx_fill(s, cx - 8 + i * 6, cy - 3 + (i == 1 ? 4 : i * -2), 5, 3, c);
        }
        break;
    case VIEW_BROWSER:
        gfx_round(s, cx - 8, cy - 6, 7, 4, gfx_mix(c, C_TEXT_DARK, 5));
        gfx_round(s, cx - 8, cy - 4, 17, 11, gfx_mix(c, C_TEXT_DARK, 5));
        gfx_round(s, cx - 8, cy - 2, 17, 9, c);
        break;
    case VIEW_PADS:
        for (int i = 0; i < 4; i++) {
            int x = cx - 8 + (i & 1) * 9, y = cy - 7 + (i >> 1) * 8;
            gfx_rect(s, x, y, 7, 7, c);
            gfx_fill(s, x + 2, y + 2, 3, 3, i == 2 ? c : gfx_mix(c, C_TEXT_DARK, 8));
        }
        break;
    default: break;
    }
}

#define DOCK_BW 36
#define DOCK_N 6
#define DOCK_HELP_X 238
static const View k_dockOrder[DOCK_N] = { VIEW_PLAYLIST, VIEW_RACK, VIEW_PIANO, VIEW_PADS, VIEW_MIXER, VIEW_BROWSER };

static int swapped(const App *a);
static void web_foot(Surf *s)
{
    gfx_fill(s, 0, DOCK_Y, GW, GH - DOCK_Y, HEXC(0x22292D));
    gfx_hline(s, 0, DOCK_Y, GW, C_BORDER);
}

static void draw_dock(App *a, Surf *s)
{
    gfx_grad(s, 0, DOCK_Y, GW, DOCK_H, HEXC(0x3E4850), HEXC(0x2F373C));
    gfx_hline(s, 0, DOCK_Y, GW, C_BORDER);
    for (int i = 0; i < DOCK_N; i++) {
        int x = i * DOCK_BW, active = a->view == k_dockOrder[i];
        if (active) { gfx_grad(s, x + 1, DOCK_Y + 1, DOCK_BW - 1, DOCK_H - 1, HEXC(0x56626A), HEXC(0x434D54)); }
        if (i) gfx_vline(s, x, DOCK_Y + 3, DOCK_H - 6, HEXC(0x262D31));
        dock_icon(s, k_dockOrder[i], x + DOCK_BW / 2, DOCK_Y + 9, active ? C_TEXT : C_TEXT_DIM);
    }
    int x = DOCK_N * DOCK_BW;
    gfx_vline(s, x, DOCK_Y + 3, DOCK_H - 6, HEXC(0x262D31));
    int sw = swapped(a);
    if (sw) gfx_grad(s, x + 1, DOCK_Y + 1, DOCK_HELP_X - x - 1, DOCK_H - 1, HEXC(0x6A5638), HEXC(0x4E3F2A));
    Col c = sw ? C_ACCENT : C_TEXT_DIM;
    int cx = x + (DOCK_HELP_X - x) / 2 + 1;
    gfx_ring(s, DOCK_HELP_X + 9, DOCK_Y + 9, 5, a->tut ? C_ACCENT : HEXC(0x6E7A82));
    gfx_text_c(s, F_SMALL, DOCK_HELP_X + 4, 11, DOCK_Y + 3, "?", a->tut ? C_ACCENT : HEXC(0x8E989F));
    gfx_round_rect(s, cx - 8, DOCK_Y + 3, 10, 6, c);
    gfx_round_rect(s, cx - 2, DOCK_Y + 9, 10, 6, c);
    gfx_tri(s, cx + 5, DOCK_Y + 3, 4, 3, 3, c);
    gfx_tri(s, cx - 9, DOCK_Y + 12, 4, 3, 2, c);
}

static int dock_hit(int x)
{
    if (x >= DOCK_HELP_X) return -2;
    int i = x / DOCK_BW;
    return i >= DOCK_N ? -1 : (int)k_dockOrder[i];
}

static void draw_toolbar(App *a, Surf *s)
{
    Project *p = &a->proj;
    char b[32];
    gfx_grad(s, 0, 0, GW, TOOLBAR_H, HEXC(0x4D5961), HEXC(0x38424A));
    gfx_hline(s, 0, 0, GW, HEXC(0x5E6A72));
    gfx_hline(s, 0, TOOLBAR_H - 1, GW, C_BORDER);

    ui_button(s, 1, 3, 23, 16, "PAT", !p->songMode);
    ui_button(s, 25, 3, 23, 16, "SNG", p->songMode);

    int playing = a->tr.playing;
    ui_button(s, 50, 3, 18, 16, NULL, playing);
    if (playing) {
        gfx_fill(s, 55, 7, 3, 8, C_PLAY);
        gfx_fill(s, 60, 7, 3, 8, C_PLAY);
    } else gfx_tri(s, 56, 6, 7, 10, 0, C_PLAY);
    ui_button(s, 69, 3, 18, 16, NULL, 0);
    gfx_fill(s, 74, 7, 8, 8, playing ? C_TEXT_DIM : C_TEXT);
    ui_button(s, 88, 3, 18, 16, NULL, p->metro);
    {
        Col mc = p->metro ? C_ACCENT : C_TEXT_DIM;
        gfx_line(s, 93, 16, 97, 6, mc);
        gfx_line(s, 101, 16, 97, 6, mc);
        gfx_hline(s, 93, 16, 9, mc);
        gfx_line(s, 97, 13, 101, 8, mc);
    }

    gfx_round(s, 109, 3, 56, 16, C_BORDER);
    gfx_fill(s, 110, 4, 54, 14, (a->tweak && a->param == P_BPM) ? HEXC(0x2A1F12) : C_LCD_BG);
    sprintf(b, "%d", p->bpm);
    int wInt = gfx_text_w(F_TITLE, b), il, ir, dl, dr;
    gfx_text_ink(F_TITLE, b, &il, &ir);
    gfx_text_ink(F_SMALL, ".000", &dl, &dr);
    int tx = 110 + (54 - (wInt + dr - il)) / 2 - il, base = 16;
    Col tc = (a->param == P_BPM || (a->view == VIEW_PLAYLIST && a->plFocus == 1)) ? HEXC(0xFFC27A) : C_ACCENT;
    gfx_text(s, F_TITLE, tx, base - F_TITLE->ascent, b, tc);
    gfx_text(s, F_SMALL, tx + wInt, base - F_SMALL->ascent, ".000", gfx_mix(C_ACCENT, C_LCD_BG, 6));

    gfx_round(s, 166, 3, 32, 16, C_BORDER);
    gfx_fill(s, 167, 4, 30, 14, C_LCD_BG);
    int bar = p->songMode ? a->tr.bar : a->tr.step / 16;
    sprintf(b, "%d:%02d", bar + 1, (a->tr.step % 16) + 1);
    gfx_text_c(s, F_SMALL, 167, 30, 5, b, C_TEXT);

    gfx_round(s, 201, 3, 53, 16, C_BORDER);
    gfx_grad(s, 202, 4, 51, 14, HEXC(0x56616A), HEXC(0x434C53));
    gfx_fill(s, 204, 7, 3, 8, PAT_COL(p->pat[p->curPat].color));
    {
        char pn[16];
        gfx_text(s, F_SMALL, 209, 5, ui_fit_name(p->pat[p->curPat].name, 43, pn, sizeof(pn)), C_TEXT);
    }
}

static int vis_active(const App *a) { return a->setVis && a->tr.playing && !swapped(a) && !a->shareOpen && !a->webOpen; }
#define VIS_X 3
#define VIS_W 210

static const char *k_hints[VIEW_COUNT] = {
    [VIEW_PLAYLIST] = "A: place  B: delete  X: tempo",
    [VIEW_RACK] = "Tap steps  R+tap: roll  L: velocity",
    [VIEW_PIANO] = "Tap: note  R+tap: slide  L+tap: delete",
    [VIEW_MIXER] = "Drag faders  tap the light: mute",
    [VIEW_BROWSER] = "Tap: hear it  tap again: load",
    [VIEW_PADS] = "Hit the pads  REC + START: record",
};

static void draw_hint(App *a, Surf *s)
{
    gfx_fill(s, 0, HINT_Y, GW, HINT_H, HEXC(0x252C30));
    gfx_hline(s, 0, HINT_Y + HINT_H - 1, GW, C_BORDER);
    int st = a->statusTimer > 0;
    if (!st && vis_active(a)) vis_strip(a, s, VIS_X, HINT_Y + 1, VIS_W, HINT_H - 2);
    else gfx_text_fit(s, F_SMALL, 3, HINT_Y, st ? 250 : 214, st ? a->status : k_hints[a->view], st ? C_ACCENT : C_TEXT);
    if (!st) {
        int c = a->cpu > 100 ? 100 : a->cpu;
        gfx_text_r(s, F_SMALL, 233, HINT_Y, "cpu", HEXC(0x6E7A82));
        gfx_fill(s, 236, HINT_Y + 3, 16, 5, HEXC(0x161B1D));
        gfx_fill(s, 236, HINT_Y + 3, c * 16 / 100, 5, c > 92 ? C_REC : c > 80 ? HEXC(0xE0C341) : HEXC(0x6CC54A));
    }
}

#define DD_ROW 14
static int s_ddVis = 9;
#define DD_VIS s_ddVis

static int s_pdPat[DSFL_PATTERNS], s_pdN;
static void pd_build(App *a)
{
    s_pdN = 0;
    for (int i = 0; i < DSFL_PATTERNS; i++)
        if (i == a->proj.curPat || !engine_pattern_empty(&a->proj, i)) s_pdPat[s_pdN++] = i;
}

static int add_count(void)
{
    int nb = audio_bank_count();
    return 4 + (nb ? nb : 1);
}
void add_item(int i, char *b, int n, const char **hint, uint32_t *col)
{
    int nb = audio_bank_count(), nm = nb ? nb : 1;
    if (i == 0) {
        snprintf(b, n, "Sampler");
        *hint = "a WAV / loop";
        *col = 0xC9D2D8;
        return;
    }
    if (i == nm + 1) {
        snprintf(b, n, "DS Synth");
        *hint = "live synth";
        *col = 0x5AB4E6;
        return;
    }
    if (i == nm + 2) {
        snprintf(b, n, "Wave Draw");
        *hint = "draw a wave";
        *col = 0xE67AB4;
        return;
    }
    if (i == nm + 3) {
        snprintf(b, n, "Syrum");
        *hint = "wavetable synth";
        *col = 0x4AA8F0;
        return;
    }
    if (!nb) {
        snprintf(b, n, "DS Rompler");
        *hint = "basic instruments";
        *col = 0x7CC86A;
        return;
    }
    const char *bn = audio_bank_name(i - 1);
    snprintf(b, n, "%s", bn);
    int gm = !strcmp(bn, "General MIDI");
    *hint = gm ? "all 128 GM sounds" : "instruments";
    *col = gm ? 0x9FA8F0 : 0x8FD0C0;
}

static int dd_count(App *a)
{
    if (a->dd == DD_PRESET) return preset_count(a, a->sel);
    if (a->dd == DD_PATTERN) {
        pd_build(a);
        return s_pdN + PD_EXTRAS;
    }
    if (a->dd == DD_CHANNEL) return CM_COUNT;
    if (a->dd == DD_ADD) return add_count();
    return 0;
}

static int dd_current(App *a)
{
    if (a->dd == DD_PRESET) {
        ParamInfo pi;
        param_info(a, P_PRESET, &pi);
        return pi.val;
    }
    if (a->dd == DD_CHANNEL || a->dd == DD_ADD) return -1;
    pd_build(a);
    for (int i = 0; i < s_pdN; i++)
        if (s_pdPat[i] == a->proj.curPat) return i;
    return -1;
}

static void dd_item(App *a, int i, char *b, int n, const char **group, Col *chip)
{
    *group = NULL;
    *chip = 0;
    if (a->dd == DD_PRESET) {
        const Channel *c = &a->proj.ch[a->sel];
        if (c->type == CH_SYNTH) *group = instr_synth(instr_synth_at(i))->group;
        else if (ch_bank(c) >= 0) *group = audio_bank_group(ch_bank(c), i);
        else if (c->type == CH_ROMPLER) *group = i < instr_rom_count() ? instr_rom(i)->group : "SD pack";
        snprintf(b, n, "%s", preset_name(a, a->sel, i));
    } else if (a->dd == DD_ADD) {
        const char *hint;
        uint32_t col;
        add_item(i, b, n, &hint, &col);
        *chip = HEXC(col);
    } else if (a->dd == DD_CHANNEL) {
        static const char *k_cm[CM_COUNT] = { "Plugin window", "Rename...", "Duplicate", "Render to audio", "Clear steps + notes",
            "Chop sample...", "Ignore swing: no", "x Delete channel" };
        const char *t = k_cm[i];
        if (i == CM_BOUNCE && act_is_bounced(a, a->ddCh)) t = "Unrender (instrument back)";
        if (i == CM_SWING && (a->proj.ch[a->ddCh].flags & CH_FLAG_NOSWING)) t = "Ignore swing: yes";
        snprintf(b, n, "%s", t);
    } else if (i >= s_pdN) {
        static const char *k_pd[PD_EXTRAS] = { "+ New pattern", "Duplicate this pattern", "Rename this pattern...",
            "x Clear this pattern" };
        snprintf(b, n, "%s", k_pd[i - s_pdN]);
    } else {
        const Pattern *pt = &a->proj.pat[s_pdPat[i]];
        snprintf(b, n, "%s", pt->name);
        *chip = PAT_COL(pt->color);
    }
}

void ui_dd_open(App *a, int kind, int x, int y, int w)
{
    a->dd = kind;
    a->ddX = x;
    a->ddY = y;
    a->ddW = w;
    a->ddDrag = 0;
    a->ddFresh = 1;
    int room = (DOCK_Y - 2 - y) / DD_ROW;
    int n = dd_count(a);
    s_ddVis = room >= 5 && room < 9 && n > 9 ? room : 9;
    int cur = dd_current(a), maxS = n > DD_VIS ? n - DD_VIS : 0;
    a->ddScroll = cur - DD_VIS / 2;
    if (a->ddScroll < 0) a->ddScroll = 0;
    if (a->ddScroll > maxS) a->ddScroll = maxS;
    int vis = n < DD_VIS ? n : DD_VIS;
    if (a->ddY + vis * DD_ROW + 2 > DOCK_Y) a->ddY = DOCK_Y - vis * DD_ROW - 2;
    ui_mark_all(a);
}

static void dd_draw(App *a, Surf *s, int shadow)
{
    int n = dd_count(a), vis = n < DD_VIS ? n : DD_VIS, h = vis * DD_ROW + 2;
    int x = a->ddX, y = a->ddY, w = a->ddW, cur = dd_current(a);
#ifdef DSFL_SIM
    {
        extern void sim_overlay(const Surf *, int, int, int, int);
        sim_overlay(s, x, y, w + 3, h + 3);
    }
#endif
    if (shadow) gfx_blend(s, x + 3, y + 3, w, h, HEXC(0x000000), 8);
    gfx_fill(s, x, y, w, h, C_BORDER);
    gfx_fill(s, x + 1, y + 1, w - 2, h - 2, HEXC(0x343D43));
    char b[40];
    const char *lastGroup = NULL;
    for (int i = 0; i < vis; i++) {
        int idx = a->ddScroll + i, ry = y + 1 + i * DD_ROW;
        const char *g;
        Col chip;
        dd_item(a, idx, b, sizeof(b), &g, &chip);
        if (idx == cur) {
            gfx_fill(s, x + 1, ry, w - 2, DD_ROW, HEXC(0x5A4A32));
            gfx_round_rect(s, x + 1, ry, w - 2, DD_ROW, C_ACCENT);
        }
        if (chip) gfx_fill(s, x + 4, ry + 3, 3, DD_ROW - 6, chip);
        int tx = x + (chip ? 10 : 5);
        if (g) {
            int prev = idx > 0 ? 1 : 0;
            const char *pg = NULL;
            Col pc;
            char tmp[40];
            if (prev) dd_item(a, idx - 1, tmp, sizeof(tmp), &pg, &pc);
            if (!pg || strcmp(pg, g) || i == 0) gfx_text(s, F_SMALL, x + 4, ry + 1, g, C_TEXT_DIM);
            tx = x + 44;
        }
        gfx_text_fit(s, F_SMALL, tx, ry + 1, w - (tx - x) - 8, b, idx == cur ? C_ACCENT : C_TEXT);
        if (a->dd == DD_ADD) {
            const char *hint;
            uint32_t col;
            char nb[24];
            add_item(idx, nb, sizeof(nb), &hint, &col);
            gfx_text_r(s, F_SMALL, x + w - 6, ry + 1, hint, C_TEXT_DIM);
        }
        (void)lastGroup;
    }
    if (n > DD_VIS) ui_scrollbar(s, x + w - 4, y + 1, 3, h - 2, a->ddScroll, DD_VIS, n);
}

static int dd_touch(App *a, Input *in)
{
    if (!a->dd) return 0;
    int n = dd_count(a), vis = n < DD_VIS ? n : DD_VIS, h = vis * DD_ROW + 2;
    if (a->ddFresh) {
        if (in->tup) a->ddFresh = 0;
        return 1;
    }
    if (in->tdown) {
        if (!ui_at(in->tx, in->ty, a->ddX, a->ddY, a->ddW, h)) {
            a->dd = 0;
            ui_mark_all(a);
            return 1;
        }
        a->ddDrag = 0;
        a->dragB = a->ddScroll;
        return 1;
    }
    int dy = in->ty - in->startY;
    if (in->touching) {
        if (dy > 5 || dy < -5) a->ddDrag = 1;
        if (a->ddDrag) {
            int maxS = n > DD_VIS ? n - DD_VIS : 0, sc = a->dragB - dy / DD_ROW;
            sc = sc < 0 ? 0 : sc > maxS ? maxS : sc;
            if (sc != a->ddScroll) {
                a->ddScroll = sc;
                a->ddDirty = 1;
            }
        }
        return 1;
    }
    if (in->tup && !a->ddDrag) {
        int i = (in->startY - a->ddY - 1) / DD_ROW;
        if (i >= 0 && i < vis) {
            int idx = a->ddScroll + i, kind = a->dd;
            a->dd = 0;
            if (kind == DD_PRESET) param_set(a, P_PRESET, idx);
            else if (kind == DD_CHANNEL) {
                act_channel_menu(a, a->ddCh, idx);
                if (a->kbOpen) return 1;
            } else if (kind == DD_ADD) {
                rack_add_pick(a, idx);
                return 1;
            } else if (idx == s_pdN + PD_RENAME) {
                kb_open(a, KB_PATTERN, a->proj.curPat);
                return 1;
            } else if (idx == s_pdN + PD_NEW) {
                int d = -1;
                for (int k = 0; k < DSFL_PATTERNS && d < 0; k++)
                    if (k != a->proj.curPat && engine_pattern_empty(&a->proj, k)) d = k;
                if (d < 0) app_status(a, "All 16 patterns are in use");
                else {
                    act_set_pattern(a, d);
                    app_status(a, "New pattern");
                }
            } else if (idx == s_pdN + PD_DUP) {
                app_lock();
                int d = engine_pattern_duplicate(&a->proj, a->proj.curPat);
                app_unlock();
                if (d == -1) app_status(a, "All 16 patterns are in use");
                else if (d < 0) app_status(a, "No room for more notes");
                else {
                    act_set_pattern(a, d);
                    a->undoStale = 1;
                    app_status(a, "Pattern duplicated");
                }
            } else if (idx == s_pdN + PD_CLEAR) {
                app_lock();
                engine_pattern_clear(&a->proj, a->proj.curPat);
                app_unlock();
                app_status(a, "Pattern cleared. L+B undoes it");
            } else if (idx < s_pdN) act_set_pattern(a, s_pdPat[idx]);
        }
        a->dd = 0;
        ui_mark_all(a);
    }
    return 1;
}

static int swapped(const App *a)
{
    return !a->fileOpen && !a->kbOpen && !a->chopOpen && !a->expOpen && !a->webOpen && !a->shareOpen &&
           (a->tweak || (a->view == VIEW_RACK && a->plugOpen));
}

#define TW_Y0 36
#define TW_Y1 (DOCK_Y - 2)

static void tw_layout(int n, int i, int *cx, int *cy, int *r, int *cw)
{
    int cols = n <= 4 ? n : n <= 8 ? 4 : 5;
    if (cols < 1) cols = 1;
    int rows = (n + cols - 1) / cols;
    int ch = (TW_Y1 - TW_Y0) / (rows ? rows : 1);
    *cw = GW / cols;
    *r = rows <= 2 ? 15 : 10;
    *cx = (i % cols) * *cw + *cw / 2;
    *cy = TW_Y0 + (i / cols) * ch + ch / 2 + 2;
}

static void draw_tweak_hint(App *a, Surf *s)
{
    gfx_fill(s, 0, HINT_Y, GW, HINT_H, HEXC(0x252C30));
    gfx_hline(s, 0, HINT_Y + HINT_H - 1, GW, C_BORDER);
    char t[48];
    if (a->view == VIEW_RACK) snprintf(t, sizeof(t), "%s - %s", a->proj.ch[a->sel].name, chan_type_name(&a->proj.ch[a->sel]));
    else if (a->view == VIEW_MIXER) snprintf(t, sizeof(t), "Mixer - %s", a->proj.mix[a->mixSel].name);
    else snprintf(t, sizeof(t), "Tweak - drag a knob up / down");
    gfx_text_fit(s, F_SMALL, 3, HINT_Y, 206, a->statusTimer > 0 ? a->status : t, a->statusTimer > 0 ? C_ACCENT : C_TEXT);
    ui_rec_button(a, s, 216, HINT_Y - 1);
}

static void draw_tweak_panel(App *a, Surf *s)
{
    int l[MAX_VIEW_PARAMS], n = view_params(a, l);
    gfx_fill(s, 0, TOOLBAR_H, GW, DOCK_Y - TOOLBAR_H, C_WIN);
    draw_tweak_hint(a, s);
    for (int i = 0; i < n; i++) {
        int cx, cy, r, cw;
        tw_layout(n, i, &cx, &cy, &r, &cw);
        ParamInfo pi;
        param_info(a, l[i], &pi);
        int focus = a->param == l[i] || a->twParam == l[i];
        gfx_knob(s, cx, cy, r, pi.val, pi.min, pi.max, pi.bipolar, focus);
        gfx_text_c(s, F_SMALL, cx - cw / 2 + 1, cw - 2, cy + r + 5, pi.label, focus ? C_ACCENT : C_TEXT_DIM);
        char v[24];
        snprintf(v, sizeof(v), "%s", pi.text);
        int w = gfx_text_w(F_SMALL, v);
        while (w > cw - 4 && strlen(v) > 2) {
            v[strlen(v) - 1] = 0;
            w = gfx_text_w(F_SMALL, v);
        }
        gfx_text_c(s, F_SMALL, cx - cw / 2 + 1, cw - 2, cy - r - 17, v, C_TEXT);
    }
}

static int panel_ctls(App *a, Ctl *k)
{
    if (a->view == VIEW_RACK) return plugin_ctls(a, k);
    int l[MAX_VIEW_PARAMS], n = view_params(a, l);
    for (int i = 0; i < n; i++) {
        int cw;
        k[i].p = l[i];
        k[i].label = NULL;
        tw_layout(n, i, &k[i].cx, &k[i].cy, &k[i].r, &cw);
    }
    return n;
}

static void tweak_touch(App *a, Input *in)
{
    if (a->view == VIEW_RACK && (a->chopSel > 0 || a->drawing) && !in->tdown && plugin_touch(a, in)) return;
    if (in->tup) {
        if (a->twParam == P_PRESET) {
            int v = a->twPreview;
            a->twParam = -1;
            param_set(a, P_PRESET, v);
        }
        a->twParam = -1;
        ui_mark_all(a);
        return;
    }
    if (in->tdown) {
        a->twParam = -1;
        if (in->ty < TOOLBAR_H) {
            if (in->tx < 49) {
                int was = a->tr.playing;
                if (was) audio_stop();
                a->proj.songMode ^= 1;
                if (was) audio_play();
            } else if (in->tx < 69) act_play_toggle(a);
            else if (in->tx < 88) {
                if (a->tr.playing) act_play_toggle(a);
            } else if (in->tx < 108) {
                a->proj.metro ^= 1;
                app_status(a, a->proj.metro ? "Metronome on" : "Metronome off");
            } else if (in->tx >= 109 && in->tx < 166) {
                a->param = P_BPM;
                a->twParam = P_BPM;
                a->twStart = a->proj.bpm;
            }
            ui_mark_all(a);
            return;
        }
        if (in->ty >= HINT_Y - 1 && in->ty < HINT_Y + 15 && (a->view == VIEW_RACK ? in->tx >= 200 && in->tx < 241 : in->tx >= 214)) {
            autorec_toggle(a);
            return;
        }
        if (a->view == VIEW_RACK && plugin_touch(a, in)) return;
        Ctl k[24];
        int n = panel_ctls(a, k), best = -1, bd = 1 << 30;
        for (int i = 0; i < n; i++) {
            int dx = in->tx - k[i].cx, dy = in->ty - k[i].cy, d = dx * dx + dy * dy;
            if (d < bd && abs(dx) < 24 && dy > -k[i].r - 16 && dy < k[i].r + 14) {
                bd = d;
                best = i;
            }
        }
        if (best < 0) return;
        ParamInfo pi;
        param_info(a, k[best].p, &pi);
        a->twParam = k[best].p;
        a->param = k[best].p;
        a->twStart = pi.val;
        a->twPreview = pi.val;
        a->dirtyTop = 1;
        return;
    }
    if (a->twParam < 0) return;
    ParamInfo pi;
    int p = a->twParam;
    param_info(a, p, &pi);
    int range = pi.max - pi.min, dy = in->startY - in->ty;
    int v;
    if (p == P_BPM) v = a->twStart + dy / 3;
    else if (range <= 8) v = a->twStart + dy / 14;
    else {
        static const int px[3] = { 160, 100, 60 };
        v = a->twStart + dy * range / px[a->setKnob < 0 || a->setKnob > 2 ? 1 : a->setKnob];
    }
    if (v < pi.min) v = pi.min;
    if (v > pi.max) v = pi.max;
    if (v != pi.val) param_set(a, p, v);
}

static void draw_view(App *a, Surf *s)
{
    gfx_fill(s, 0, 0, GW, GH, C_WIN);
    switch (a->view) {
    case VIEW_PLAYLIST: pl_draw(a, s); break;
    case VIEW_RACK: rack_draw(a, s); break;
    case VIEW_PIANO: piano_draw(a, s); break;
    case VIEW_MIXER: mixer_draw(a, s); break;
    case VIEW_BROWSER: browser_draw(a, s); break;
    case VIEW_PADS: pads_draw(a, s); break;
    default: break;
    }
    draw_dock(a, s);
    tut_draw_bot(a, s);
}

static void draw_share_bot(App *a, Surf *s)
{
    gfx_fill(s, 0, 0, GW, DOCK_Y, C_WIN);
    gfx_grad(s, 0, 0, GW, TITLE_H - 1, C_TITLE_TOP, C_TITLE_BOT);
    gfx_text(s, F_BODY, 8, 1, "Exported", C_TEXT);
    ui_close(s, GW - 7, 8);
    gfx_text_fit(s, F_SMALL, 70, 3, 180, a->sharePath, C_TEXT);
    gfx_text(s, F_SMALL, 8, 24, "The WAV is in dsfl/exports on the SD card, with", C_TEXT);
    gfx_text(s, F_SMALL, 8, 36, "the picture on the top screen for posting.", C_TEXT);
    gfx_text(s, F_SMALL, 8, 60, "To get them on your phone or laptop, tap Wi-Fi", C_TEXT_DIM);
    gfx_text(s, F_SMALL, 8, 72, "and open the address it shows.", C_TEXT_DIM);
    ui_button(s, 44, 128, 80, 16, "Wi-Fi", 0);
    ui_button(s, 132, 128, 80, 16, "Done", 1);
}

static void draw_panel(App *a, Surf *s)
{
    gfx_fill(s, 0, 0, GW, GH, C_DESK);
    draw_toolbar(a, s);
    draw_hint(a, s);
    switch (a->view) {
    case VIEW_PLAYLIST: pl_top(a, s); break;
    case VIEW_RACK: rack_top(a, s); break;
    case VIEW_PIANO: piano_top(a, s); break;
    case VIEW_MIXER: mixer_top(a, s); break;
    case VIEW_BROWSER: browser_top(a, s); break;
    case VIEW_PADS: pads_top(a, s); break;
    default: break;
    }
    tut_draw_top(a, s);
}

typedef struct {
    int16_t x, y, w, h;
} OvRect;
static Col s_clean[2][GW * GH];
static OvRect s_ov[2][4];
static int s_ovN[2], s_ovValid[2], s_ovCur;

static Surf *s_ovSurf;
void ui_ov_rect(int x, int y, int w, int h)
{
    if (s_ovSurf) ui_rows(s_ovSurf, y, y + h);
    if (s_ovN[s_ovCur] < 4) s_ov[s_ovCur][s_ovN[s_ovCur]++] = (OvRect){ (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h };
}

static void ov_restore(Surf *s, int k)
{
    for (int i = 0; i < s_ovN[k]; i++) {
        OvRect r = s_ov[k][i];
        ui_rows(s, r.y, r.y + r.h);
        if (r.x < 0) {
            r.w += r.x;
            r.x = 0;
        }
        if (r.y < 0) {
            r.h += r.y;
            r.y = 0;
        }
        if (r.x + r.w > GW) r.w = GW - r.x;
        if (r.y + r.h > GH) r.h = GH - r.y;
        if (r.w <= 0 || r.h <= 0) continue;
        for (int j = 0; j < r.h; j++) memcpy(&s->px[(r.y + j) * GW + r.x], &s_clean[k][(r.y + j) * GW + r.x], r.w * sizeof(Col));
    }
    s_ovN[k] = 0;
}

static int has_heads(App *a, int k)
{
    if (a->webOpen) return 0;
    if (k == 1 && a->shareOpen) return 0;
    if (a->view == VIEW_PIANO || a->view == VIEW_PLAYLIST) return k == 0 || !swapped(a);
    return 0;
}

static void draw_heads(App *a, Surf *s, int k)
{
    s_ovCur = k;
    s_ovSurf = s;
    if (k == 0) {
        if (a->view == VIEW_PIANO) piano_head(a, s);
        else if (a->view == VIEW_PLAYLIST) pl_head(a, s);
    } else {
        if (a->view == VIEW_PIANO) piano_top_head(a, s);
        else if (a->view == VIEW_PLAYLIST) pl_top_head(a, s);
    }
}

static void draw_bar(App *a, Surf *s)
{
    draw_toolbar(a, s);
    if (swapped(a)) draw_tweak_hint(a, s);
    else draw_hint(a, s);
}

static int draw_ui(App *a)
{
    static unsigned frame, lastPanel;
    int out = 0;
    frame++;
    int sw = swapped(a);
    Surf *vs = sw ? &g_top : &g_bot, *ps = sw ? &g_bot : &g_top;
    int vbit = sw ? 2 : 1, pbit = sw ? 1 : 2;
    if (a->dd && !sw) a->headDirty = 0;
    int botFull = 0;

    static int visWas, shareWas;
    int va = vis_active(a);
    if (va != visWas) {
        visWas = va;
        a->dirtyBar = 1;
    }
    if (a->shareOpen + 2 * a->webOpen != shareWas) {
        shareWas = a->shareOpen + 2 * a->webOpen;
        a->dirtyTop = a->dirtyBot = 1;
    }

    if (a->expOpen == 1 && !a->popup) {
        if (a->dirtyBot) {
            a->expOpen = 0;
            int keepTop = a->dirtyTop;
            a->dirtyTop = 0;
            ui_draw(a);
            a->dirtyTop = keepTop;
            a->expOpen = 1;
            export_draw(a, &g_bot);
            ui_rows(&g_bot, 0, GH);
            a->dirtyBot = 0;
            out |= 1;
        }
        return out;
    }
    if (a->popup) {
        if (a->dirtyBot) {
            a->popup = 0;
            int keepTop = a->dirtyTop;
            a->dirtyTop = 0;
            ui_draw(a);
            a->dirtyTop = keepTop;
            a->popup = 1;
            popup_draw(a, &g_bot);
            ui_rows(&g_bot, 0, GH);
            a->dirtyBot = 0;
            out |= 1;
        }
        return out;
    }
    if (a->webOpen) {
        if (a->dirtyBot) {
            out |= 1;
            web_bot(a, &g_bot);
            web_foot(&g_bot);
            gfx_blend(&g_bot, 0, DOCK_Y, GW, GH - DOCK_Y, C_DESK, 10);
            s_ovValid[0] = 0;
            ui_rows(&g_bot, 0, GH);
        }
    } else if (a->shareOpen) {
        if (a->dirtyBot) {
            out |= 1;
            draw_share_bot(a, &g_bot);
            draw_dock(a, &g_bot);
            s_ovValid[0] = 0;
            ui_rows(&g_bot, 0, GH);
        }
    } else if (a->chopOpen) {
        if (a->dirtyBot) {
            out |= 1;
            chop_draw(a, &g_bot);
            draw_dock(a, &g_bot);
            s_ovValid[0] = 0;
            ui_rows(&g_bot, 0, GH);
        }
    } else if (a->kbOpen) {
        if (a->dirtyBot) {
            out |= 1;
            kb_draw(a, &g_bot);
            draw_dock(a, &g_bot);
            s_ovValid[0] = 0;
            ui_rows(&g_bot, 0, GH);
        }
    } else if (a->fileOpen) {
        if (a->dirtyBot) {
            out |= 1;
            menu_draw(a, &g_bot);
            draw_dock(a, &g_bot);
            s_ovValid[0] = 0;
            ui_rows(&g_bot, 0, GH);
        } else if (menu_tick(a, &g_bot)) out |= 1;
    } else if (a->dirtyBot) {
        out |= vbit;
        if (!sw) botFull = 1;
        draw_view(a, vs);
        ui_rows(vs, 0, GH);
        s_ovValid[0] = has_heads(a, 0);
        if (s_ovValid[0]) {
            memcpy(s_clean[0], vs->px, sizeof(s_clean[0]));
            s_ovN[0] = 0;
            draw_heads(a, vs, 0);
        }
    } else if (!(a->dd && !sw)) {
        if (a->view == VIEW_RACK && rack_partial(a, vs)) out |= vbit;
        if (a->view == VIEW_MIXER && mixer_partial(a, vs)) out |= vbit;
        if (a->view == VIEW_PADS && pads_partial(a, vs)) out |= vbit;
        if (a->headDirty && s_ovValid[0] && has_heads(a, 0)) {
            ov_restore(vs, 0);
            draw_heads(a, vs, 0);
            out |= vbit;
        }
    }

    static int lastSw = -1;
    int panelFull = a->dirtyTop && (sw != lastSw || !(a->touchHeld && frame - lastPanel < 3));
    if (panelFull) lastSw = sw;
    if (panelFull) {
        out |= pbit;
        if (sw) botFull = 1;
        lastPanel = frame;
        ui_rows(ps, 0, GH);
        if (a->webOpen) web_top(a, &g_top);
        else if (a->shareOpen) share_draw_card(a, &g_top, 0, 0);
        else if (sw) {
            draw_toolbar(a, ps);
            if (a->view == VIEW_RACK) plugin_draw(a, ps);
            else draw_tweak_panel(a, ps);
            draw_dock(a, ps);
        } else draw_panel(a, ps);
        s_ovValid[1] = has_heads(a, 1);
        if (s_ovValid[1]) {
            memcpy(s_clean[1], ps->px, sizeof(s_clean[1]));
            s_ovN[1] = 0;
            draw_heads(a, ps, 1);
        }
        a->dirtyTop = 0;
        a->dirtyBar = 0;
    } else {
        if (a->dirtyBar && (a->shareOpen || a->webOpen)) a->dirtyBar = 0;
        if (a->dirtyBar) {
            if (sw && a->view == VIEW_RACK) {
                draw_toolbar(a, ps);
                ui_rows(ps, 0, TOOLBAR_H);
            } else {
                draw_bar(a, ps);
                ui_rows(ps, 0, HINT_Y + HINT_H);
            }
            out |= pbit;
            a->dirtyBar = 0;
        }
        if (a->headDirty && s_ovValid[1] && has_heads(a, 1) && !(a->dd && sw)) {
            ov_restore(ps, 1);
            draw_heads(a, ps, 1);
            out |= pbit;
        }
        if (va && (frame & 1) && a->statusTimer <= 0) {
            vis_strip(a, ps, VIS_X, HINT_Y + 1, VIS_W, HINT_H - 2);
            ui_rows(ps, HINT_Y, HINT_Y + HINT_H);
            out |= pbit;
        }
    }
    if (a->waveDirty) {
        if (!panelFull && sw && a->view == VIEW_RACK && a->plugOpen && !a->dd && !a->shareOpen) {
            plugin_wave_partial(a, ps);
            out |= pbit;
        }
        a->waveDirty = 0;
    }
    if (a->dd && ((out & 1) || a->ddDirty)) {
        int n = dd_count(a), vis = n < DD_VIS ? n : DD_VIS;
        dd_draw(a, &g_bot, botFull);
        ui_rows(&g_bot, a->ddY, a->ddY + vis * DD_ROW + 2 + (botFull ? 3 : 0));
        out |= 1;
    }
    a->ddDirty = 0;
    a->dirtyBot = 0;
    a->headDirty = 0;
    return out;
}

int ui_draw(App *a)
{
    static unsigned n;
    int out = draw_ui(a);
    if (vis_full_on()) {
        out &= ~2; /* the visualizer owns the top screen */
        if (++n & 1) {
            vis_full(a, &g_top);
            ui_rows(&g_top, 0, GH);
            out |= 2;
        }
    }
    return out;
}

void ui_input(App *a, Input *in)
{
    preset_tick(a);
    a->touchHeld = in->touching;
    a->frameNo++;
    if (a->popup) {
        if ((in->tdown && in->ty < DOCK_Y) || (in->down & (KEY_A | KEY_B))) {
            a->popup = 0;
            ui_mark_all(a);
        }
        return;
    }
    if (a->shareOpen) {
        if (in->tdown && in->ty >= 126 && in->ty < 146 && in->tx >= 44 && in->tx < 124) {
            a->shareOpen = 0;
            act_web_open(a);
            return;
        }
        if (in->tdown || (in->down & (KEY_A | KEY_B))) {
            a->shareOpen = 0;
            ui_mark_all(a);
        }
        return;
    }
    if (a->kbOpen) {
        kb_input(a, in);
        return;
    }
    if ((a->expOpen || a->chopOpen) && in->tdown && in->ty >= DOCK_Y && dock_hit(in->tx) == -2) {
        int pg = a->expOpen ? HP_EXPORT : HP_CHOP;
        a->expOpen = a->chopOpen = 0;
        a->helpPage = pg;
        a->helpMore = 0;
        act_open_menu(a, 3);
        return;
    }
    if (a->expOpen) {
        export_input(a, in);
        return;
    }
    if (a->chopOpen) {
        if (in->tdown && in->ty >= DOCK_Y) {
            a->chopOpen = 0;
            ui_mark_all(a);
        } else {
            chop_input(a, in);
            return;
        }
    }
    if (tut_menu_touch(a, in)) return;
    if (a->dd && (in->touching || in->tup) && in->startY < DOCK_Y) {
        dd_touch(a, in);
        return;
    }
    if (a->fileOpen) {
        if ((in->down & KEY_B) && !(a->menuTab == 0 && (a->fileTpl || a->fileConfirm))) {
            a->fileOpen = 0;
            ui_mark_all(a);
            return;
        }
        menu_keys(a, in);
        if (in->tdown && in->ty >= DOCK_Y) {
            a->fileOpen = 0;
            a->fileTpl = 0;
        } else {
            if (in->touching) menu_touch(a, in);
            return;
        }
    }
    if (in->tdown && in->tx < 15 &&
            ((!swapped(a) && in->ty < TITLE_H) || (swapped(a) && a->view == VIEW_RACK && in->ty >= 22 && in->ty < 37))) {
        act_open_menu(a, a->menuTab);
        return;
    }
    if (in->tdown && in->ty >= DOCK_Y) {
        int v = dock_hit(in->tx);
        a->dd = 0;
        if (v == -2) {
            if (a->tut) {
                a->tutMenu = !a->tutMenu;
                ui_mark_all(a);
                return;
            }
            a->helpPage = help_page_for_view(a->view);
            a->helpMore = 0;
            act_open_menu(a, 3);
            return;
        }
        if (v < 0) {
            int on = !swapped(a);
            a->tweak = on;
            a->plugOpen = on && a->view == VIEW_RACK;
            a->twParam = -1;
            a->drag = 0;
            app_status(a, on ? (a->view == VIEW_RACK ? "Plugin window: twist the knobs" : "Tweak mode: twist the knobs")
                             : "Editor back on the touch screen");
        } else act_set_view(a, (View)v);
        ui_mark_all(a);
        return;
    }
    if (((in->down & KEY_L) && (in->held & KEY_R)) || ((in->down & KEY_R) && (in->held & KEY_L))) {
        act_set_view(a, (View)((a->view + 1) % VIEW_COUNT));
        return;
    }
    if (in->touching && in->startY >= DOCK_Y) return;

    if (!param_valid(a, a->param)) {
        int l[MAX_VIEW_PARAMS];
        view_params(a, l);
        a->param = l[0];
    }
    int ownDpad = a->view == VIEW_PLAYLIST || a->view == VIEW_PADS || (a->view == VIEW_RACK && rack_owns_dpad(a));
    if ((in->down & KEY_X) && a->view != VIEW_PLAYLIST && a->view != VIEW_PADS) {
        param_next(a);
        ui_mark_all(a);
    }
    if (a->view == VIEW_PADS) {
    } else if (ownDpad) {
        if ((in->held & KEY_Y) && (in->down & KEY_LEFT)) act_set_pattern(a, (a->proj.curPat + DSFL_PATTERNS - 1) % DSFL_PATTERNS);
        if ((in->held & KEY_Y) && (in->down & KEY_RIGHT)) act_set_pattern(a, (a->proj.curPat + 1) % DSFL_PATTERNS);
    } else if (!(in->held & KEY_Y)) {
        int big = (in->held & KEY_R) != 0;
        if (in->rep & KEY_LEFT) ui_param_adjust(a, -1, big);
        if (in->rep & KEY_RIGHT) ui_param_adjust(a, +1, big);
    } else {
        if (in->down & KEY_LEFT) act_set_pattern(a, (a->proj.curPat + DSFL_PATTERNS - 1) % DSFL_PATTERNS);
        if (in->down & KEY_RIGHT) act_set_pattern(a, (a->proj.curPat + 1) % DSFL_PATTERNS);
    }

    int sw = swapped(a);
    int touch = !sw && (in->touching || in->tup);
    if (sw && (in->touching || in->tup)) tweak_touch(a, in);
    switch (a->view) {
    case VIEW_PLAYLIST:
        pl_keys(a, in);
        if (touch) pl_touch(a, in);
        break;
    case VIEW_RACK:
        rack_keys(a, in);
        if (touch) rack_touch(a, in);
        break;
    case VIEW_PIANO:
        piano_keys(a, in);
        if (touch) piano_touch(a, in);
        break;
    case VIEW_MIXER:
        mixer_keys(a, in);
        if (touch) mixer_touch(a, in);
        break;
    case VIEW_BROWSER:
        browser_keys(a, in);
        if (touch) browser_touch(a, in);
        break;
    case VIEW_PADS:
        pads_keys(a, in);
        if (touch) pads_touch(a, in);
        break;
    default: break;
    }
}
