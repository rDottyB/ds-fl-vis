#include <unistd.h>
#include "nds.h"
#include "fat.h"
#include "maxmod9.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

u16 VRAM_A[256 * 192];
static u16 s_topVram[256 * 256];
int sim_printf(const char *fmt, ...)
{
    (void)fmt;
    return 0;
}

static mm_stream_func s_cb;
static unsigned s_rate;
static FILE *s_wav;
static unsigned long s_frames;
static double s_carry;
static int s_ime = 1;
static long s_irqLocked;
bool mmInit(mm_ds_system *s)
{
    (void)s;
    return true;
}
void mmStreamOpen(mm_stream *s)
{
    s_cb = s->callback;
    s_rate = s->sampling_rate;
}
void mmStreamClose(void) { s_cb = NULL; }
int enterCriticalSection(void)
{
    int o = s_ime;
    s_ime = 0;
    return o;
}
void leaveCriticalSection(int o) { s_ime = o; }
static u16 s_tick;
u16 timerTick(int t)
{
    (void)t;
    return s_tick += 7;
}
bool setCpuClock(bool s)
{
    (void)s;
    return true;
}
static void audio_irq(double ms)
{
    if (!s_cb) return;
    if (!s_ime) {
        s_irqLocked++;
        return;
    }
    s_carry += s_rate * ms / 1000.0;
    static int16_t buf[4096 * 2];
    while (s_carry >= 256) {
        s_cb(256, buf, MM_STREAM_16BIT_STEREO);
        fwrite(buf, 4, 256, s_wav);
        s_frames += 256;
        s_carry -= 256;
    }
}

static u32 kDown, kHeld, kPrevHeld;
static int tx, ty;
typedef struct {
    long frame;
    u32 held;
    int x, y;
} Ev;
static Ev script[4096];
static int nScript;
static long frame;
static void ev(long f, u32 held, int x, int y) { script[nScript++] = (Ev){ f, held, x, y }; }
static void tap(long f, u32 mods, int x, int y)
{
    ev(f, mods | KEY_TOUCH, x, y);
    ev(f + 1, mods | KEY_TOUCH, x, y);
}
static void press(long f, u32 k) { ev(f, k, 0, 0); }
static void hold(long f0, long f1, u32 k)
{
    for (long f = f0; f <= f1; f++) ev(f, k, 0, 0);
}
static long s_fuzzFrom;
static unsigned long long s_fz;
static int s_fzLeft, s_fzGap, s_fzX, s_fzY, s_fzDX, s_fzDY;
static u32 s_fzHeld;
static unsigned fz_rand(void)
{
    s_fz = s_fz * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)(s_fz >> 33);
}
static u32 fuzz_input(void)
{
    static const u32 k[] = { KEY_A, KEY_B, KEY_X, KEY_Y, KEY_L, KEY_R, KEY_START, KEY_SELECT, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT };
    if (s_fzGap) {
        s_fzGap = 0;
        return 0;
    }
    if (s_fzLeft <= 0) {
        unsigned r = fz_rand() % 100;
        s_fzLeft = 1 + fz_rand() % 10;
        s_fzHeld = 0;
        s_fzDX = s_fzDY = 0;
        if (r < 2) {
            s_fzHeld = KEY_LID;
            s_fzLeft = 1;
        } else if (r < 8) s_fzLeft = 2 + fz_rand() % 20;
        else if (r < 55) {
            s_fzHeld = KEY_TOUCH;
            s_fzX = fz_rand() % 256;
            s_fzY = fz_rand() % 192;
            if (fz_rand() % 5 == 0) s_fzHeld |= k[fz_rand() % 12];
            if (fz_rand() % 6 == 0) s_fzLeft = 20 + fz_rand() % 40;
        } else if (r < 67) {
            s_fzHeld = KEY_TOUCH;
            s_fzX = fz_rand() % 256;
            s_fzY = fz_rand() % 192;
            s_fzDX = (int)(fz_rand() % 9) - 4;
            s_fzDY = (int)(fz_rand() % 9) - 4;
            s_fzLeft = 5 + fz_rand() % 40;
        } else {
            s_fzHeld = k[fz_rand() % 12];
            if (fz_rand() % 3 == 0) s_fzHeld |= k[fz_rand() % 12];
        }
    }
    if (--s_fzLeft <= 0) s_fzGap = 1;
    static int noDock = -1;
    if (noDock < 0) noDock = getenv("FUZZ_STAY") != NULL;
    if (noDock) s_fzHeld &= ~(u32)(KEY_B | KEY_X | KEY_SELECT | KEY_L);
    if (noDock && s_fzY > 170) s_fzY = 170;
    if (s_fzHeld & KEY_TOUCH) {
        s_fzX += s_fzDX;
        s_fzY += s_fzDY;
        if (s_fzX < 0) s_fzX = 0;
        if (s_fzX > 255) s_fzX = 255;
        if (s_fzY < 0) s_fzY = 0;
        if (s_fzY > 191) s_fzY = 191;
        tx = s_fzX;
        ty = s_fzY;
    }
    return s_fzHeld;
}

void scanKeys(void)
{
    u32 h = 0;
    if (s_fuzzFrom && frame >= s_fuzzFrom) {
        h = fuzz_input();
        kDown = h & ~kPrevHeld;
        kHeld = h;
        kPrevHeld = h;
        return;
    }
    for (int i = 0; i < nScript; i++)
        if (script[i].frame == frame) {
            h |= script[i].held;
            if (script[i].held & KEY_TOUCH) {
                tx = script[i].x;
                ty = script[i].y;
            }
        }
    kDown = h & ~kPrevHeld;
    kHeld = h;
    kPrevHeld = h;
}
u32 keysDown(void) { return kDown; }
u32 keysHeld(void) { return kHeld; }
u32 keysDownRepeat(void) { return kDown; }
void keysSetRepeat(u8 a, u8 b)
{
    (void)a;
    (void)b;
}
void touchRead(touchPosition *d)
{
    d->px = (u16)tx;
    d->py = (u16)ty;
}

