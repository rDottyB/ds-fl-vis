#include <stdlib.h>
#include <string.h>
#include "skin.h"

const char *const k_roleName[ROLE_COUNT] = { "Back", "Panel", "Text", "Accent", "Steps", "Meters" };

const uint32_t k_swatch[SKIN_SWATCHES] = {
    0x101418,
    0x1C1D20,
    0x2B2F3A,
    0x3A2A40,
    0x1E3A2E,
    0x3D2B1F,
    0x0F380F,
    0x343D43,
    0x5A666E,
    0x7A5C8C,
    0x4F7CAC,
    0x3FA7A0,
    0x5E9440,
    0xB0803A,
    0xA44E47,
    0xC05A8C,
    0xF7941D,
    0xFFD23F,
    0x7DD34F,
    0x2EC4B6,
    0x3A86FF,
    0x8338EC,
    0xFF006E,
    0xE0574F,
    0xFFFFFF,
    0xDCE2E6,
    0xFFE3EE,
    0xFFD6A5,
    0xCAFFBF,
    0x9BF6FF,
    0xBDB2FF,
    0xFFC6FF,
};

static const uint32_t k_roles[SKIN_COUNT][ROLE_COUNT] = {
    { 0x343D43, 0x5A666E, 0xDCE2E6, 0xF7941D, 0x76565F, 0x7DD34F },
    { 0x18191C, 0x303338, 0xE6E6E6, 0xFF8A1F, 0x6E3E52, 0x5FD07A },
    { 0x346856, 0x88C070, 0xE0F8D0, 0xE0F8D0, 0x88C070, 0xE0F8D0 },
    { 0xFFE6F0, 0xF8C3D9, 0x5B3A66, 0xFF4F9A, 0x8FD3F5, 0x5CCFA0 },
    { 0x343D43, 0x5A666E, 0xDCE2E6, 0xF7941D, 0x76565F, 0x7DD34F },
    /* back, panel, text, accent, steps, meters */
    { 0x221040, 0x45277A, 0xF3E8FF, 0xFF4FD8, 0x2EC4F6, 0x5CFFE1 }, /* Vapor */
    { 0x2D1420, 0x6B2D3C, 0xFFEBD6, 0xFFB000, 0xC0457A, 0xFF7A3D }, /* Sunset */
    { 0x08202E, 0x12455C, 0xDDF6FF, 0x00D5C8, 0x3A6FD8, 0x6FF2A0 }, /* Ocean */
    { 0x030A05, 0x0F2A17, 0xB8FFC4, 0x39FF5A, 0x1F8A3C, 0x39FF5A }, /* Matrix */
    { 0x1A0A0E, 0x3D1620, 0xFFE4EA, 0xFF2E5F, 0x8A3A8C, 0xFFB3C6 }, /* Cherry */
};

static uint32_t s_mine[ROLE_COUNT];
static int s_id = SKIN_CLASSIC, s_mineInit;
static Col *s_lut;
static int s_light;

typedef struct {
    int r, g, b;
} RGB;
static RGB s_role[ROLE_COUNT];

static RGB rgb_of(uint32_t h)
{
    RGB c = { (int)(h >> 16) & 255, (int)(h >> 8) & 255, (int)h & 255 };
    return c;
}
static RGB mixc(RGB a, RGB b, int t256)
{
    RGB c = { a.r + (b.r - a.r) * t256 / 256, a.g + (b.g - a.g) * t256 / 256, a.b + (b.b - a.b) * t256 / 256 };
    return c;
}
static int lum(RGB c) { return (c.r * 77 + c.g * 150 + c.b * 29) >> 8; }
static int cl8(int v) { return v > 255 ? 255 : v; }
static RGB scale(RGB c, int k256)
{
    RGB o = { cl8(c.r * k256 / 256), cl8(c.g * k256 / 256), cl8(c.b * k256 / 256) };
    return o;
}
static Col col_of(RGB c)
{
    return RGBC(c.r < 0 ? 0 : c.r > 255 ? 255 : c.r, c.g < 0 ? 0 : c.g > 255 ? 255 : c.g, c.b < 0 ? 0 : c.b > 255 ? 255 : c.b);
}

uint32_t skin_mine(int role)
{
    if (!s_mineInit) {
        memcpy(s_mine, k_roles[SKIN_MINE], sizeof(s_mine));
        s_mineInit = 1;
    }
    return s_mine[role];
}
int skin_get(void) { return s_id; }
int skin_is_light(void) { return s_id != SKIN_CLASSIC && s_id != SKIN_GAMEBOY && s_light; }

void skin_copy_to_mine(int from)
{
    for (int r = 0; r < ROLE_COUNT; r++) s_mine[r] = k_roles[from][r];
    s_mineInit = 1;
}

void skin_set_mine(int role, uint32_t rgb)
{
    skin_mine(0);
    s_mine[role] = rgb;
    if (s_id == SKIN_MINE) skin_set(SKIN_MINE);
}

static int hue_of(RGB c, int mx, int mn)
{
    int d = mx - mn;
    if (d <= 0) return 0;
    int h;
    if (mx == c.r) h = 60 * (c.g - c.b) / d;
    else if (mx == c.g) h = 120 + 60 * (c.b - c.r) / d;
    else h = 240 + 60 * (c.r - c.g) / d;
    return h < 0 ? h + 360 : h;
}

static Col map_one(RGB src, const RGB *role, int light)
{
    int L = lum(src);
    int mx = src.r > src.g ? (src.r > src.b ? src.r : src.b) : (src.g > src.b ? src.g : src.b);
    int mn = src.r < src.g ? (src.r < src.b ? src.r : src.b) : (src.g < src.b ? src.g : src.b);
    int S = mx ? (mx - mn) * 256 / mx : 0, H = hue_of(src, mx, mn);

    if (s_id == SKIN_GAMEBOY) {
        static const uint32_t gb[4] = { 0x081820, 0x346856, 0x88C070, 0xE0F8D0 };
        int q = L + S * 40 / 256;
        return col_of(rgb_of(gb[q < 48 ? 0 : q < 128 ? 1 : q < 182 ? 2 : 3]));
    }
    if (S > 140 && (H < 14 || H > 346) && mx > 150) return col_of(src);

    RGB bg = role[ROLE_BG], pn = role[ROLE_PANEL], tx = role[ROLE_TEXT];
    RGB wh = rgb_of(0xFFFFFF);
    RGB sh = light ? mixc(bg, wh, 120) : scale(bg, 140), sh2 = light ? mixc(bg, wh, 210) : scale(bg, 70);
    RGB top = light ? mixc(tx, rgb_of(0), 60) : mixc(tx, rgb_of(0xFFFFFF), 120);
    static const int stopL[7] = { 0, 30, 58, 100, 140, 222, 255 };
    RGB stopC[7] = { sh2, sh, bg, pn, mixc(pn, tx, light ? 215 : 150), tx, top };
    RGB grey = top;
    for (int i = 0; i < 6; i++)
        if (L <= stopL[i + 1]) {
            grey = mixc(stopC[i], stopC[i + 1], (L - stopL[i]) * 256 / (stopL[i + 1] - stopL[i]));
            break;
        }
    int thr = (H >= 170 && H < 260) ? 80 : 28;
    int w = (S - thr) * 5;
    if (w < 0) w = 0;
    if (w > 256) w = 256;
    if (!w) return col_of(grey);

    int fam = (H >= 14 && H < 66) ? ROLE_ACCENT : (H >= 66 && H < 170) ? ROLE_METERS : ROLE_STEPS;
    static const int refL[ROLE_COUNT] = { 0, 0, 0, 152, 99, 171 };
    RGB t = role[fam];
    int k = L * 256 / refL[fam];
    RGB sat;
    if (!light) sat = k <= 256 ? scale(t, k < 40 ? 40 : k) : mixc(t, rgb_of(0xFFFFFF), (k - 256) > 200 ? 200 : k - 256);
    else {
        if (k <= 256) {
            int f = (256 - k) * 220 / 256;
            sat = mixc(t, rgb_of(0xFFFFFF), f);
        } else sat = mixc(t, rgb_of(0), (k - 256) > 160 ? 160 : k - 256);
    }
    return col_of(mixc(grey, sat, w));
}

Col skin_map(Col c);
void skin_set(int id)
{
    s_id = id < 0 || id >= SKIN_COUNT ? SKIN_CLASSIC : id;
    gfx_set_crisp(0);
    gfx_set_text_map(NULL);
    if (s_id == SKIN_CLASSIC) return;
    if (!s_lut) s_lut = (Col *)malloc(32768 * sizeof(Col));
    if (!s_lut) {
        s_id = SKIN_CLASSIC;
        return;
    }
    for (int r = 0; r < ROLE_COUNT; r++) s_role[r] = rgb_of(s_id == SKIN_MINE ? skin_mine(r) : k_roles[s_id][r]);
    s_light = lum(s_role[ROLE_BG]) > lum(s_role[ROLE_TEXT]);

    memset(s_lut, 0, 32768 * sizeof(Col));
    gfx_set_text_map(skin_map);
}

static Col lut_get(Col c)
{
    Col *e = &s_lut[c & 0x7FFF];
    if (!*e) {
        RGB src = { (c & 31) * 255 / 31, ((c >> 5) & 31) * 255 / 31, ((c >> 10) & 31) * 255 / 31 };
        *e = map_one(src, s_role, s_light);
    }
    return *e;
}

Col skin_map(Col c) { return !(c & 0x8000) ? (Col)(c | 0x8000) : (s_id == SKIN_CLASSIC || !s_lut) ? c : lut_get(c); }

int skin_apply(const Col *src, Col *dst, int n)
{
    if (s_id == SKIN_CLASSIC || !s_lut) {
        int i = 0;
        while (i < n && (src[i] & 0x8000)) i++;
        if (i == n) return 0;
        for (int k = 0; k < n; k++) dst[k] = (Col)(src[k] | 0x8000);
        return 1;
    }
    const Col *lut = s_lut;
    Col last = (Col)~src[0], out = 0;
    for (int i = 0; i < n; i++) {
        Col c = src[i];
        if (c != last) {
            last = c;
            if (!(c & 0x8000)) out = (Col)(c | 0x8000);
            else {
                out = lut[c & 0x7FFF];
                if (!out) out = lut_get(c);
            }
        }
        dst[i] = out;
    }
    return 1;
}