void soundEnable(void) {}
void soundKill(int id) { (void)id; }
int soundPlaySample(const void *d, SoundFormat f, u32 s, u16 fr, u8 v, u8 p, bool l, u16 lp)
{
    (void)d;
    (void)f;
    (void)s;
    (void)fr;
    (void)v;
    (void)p;
    (void)l;
    (void)lp;
    return -1;
}
bool isDSiMode(void) { return true; }
void DC_InvalidateRange(const void *b, u32 s)
{
    (void)b;
    (void)s;
}
void DC_FlushRange(const void *b, u32 s)
{
    (void)b;
    (void)s;
}
bool fatInitDefault(void) { return true; }
void defaultExceptionHandler(void) {}
static int s_sleeps;
void systemSleep(void)
{
    s_sleeps++;
    fprintf(stderr, "SLEEP %d at frame %ld\n", s_sleeps, (long)frame);
}
void disableSleep(void) {}
void lcdMainOnBottom(void) {}
void lcdMainOnTop(void) {}
void videoSetMode(u32 m) { (void)m; }
void videoSetModeSub(u32 m) { (void)m; }
void vramSetBankA(VRAM_A_TYPE a) { (void)a; }
void vramSetBankC(VRAM_C_TYPE c) { (void)c; }
void timerStart(int t, ClockDivider d, u16 k, VoidFn cb)
{
    (void)t;
    (void)d;
    (void)k;
    (void)cb;
}
void irqSet(u32 i, VoidFn h)
{
    (void)i;
    (void)h;
}
void irqEnable(u32 i) { (void)i; }
void swiWaitForIRQ(void) {}
int bgInitSub(int l, int t, int s, int m, int ti)
{
    (void)l;
    (void)t;
    (void)s;
    (void)m;
    (void)ti;
    return 7;
}
u16 *bgGetGfxPtr(int id)
{
    (void)id;
    return s_topVram;
}
void dmaCopy(const void *src, void *dst, u32 size) { memcpy(dst, src, size); }
void dmaCopyWords(int ch, const void *src, void *dst, u32 size)
{
    (void)ch;
    memcpy(dst, src, size);
}
PrintConsole *consoleInit(PrintConsole *c, int l, BgType t, BgSize s, int m, int ti, bool md, bool lg)
{
    (void)l;
    (void)t;
    (void)s;
    (void)m;
    (void)ti;
    (void)md;
    (void)lg;
    return c;
}

static FILE *s_cutLog;
void sim_log_cut(const char *t, int w, int maxw)
{
    if (!s_cutLog) s_cutLog = fopen("/tmp/sim/cut.txt", "w");
    if (s_cutLog) fprintf(s_cutLog, "%d>%d|%s\n", w, maxw, t);
}

typedef struct {
    const void *s;
    int x, y, w, h, obj;
    long f;
    char t[40];
} TxtBox;
static TxtBox s_tb[768];
static int s_ntb;
static FILE *s_ovLog;
static char s_ovSeen[400][96];
static int s_ovSeenN;
static const char *next_shot_name(void);
void sim_text_clear(const void *s, int x, int y, int w, int h)
{
    int j = 0;
    for (int i = 0; i < s_ntb; i++) {
        TxtBox *b = &s_tb[i];
        int ix = (x + w < b->x + b->w ? x + w : b->x + b->w) - (x > b->x ? x : b->x);
        int iy = (y + h < b->y + b->h ? y + h : b->y + b->h) - (y > b->y ? y : b->y);
        int hit = b->s == s && ix > 0 && iy > 0 && ix * iy * 2 >= b->w * b->h;
        if (!hit) s_tb[j++] = *b;
    }
    s_ntb = j;
}
typedef struct {
    const void *s;
    TxtBox b;
    char t[40];
    int x, y;
} PendOv;
static PendOv s_pend[64];
static int s_pendN;
static void ov_log(const TxtBox *b, const char *t, int x, int y);
static void pend_flush(void)
{
    for (int i = 0; i < s_pendN; i++) ov_log(&s_pend[i].b, s_pend[i].t, s_pend[i].x, s_pend[i].y);
    s_pendN = 0;
}
void sim_full_repaint(const void *s)
{
    int k = 0;
    for (int i = 0; i < s_pendN; i++)
        if (s_pend[i].s != s) s_pend[k++] = s_pend[i];
    s_pendN = k;
    int j = 0;
    for (int i = 0; i < s_ntb; i++)
        if (s_tb[i].s != s || s_tb[i].f == frame) s_tb[j++] = s_tb[i];
    s_ntb = j;
}
void sim_overlay(const void *s, int x, int y, int w, int h)
{
    int j = 0;
    for (int i = 0; i < s_ntb; i++) {
        TxtBox *b = &s_tb[i];
        int hit = b->s == s && x - 2 < b->x + b->w && b->x < x + w + 2 && y - 2 < b->y + b->h && b->y < y + h + 2;
        if (!hit) s_tb[j++] = *b;
    }
    s_ntb = j;
}
static void ov_log(const TxtBox *b, const char *t, int x, int y)
{
    char key[96];
    snprintf(key, sizeof(key), "%s|%s", b->t, t);
    for (int i = 0; i < s_ovSeenN; i++)
        if (!strcmp(s_ovSeen[i], key)) return;
    if (s_ovSeenN < 400) snprintf(s_ovSeen[s_ovSeenN++], 96, "%s", key);
    if (!s_ovLog) s_ovLog = fopen("/tmp/sim/overlap.txt", "w");
    fprintf(s_ovLog, "%s|%s %d,%d|%s %d,%d|f%ld\n", next_shot_name(), b->t, b->x, b->y, t, x, y, frame);
    fflush(s_ovLog);
}
static void add_box(const void *s, int x, int y, int w, int h, const char *t, int obj)
{
    if (w <= 0 || h <= 0) return;
    for (int i = 0; i < s_ntb; i++) {
        TxtBox *b = &s_tb[i];
        if (b->s != s || (b->obj && obj)) continue;
        if (!obj && !b->obj && !strcmp(b->t, t)) continue;
        if (b->obj && !obj && (!strcmp(b->t, "(button)") || !strcmp(b->t, "(badge)")) && x >= b->x && x + w <= b->x + b->w &&
                y >= b->y - 1 && y + h <= b->y + b->h + 1)
            continue;
        if (obj && !b->obj && (!strcmp(t, "(button)") || !strcmp(t, "(badge)")) && b->x >= x && b->x + b->w <= x + w && b->y >= y - 1 &&
                b->y + b->h <= y + h + 1)
            continue;
        int gx = (b->obj || obj) ? 3 : 0, gy = (b->obj || obj) ? 1 : 0;
        int ox = (x - gx < b->x + b->w) && (b->x - gx < x + w), oy = (y - gy < b->y + b->h) && (b->y - gy < y + h);
        if (ox && oy && !(b->x == x && b->y == y && !obj && !b->obj)) {
            if (b->f != frame && s_pendN < 64) {
                PendOv *q = &s_pend[s_pendN++];
                q->s = s;
                q->b = *b;
                snprintf(q->t, sizeof(q->t), "%s", t);
                q->x = x;
                q->y = y;
            } else ov_log(b, t, x, y);
        }
    }
    if (s_ntb < 768) {
        TxtBox *b = &s_tb[s_ntb++];
        b->s = s;
        b->x = x;
        b->y = y;
        b->w = w;
        b->h = h;
        b->obj = obj;
        b->f = frame;
        snprintf(b->t, sizeof(b->t), "%s", t);
    }
}
void sim_text_add(const void *s, int x, int y, int w, int h, const char *t) { add_box(s, x, y, w, h, t, 0); }
void sim_obj_add(const void *s, int x, int y, int w, int h, const char *what) { add_box(s, x, y, w, h, what, 1); }

static void put_px(FILE *f, u16 c)
{
    if (!(c & 0x8000)) c = 0;
    fputc((c & 31) * 255 / 31, f);
    fputc(((c >> 5) & 31) * 255 / 31, f);
    fputc(((c >> 10) & 31) * 255 / 31, f);
}
static void dump(const char *name)
{
    char p[128];
    snprintf(p, sizeof(p), "/tmp/sim/%s.ppm", name);
    FILE *f = fopen(p, "wb");
    fprintf(f, "P6 256 388 255\n");
    for (int i = 0; i < 256 * 192; i++) put_px(f, s_topVram[i]);
    for (int i = 0; i < 256 * 4; i++) put_px(f, 0);
    for (int i = 0; i < 256 * 192; i++) put_px(f, VRAM_A[i]);
    fclose(f);
}

static FILE *s_vid, *s_touchLog;
static long s_vidFrom = -1;
static void vid_frame(void)
{
    if (!s_vid || frame < s_vidFrom) return;
    static unsigned char row[256 * 3];
    for (int y = 0; y < 388; y++) {
        for (int x = 0; x < 256; x++) {
            u16 c = y < 192 ? s_topVram[y * 256 + x] : y < 196 ? 0 : VRAM_A[(y - 196) * 256 + x];
            if (!(c & 0x8000)) c = 0;
            row[x * 3] = (unsigned char)((c & 31) * 255 / 31);
            row[x * 3 + 1] = (unsigned char)(((c >> 5) & 31) * 255 / 31);
            row[x * 3 + 2] = (unsigned char)(((c >> 10) & 31) * 255 / 31);
        }
        fwrite(row, 1, sizeof(row), s_vid);
    }
    fprintf(s_touchLog, "%ld %d %d %d\n", frame, (kHeld & KEY_TOUCH) ? 1 : 0, tx, ty);
}

static void put16(FILE *f, int v)
{
    fputc(v & 255, f);
    fputc((v >> 8) & 255, f);
}
static void put32(FILE *f, unsigned v)
{
    put16(f, v & 0xFFFF);
    put16(f, v >> 16);
}
static void finish_wav(void)
{
    fseek(s_wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, s_wav);
    put32(s_wav, 36 + s_frames * 4);
    fwrite("WAVEfmt ", 1, 8, s_wav);
    put32(s_wav, 16);
    put16(s_wav, 1);
    put16(s_wav, 2);
    put32(s_wav, s_rate);
    put32(s_wav, s_rate * 4);
    put16(s_wav, 4);
    put16(s_wav, 16);
    fwrite("data", 1, 4, s_wav);
    put32(s_wav, s_frames * 4);
    fclose(s_wav);
}

typedef struct {
    long frame;
    const char *name;
} Shot;
static Shot shots[1024];
static int nShots;
static const char *next_shot_name(void)
{
    const char *best = "(end)";
    long bf = 1L << 40;
    for (int i = 0; i < nShots; i++)
        if (shots[i].frame >= frame && shots[i].frame < bf) {
            bf = shots[i].frame;
            best = shots[i].name;
        }
    return best;
}
static void shot(long f, const char *n) { shots[nShots++] = (Shot){ f, n }; }
static long stopAt;
int sim_live_export;
typedef struct {
    long frame;
    const char *cmd;
} Cmd;
static Cmd cmds[8];
static int nCmds;
static long slowFrom = -1, slowTo = -1;
static void at(long f, const char *c) { cmds[nCmds++] = (Cmd){ f, c }; }

void swiWaitForVBlank(void)
{
    audio_irq(16.715);
    pend_flush();
    frame++;
    for (int i = 0; i < nCmds; i++)
        if (cmds[i].frame == frame) {
            if (system(cmds[i].cmd)) {}
        }
    if (frame >= slowFrom && frame <= slowTo) usleep(16000);
    for (int i = 0; i < nShots; i++)
        if (shots[i].frame == frame) dump(shots[i].name);
    vid_frame();
    if (frame >= stopAt) {
        if (s_vid) {
            fclose(s_vid);
            fclose(s_touchLog);
            FILE *m = fopen("/tmp/sim/video.txt", "w");
            fprintf(m, "%ld %ld %u\n", s_vidFrom, stopAt, s_rate);
            fclose(m);
        }
        finish_wav();
        fprintf(stderr, "audio: %lu frames @ %u Hz (%.1f s); IRQs deferred by locks: %ld\n", s_frames, s_rate, s_frames / (double)s_rate,
                s_irqLocked);
        extern int g_textBad;
        fprintf(stderr, "syrum text off centre or touching its box: %d\n", g_textBad);
        exit(0);
    }
}

#define DOCK(i) (36 * (i) + 18)
#define SWAP 236
#define O 85
#define GW_CLOSE 247
extern int dsfl_main(int, char **);
static int RH(int nch)
{
    int n = nch + 1;
    if (n >= 8) return 19;
    int h = 152 / (n < 6 ? 6 : n);
    return h > 25 ? 25 : h;
}
#define RY(nch, r) (19 + (r) * RH(nch) + RH(nch) / 2)
static void drag(long f0, int x, int y0, int y1, int frames)
{
    for (int i = 0; i <= frames; i++) ev(f0 + i, KEY_TOUCH, x, y0 + (y1 - y0) * i / frames);
}
static void scene(const char *name);
int main(void)
{
    s_wav = fopen("/tmp/sim/output.wav", "wb");
    char hdr[44] = { 0 };
    fwrite(hdr, 1, 44, s_wav);

    shot(40, "00_splash");
    shot(70, "00b_splash_notes");
    tap(72, 0, 186, 96);
    if (getenv("SPLASH_FRAMES"))
        for (int f = 0; f <= 130; f += 2) {
            char *n = malloc(24);
            snprintf(n, 24, "zz_splash%03d", f);
            shot(f, n);
        }
    if (getenv("SCENE")) {
        scene(getenv("SCENE"));
        if (getenv("VIDEO")) {
            s_vid = fopen("/tmp/sim/video.rgb", "wb");
            s_touchLog = fopen("/tmp/sim/touch.txt", "w");
        }
        return dsfl_main(0, NULL);
    }
    shot(O + 8, "01_rack");
    press(O + 12, KEY_START);
    shot(O + 52, "02_rack_playing");
    hold(O + 53, O + 73, KEY_L);
    shot(O + 71, "03_rack_graph");
    tap(O + 75, 0, 67, RY(5, 5));
    shot(O + 80, "03b_picker");
    tap(O + 85, 0, 100, 141);
    shot(O + 95, "03c_synth_plugin");
    tap(O + 100, 0, 60, 44);
    shot(O + 105, "03d_preset_dropdown");
    tap(O + 110, 0, 60, 54 + 2 * 14 + 5);
    tap(O + 120, 0, 148, 96);
    drag(O + 122, 148, 96, 60, 10);
    shot(O + 136, "03e_synth_twist");
    tap(O + 140, 0, GW_CLOSE, 28);
    shot(O + 143, "03e2_synth_top");
    for (int st = 0; st < 16; st += 3) tap(O + 145 + st, 0, 105 + st * 9 + 4, RY(6, 5));
    for (long f = O + 165; f <= O + 195; f++) ev(f, KEY_TOUCH, 105 + 2 * 9 + 4, RY(6, 0));
    shot(O + 197, "03g_step_editor");
    tap(O + 199, 0, 36 + 44 + 2 * 33 + 5, 26 + 20);
    tap(O + 203, 0, 5, 100);
    press(O + 207, KEY_L | KEY_B);
    shot(O + 209, "03i_after_undo");
    tap(O + 210, 0, 67, RY(6, 6));
    tap(O + 215, 0, 100, 87);
    shot(O + 222, "03f_bank");
    tap(O + 224, 0, 60, 44);
    shot(O + 227, "03f2_bank_list");
    tap(O + 229, 0, 60, 54 + 3 * 14 + 5);
    shot(O + 231, "03f3_bank_picked");
    tap(O + 232, 0, GW_CLOSE, 28);
    for (int st = 0; st < 16; st += 4) tap(O + 236 + st, 0, 105 + st * 9 + 4, RY(7, 6));
    tap(O + 254, 0, 50, 7);
    shot(O + 258, "03h_pattern_dropdown");
    tap(O + 262, 0, 50, 7);
    tap(O + 280, 0, DOCK(2), 182);
    shot(O + 300, "04_piano");
    tap(O + 310, 0, 24 + 14 * 6 + 3, 26 + 8 * 4 + 3);
    shot(O + 324, "05_piano_note");
    tap(O + 340, 0, DOCK(0), 182);
    shot(O + 360, "06_playlist");
    tap(O + 370, 0, 42 + 19 * 9 + 5, 27 + 18 * 2 + 5);
    tap(O + 375, 0, 10, 27 + 18 * 1 + 5);
    press(O + 380, KEY_SELECT);
    tap(O + 385, 0, 130, 6);
    tap(O + 392, 0, 60, 17 + 3);
    tap(O + 398, 0, 60, 17 + 14 * 2 + 3);
    tap(O + 406, 0, 60, 17 + 14 * 2 + 3);
    tap(O + 414, 0, 42 + 19 * 0 + 5, 27 + 18 * 4 + 5);
    shot(O + 440, "07_playlist_song");
    tap(O + 450, 0, DOCK(4), 182);
    shot(O + 480, "08_mixer");
    tap(O + 490, 0, 2 + 3 * 28 + 10, 60);
    press(O + 494, KEY_X);
    press(O + 496, KEY_X);
    press(O + 498, KEY_RIGHT);
    press(O + 500, KEY_RIGHT);
    shot(O + 503, "09_mixer_insert");
    tap(O + 504, 0, SWAP, 182);
    shot(O + 507, "09b_mixer_tweak");
    tap(O + 508, 0, SWAP, 182);
    tap(O + 512, 0, DOCK(5), 182);
    shot(O + 530, "10_browser");
    tap(O + 535, 0, 60, 17 + 3);
    shot(O + 560, "11_browser_preview");
    tap(O + 580, 0, DOCK(1), 182);
    shot(O + 600, "12_rack_loaded");
    press(O + 605, KEY_L | KEY_X);
    press(O + 606, KEY_A);
    shot(O + 607, "12b_export_done");
    press(O + 610, KEY_L | KEY_START);
    press(O + 620, KEY_START);
    press(O + 630, KEY_L | KEY_SELECT);
    shot(O + 636, "13a_projects");
    tap(O + 640, 0, 20, 160);
    shot(O + 660, "13_after_load");
    tap(O + 665, 0, DOCK(3), 182);
    shot(O + 672, "14_pads");
    tap(O + 675, 0, 100, 7);
    press(O + 680, KEY_START);
    tap(O + 690, 0, 30, 154);
    tap(O + 700, 0, 160, 154);
    press(O + 706, KEY_LEFT);
    tap(O + 710, 0, 190, 7);
    tap(O + 714, 0, 190, 7);
    for (long f = O + 720; f <= O + 760; f++) ev(f, KEY_TOUCH, 96, 154);
    shot(O + 750, "15_pads_rec");
    tap(O + 765, 0, 1 * 38 + 20, 7);
    tap(O + 770, 0, 30, 16 + 17 + 5);
    for (long f = O + 775; f <= O + 800; f++) ev(f, KEY_TOUCH, 96, 150);
    shot(O + 795, "16_chords");
    tap(O + 806, 0, 2 * 38 + 20, 7);
    for (long f = O + 812; f <= O + 840; f++) ev(f, KEY_TOUCH, 200 - (f - O - 812) * 4, 60 + (f - O - 812) * 2);
    shot(O + 835, "17_xy");
    press(O + 852, KEY_L | KEY_SELECT);
    tap(O + 856, 0, 18 + 2 * 54 + 20, 7);
    shot(O + 863, "18_help");
    tap(O + 866, 0, 18 + 54 + 20, 7);
    shot(O + 884, "19_settings");
    press(O + 895, KEY_B);
    tap(O + 900, 0, DOCK(1), 182);
    for (long f = O + 905; f <= O + 935; f++) ev(f, KEY_TOUCH, 75, 28);
    shot(O + 938, "20_channel_menu");
    tap(O + 942, 0, 80, 74);
    shot(O + 950, "21_duplicated");
    for (long f = O + 955; f <= O + 985; f++) ev(f, KEY_TOUCH, 75, 28);
    tap(O + 990, 0, 80, 60);
    shot(O + 995, "22_keyboard");
    for (int i = 0; i < 4; i++) tap(O + 998 + i * 3, 0, 175, 146);
    tap(O + 1012, 0, 113, 124);
    tap(O + 1015, 0, 213, 80);
    tap(O + 1018, 0, 213, 80);
    tap(O + 1021, 0, 163, 124);
    shot(O + 1024, "22b_typed");
    tap(O + 1026, 0, 225, 146);
    shot(O + 1032, "23_renamed");
    for (long f = O + 1036; f <= O + 1066; f++) ev(f, KEY_TOUCH, 75, 28);
    tap(O + 1072, 0, 80, 46);
    shot(O + 1088, "24_sampler");
    tap(O + 1092, 0, 96, 105);
    shot(O + 1100, "25_chopped");
    tap(O + 1104, 0, 6 + 244 * 3 / 8 + 5, 75);
    tap(O + 1110, 0, GW_CLOSE, 28);
    tap(O + 1115, 0, DOCK(3), 182);
    tap(O + 1120, 0, 20, 7);
    tap(O + 1125, 0, 240, 7);
    tap(O + 1130, 0, 96, 154);
    shot(O + 1134, "26_slice_pads");
    tap(O + 1140, 0, DOCK(0), 182);
    for (long f = O + 1145; f <= O + 1155; f++) ev(f, KEY_TOUCH | KEY_R, 42 + 19 * 2 + 5 + (f - O - 1145) * 6, 20);
    tap(O + 1160, 0, 42 + 19 * 2, 20);
    tap(O + 1165, 0, 113, 7);
    shot(O + 1175, "27_playlist_loop");
    tap(O + 1180, 0, DOCK(2), 182);
    tap(O + 1185, 0, 110, 7);
    tap(O + 1190, 0, 142, 7);
    shot(O + 1198, "28_piano_paste");
    tap(O + 1202, 0, 150, 7);
    tap(O + 1205, 0, 29, 69);
    tap(O + 1210, 0, 85, 69);
    tap(O + 1215, 0, 141, 85);
    tap(O + 1220, 0, 206, 7);
    for (long f = O + 1225; f <= O + 1235; f++) ev(f, KEY_TOUCH, 26 + (int)(f - O - 1225) * 17, 60 + (int)(f - O - 1225) * 4);
    shot(O + 1238, "29_piano_picked");
    for (long f = O + 1242; f <= O + 1252; f++) ev(f, KEY_TOUCH, 31 + (int)(f - O - 1242) * 3, 69 - (int)(f - O - 1242) * 2);
    shot(O + 1255, "30_piano_moved");
    press(O + 1258, KEY_B);
    shot(O + 1262, "31_piano_deleted");
    tap(O + 1266, 0, DOCK(1), 182);
    for (long f = O + 1270; f <= O + 1300; f++) ev(f, KEY_TOUCH, 75, 123);
    shot(O + 1302, "32_menu_bounce");
    tap(O + 1305, 0, 80, 110);
    shot(O + 1330, "33_bounced");
    for (long f = O + 1335; f <= O + 1365; f++) ev(f, KEY_TOUCH, 75, 123);
    shot(O + 1367, "34_menu_unbounce");
    tap(O + 1370, 0, 80, 110);
    shot(O + 1385, "35_unbounced");
    tap(O + 1390, 0, DOCK(5), 182);
    tap(O + 1396, 0, 172, 7);
    tap(O + 1399, 0, 172, 7);
    shot(O + 1402, "36_kits");
    tap(O + 1406, 0, 60, 15 + 14 + 7);
    shot(O + 1414, "37_kit_folder");
    tap(O + 1418, 0, 30, 162);
    shot(O + 1426, "37b_kit_demo");
    tap(O + 1432, 0, 160, 162);
    shot(O + 1460, "38_kit_loaded");
    tap(O + 1465, 0, DOCK(1), 182);
    shot(O + 1472, "39_rack_kit");
    tap(O + 1476, 0, 8, 8);
    tap(O + 1479, 0, 44, 7);
    shot(O + 1484, "40_song_list");
    for (int k = 0; k < 16; k++) press(O + 1486 + k * 2, KEY_DOWN);
    shot(O + 1520, "40b_song_list_starters");
    press(O + 1524, KEY_A);
    shot(O + 1527, "40c_open_unsaved");
    press(O + 1530, KEY_A);
    shot(O + 1540, "41_template_open");
    tap(O + 1545, 0, DOCK(0), 182);
    press(O + 1550, KEY_START);
    shot(O + 1600, "42_template_playlist");
    tap(O + 1605, 0, DOCK(1), 182);
    shot(O + 1612, "43_template_rack");
    shot(O + 1640, "44_vis_spectrum");
    press(O + 1642, KEY_R | KEY_START);
    shot(O + 1670, "45_vis_wave");
    press(O + 1672, KEY_R | KEY_START);
    press(O + 1680, KEY_START);
    tap(O + 1690, 0, 247, 182);
    shot(O + 1696, "46_help_rack");
    tap(O + 1700, 0, 15, 162);
    shot(O + 1706, "47_help_buttons");
    hold(O + 1708, O + 1716, KEY_L);
    shot(O + 1715, "48_help_L");
    {
        static const char *pg[10] = { "49_help_piano", "50_help_playlist", "51_help_pads", "52_help_mixer", "53_help_sounds",
            "54_help_share", "55a_help_auto", "55b_help_chop", "55d_help_export", "55_help_about" };
        hold(O + 1716, O + 1719, KEY_R);
        shot(O + 1718, "48b_help_R");
        tap(O + 1720, 0, 237, 162);
        for (int i = 0; i < 10; i++) {
            tap(O + 1726 + i * 5, 0, 237, 162);
            shot(O + 1729 + i * 5, pg[i]);
        }
        tap(O + 1774, 0, 15, 162);
        tap(O + 1777, 0, 15, 162);
        tap(O + 1780, 0, 15, 162);
        tap(O + 1783, 0, 200, 162);
        shot(O + 1786, "55c_help_more_auto");
        tap(O + 1788, 0, 200, 162);
    }
    tap(O + 1790, 0, 18 + 54 + 26, 7);
    shot(O + 1796, "56_look");
    tap(O + 1800, 0, 74, 36);
    tap(O + 1804, 0, GW_CLOSE, 7);
    shot(O + 1812, "57_dark");
    tap(O + 1816, 0, 8, 8);
    tap(O + 1820, 0, 124, 36);
    tap(O + 1824, 0, GW_CLOSE, 7);
    shot(O + 1832, "58_gameboy");
    tap(O + 1836, 0, 8, 8);
    tap(O + 1840, 0, 174, 36);
    tap(O + 1844, 0, GW_CLOSE, 7);
    shot(O + 1852, "59_candy");
    tap(O + 1856, 0, 8, 8);
    tap(O + 1860, 0, 150, 88);
    tap(O + 1864, 0, 205, 137);
    shot(O + 1870, "60_mine_editor");
    tap(O + 1874, 0, GW_CLOSE, 7);
    shot(O + 1882, "61_mine");
    {
        int sk = getenv("SKIN") ? atoi(getenv("SKIN")) : 0;
        if (sk < 0 || sk > 4) sk = 0;
        tap(O + 1886, 0, 8, 8);
        tap(O + 1890, 0, 24 + 50 * sk, 36);
        tap(O + 1894, 0, GW_CLOSE, 7);
    }
    press(O + 1900, KEY_L | KEY_X);
    press(O + 1902, KEY_A);
    shot(O + 1910, "62_share");
    tap(O + 1914, 0, 128, 136);
    tap(O + 1920, 0, 8, 8);
    tap(O + 1924, 0, 44, 7);
    tap(O + 1928, 0, 150, 160);
    tap(O + 1932, 0, 60, 34 + 14 + 7);
    tap(O + 1936, 0, 200, 160);
    shot(O + 1950, "63_tut_kick");
    tap(O + 1975, 0, 109, RY(4, 0));
    tap(O + 1980, 0, 199, RY(4, 0));
    shot(O + 2006, "64_tut_clap");
    tap(O + 2008, 0, 145, RY(4, 1));
    tap(O + 2012, 0, 217, RY(4, 1));
    for (long f = O + 2040; f <= O + 2070; f++) ev(f, KEY_TOUCH, 109 + (int)(f - O - 2040) * 5, RY(4, 2));
    shot(O + 2076, "65_tut_roll");
    tap(O + 2100, KEY_R, 235, RY(4, 2));
    shot(O + 2126, "66_tut_play");
    press(O + 2130, KEY_START);
    shot(O + 2156, "67_tut_808");
    tap(O + 2160, 0, 75, RY(4, 3));
    tap(O + 2166, 0, DOCK(2), 182);
    shot(O + 2190, "68_tut_notes");
    tap(O + 2194, 0, 100, 80);
    tap(O + 2200, 0, 140, 100);
    tap(O + 2206, 0, 180, 70);
    shot(O + 2236, "69_tut_xy");
    tap(O + 2240, 0, DOCK(3), 182);
    tap(O + 2246, 0, 95, 7);
    for (long f = O + 2252; f <= O + 2276; f++) ev(f, KEY_TOUCH, 80 + (int)(f - O - 2252) * 4, 100);
    shot(O + 2302, "70_tut_save");
    press(O + 2306, KEY_L | KEY_START);
    shot(O + 2332, "71_tut_export");
    press(O + 2336, KEY_L | KEY_X);
    press(O + 2338, KEY_A);
    shot(O + 2346, "72_tut_share");
    tap(O + 2350, 0, 128, 136);
    shot(O + 2380, "73_tut_done");
    tap(O + 2392, 0, DOCK(1), 182);
    tap(O + 2398, 0, 67, RY(4, 4));
    shot(O + 2404, "74_add_menu");
    tap(O + 2408, 0, 100, 87 + 4 * 14);
    shot(O + 2420, "75_wavedraw");
    for (long f = O + 2424; f <= O + 2460; f++) {
        int i = (int)(f - O - 2424);
        ev(f, KEY_TOUCH, 8 + i * 7, 76 + ((i % 12) < 6 ? (i % 6) : 6 - (i % 6)) * 6);
    }
    shot(O + 2458, "76_wavedraw_drawing");
    shot(O + 2470, "77_wavedraw_done");
    press(O + 2474, KEY_START);
    shot(O + 2500, "78_wavedraw_playing");
    tap(O + 2504, 0, GW_CLOSE, 28);
    shot(O + 2640, "79_vis_strip");
    press(O + 2650, KEY_L | KEY_SELECT);
    tap(O + 2660, 0, 100, 24);
    shot(O + 2672, "80_wifi_joining");
    shot(O + 2720, "81_wifi_ready");
    slowFrom = O + 2722;
    slowTo = O + 3300;
    at(O + 2724, "(curl -s -m 20 -o /tmp/sim/web_page.html http://127.0.0.1/ ; curl -s -m 20 -o /tmp/sim/web_beat.mid "
                 "http://127.0.0.1/beat.mid ; curl -s -m 60 -o /tmp/sim/web_mix.wav http://127.0.0.1/mix.wav; "
                 "timeout 40 google-chrome --headless=new --no-sandbox --disable-gpu --hide-scrollbars --virtual-time-budget=4000 "
                 "--enable-logging=stderr --v=0 --window-size=1100,1180 --screenshot=/tmp/sim/web_desktop.png http://127.0.0.1/ "
                 "2>/tmp/sim/chrome1.log; "
                 "timeout 40 google-chrome --headless=new --no-sandbox --disable-gpu --hide-scrollbars --virtual-time-budget=4000 "
                 "--window-size=400,900 --screenshot=/tmp/sim/web_phone.png http://127.0.0.1/ 2>/dev/null) &");
    shot(O + 3300, "82_wifi_served");
    tap(O + 3304, 0, 128, 162);
    shot(O + 3320, "83_wifi_closed");
    tap(O + 3324, 0, DOCK(1), 182);
    shot(O + 3332, "84_rack_before_swipe");
    drag(O + 3336, 105 + 5 * 9 + 4, RY(5, 0), RY(5, 4), 12);
    shot(O + 3356, "85_rack_after_swipe");
    hold(O + 3360, O + 3390, KEY_L);
    press(O + 3364, KEY_L | KEY_B);
    shot(O + 3386, "86_rack_undo_no_graph");
    tap(O + 3394, 0, 8, 8);
    tap(O + 3398, 0, 44, 7);
    tap(O + 3404, 0, 136, 159);
    shot(O + 3410, "87_new_with_midi");
    tap(O + 3414, 0, 100, 34 + 3 * 14 + 7);
    tap(O + 3418, 0, 200, 159);
    shot(O + 3422, "87b_import_unsaved");
    tap(O + 3426, 0, 220, 159);
    shot(O + 3440, "88_midi_imported");
    tap(O + 3444, 0, DOCK(0), 182);
    press(O + 3448, KEY_START);
    shot(O + 3500, "89_midi_playing");
    tap(O + 3504, 0, DOCK(1), 182);
    shot(O + 3510, "90_midi_rack");
    press(O + 3512, KEY_START);
    tap(O + 3516, 0, 247, 182);
    press(O + 3522, KEY_A);
    shot(O + 3528, "91_help_more_rack");
    for (int i = 0; i < 7; i++) {
        press(O + 3532 + i * 8, KEY_RIGHT);
        press(O + 3536 + i * 8, KEY_A);
    }
    {
        static const char *mp[6] = { "92_help_more_piano", "93_help_more_playlist", "94_help_more_pads", "95_help_more_mixer",
            "96_help_more_sounds", "97_help_more_share" };
        for (int i = 0; i < 6; i++) shot(O + 3539 + i * 8, mp[i]);
    }
    if (getenv("SYRUM_VIDEO"))
        for (int f = O + 3600; f <= O + 4210; f += 2) {
            char *n = malloc(24);
            snprintf(n, 24, "zv%05d", f);
            shot(f, n);
        }
    tap(O + 3600, 0, DOCK(1), 182);
    shot(O + 3610, "s00_rack");
    tap(O + 3614, 0, 80, 155);
    shot(O + 3620, "s01_add_menu");
    tap(O + 3628, 0, 100, 150);
    shot(O + 3640, "s02_syrum_osc_a");
    {
        static const char *pg[5] = { "s03_syrum_osc_b", "s04_syrum_filter", "s05_syrum_mod", "s06_syrum_fx", "s07_syrum_global" };
        for (int i = 0; i < 5; i++) {
            press(O + 3650 + i * 10, KEY_R);
            shot(O + 3656 + i * 10, pg[i]);
        }
    }
    press(O + 3702, KEY_R);
    for (long f = O + 3720; f <= O + 3760; f++) ev(f, KEY_TOUCH, 120, 170);
    shot(O + 3750, "s08_syrum_key_held");
    press(O + 3770, KEY_X);
    shot(O + 3776, "s09_syrum_swapped");
    press(O + 3780, KEY_X);
    press(O + 3790, KEY_Y);
    shot(O + 3800, "s10_back_to_rack");
    for (int st = 0; st < 16; st += 4) tap(O + 3806 + st, 0, 105 + st * 9 + 4, 144);
    press(O + 3830, KEY_START);
    shot(O + 3880, "s11_rack_playing_syrum");
    for (long f = O + 3884; f <= O + 3914; f++) ev(f, KEY_TOUCH, 75, 144);
    shot(O + 3916, "s12_syrum_channel_menu");
    tap(O + 3920, 0, 80, 68);
    shot(O + 3923, "s12b_syrum_macros");
    tap(O + 3926, 0, 190, 46);
    shot(O + 3940, "s13_syrum_while_playing");
    press(O + 3950, KEY_Y);
    for (long f = O + 3956; f <= O + 3986; f++) ev(f, KEY_TOUCH, 75, 144);
    tap(O + 3990, 0, 80, 96);
    shot(O + 3996, "s14_dup_blocked");
    press(O + 4000, KEY_START);
    for (long f = O + 4006; f <= O + 4036; f++) ev(f, KEY_TOUCH, 75, 144);
    tap(O + 4040, 0, 80, 110);
    shot(O + 4070, "s15_rendered");
    press(O + 4074, KEY_START);
    shot(O + 4110, "s16_rendered_playing");
    press(O + 4114, KEY_START);
    tap(O + 4120, 0, 80, 154);
    shot(O + 4126, "s17_add_menu_again");
    tap(O + 4130, 0, 100, 150);
    shot(O + 4150, "s18_second_syrum");
    press(O + 4160, KEY_Y);
    for (long f = O + 4166; f <= O + 4196; f++) ev(f, KEY_TOUCH, 75, 123);
    shot(O + 4198, "s19_unrender_menu");
    tap(O + 4200, 0, 80, 108);
    shot(O + 4206, "s20_unrender_blocked");
    for (long f = O + 4212; f <= O + 4242; f++) ev(f, KEY_TOUCH, 75, 28);
    shot(O + 4244, "s21_hat_menu");
    tap(O + 4246, 0, 80, 70);
    shot(O + 4256, "s22_hat_duplicated");
    press(O + 4260, KEY_L | KEY_B);
    shot(O + 4270, "s23_duplicate_undone");
    // Piano roll scrollbar: tap it near the bottom, then drag the thumb back up to the top.
    tap(O + 4276, 0, DOCK(2), 182);
    shot(O + 4296, "s24_piano_scrollbar");
    tap(O + 4300, 0, 252, 150);
    shot(O + 4306, "s25_piano_scroll_tap");
    drag(O + 4310, 252, 150, 20, 10);
    shot(O + 4324, "s26_piano_scroll_drag");
    press(O + 4334, KEY_L | KEY_SELECT);
    press(O + 4340, KEY_A);
    shot(O + 4346, "s27_open_unsaved");
    press(O + 4350, KEY_B);
    shot(O + 4356, "s28_open_kept");
    stopAt = O + 4362;
    if (getenv("FUZZ")) {
        s_fz = strtoull(getenv("FUZZ"), NULL, 10) * 2654435761ULL + 1;
        long n = getenv("FUZZ_FRAMES") ? atol(getenv("FUZZ_FRAMES")) : 20000;
        s_fuzzFrom = O + 3650;
        stopAt = s_fuzzFrom + n;
        for (long f = s_fuzzFrom; f < stopAt; f += 1000) {
            char *nm = malloc(24);
            snprintf(nm, 24, "fz%07ld", f);
            shot(f, nm);
        }
    }
    return dsfl_main(0, NULL);
}

#include "scenes.inc"
