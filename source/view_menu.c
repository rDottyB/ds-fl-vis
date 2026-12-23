#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "views.h"
#include "storage.h"
#include "audio_ds.h"
#include "history.h"
#include "ui.h"
#include "skin.h"

#define TAB_W 52
#define ROW_Y0 34
#define ROW_H 14
#define BTN_Y 152

enum { TAB_FILE = 0, TAB_LOOK, TAB_SET, TAB_HELP, TABS };
enum { CF_NONE = 0, CF_DELETE, CF_OPEN, CF_RECOVER, CF_NEW };
static const char *k_tabs[TABS] = { "File", "Look", "Settings", "Help" };

static void tabbar(App *a, Surf *s)
{
    gfx_grad(s, 0, 0, GW, TITLE_H - 1, C_TITLE_TOP, C_TITLE_BOT);
    gfx_hline(s, 0, TITLE_H - 1, GW, C_BORDER);
    ui_fruit(s, 1, 1);
    for (int i = 0; i < TABS; i++) ui_button(s, 18 + i * (TAB_W + 2), 1, TAB_W, 13, k_tabs[i], a->menuTab == i);
    ui_close(s, GW - 7, 8);
}

static void draw_new(App *a, Surf *s);
static void touch_new(App *a, int x, int y);

#define ROWS 8
static const int k_fbx[5] = { 4, 52, 114, 162, 208 }, k_fbw[5] = { 46, 60, 46, 44, 44 };

static void file_clamp(App *a)
{
    int n = act_song_count(), maxS = n > ROWS ? n - ROWS : 0;
    if (a->fileSel >= n) a->fileSel = n - 1;
    if (a->fileSel < 0) a->fileSel = 0;
    if (a->fileSel < a->fileScroll) a->fileScroll = a->fileSel;
    if (a->fileSel >= a->fileScroll + ROWS) a->fileScroll = a->fileSel - ROWS + 1;
    if (a->fileScroll > maxS) a->fileScroll = maxS;
    if (a->fileScroll < 0) a->fileScroll = 0;
}

static const char *new_verb(App *a) { return a->tplSel == 1 ? "Start" : a->tplSel >= 3 ? "Import" : "Create"; }

static void draw_confirm(App *a, Surf *s)
{
    static const char *verb[] = { "", "Delete", "Open", "Recover", "" };
    const SongInfo *si = act_song(a->fileSel);
    char t[48];
    gfx_fill(s, 0, BTN_Y - 2, GW, 22, HEXC(0x3A2A2A));
    if (a->fileConfirm == CF_DELETE) snprintf(t, sizeof(t), "Delete \"%s\"?", si ? si->name : "");
    else snprintf(t, sizeof(t), "Changes aren't saved");
    gfx_text_fit(s, F_SMALL, 6, BTN_Y + 2, 120, t, C_TEXT);
    ui_button(s, 130, BTN_Y, 58, 16, "Keep it", 0);
    ui_button(s, 192, BTN_Y, 60, 16, a->fileConfirm == CF_NEW ? new_verb(a) : verb[a->fileConfirm], 1);
}

static void file_do(App *a, int what)
{
    a->fileConfirm = CF_NONE;
    if (what == CF_DELETE) {
        act_song_delete(a, a->fileSel);
        file_clamp(a);
        return;
    }
    a->fileOpen = 0;
    a->fileTpl = 0;
    if (what == CF_OPEN) act_song_open(a, a->fileSel);
    else if (what == CF_RECOVER) act_load_autosave(a);
    else if (a->tplSel == 0) act_new_project(a);
    else if (a->tplSel == 1) tut_start(a);
    else if (a->tplSel == 2) act_new_empty(a);
    else act_midi_import(a, a->tplSel - 3);
}

static void file_ask(App *a, int what)
{
    if (what == CF_DELETE || history_unsaved(a)) a->fileConfirm = what;
    else file_do(a, what);
    ui_mark_all(a);
}

static int confirm_touch(App *a, int x)
{
    if (!a->fileConfirm) return 0;
    if (x >= 192) file_do(a, a->fileConfirm);
    else if (x >= 130) a->fileConfirm = CF_NONE;
    ui_mark_all(a);
    return 1;
}

static void draw_file(App *a, Surf *s)
{
    char t[48];
    if (a->fileTpl) {
        draw_new(a, s);
        return;
    }
    file_clamp(a);
    snprintf(t, sizeof(t), "%s", a->proj.name[0] ? a->proj.name : "Untitled");
    if (gfx_text_w(F_BODY, t) <= 76) gfx_text(s, F_BODY, 6, 17, t, C_ACCENT);
    else gfx_text_fit(s, F_SMALL, 6, 19, 76, t, C_ACCENT);
    ui_button(s, 84, 17, 36, 16, "Wi-Fi", 0);
    ui_button(s, 122, 17, 42, 16, "Export", 0);
    ui_button(s, 166, 17, 42, 16, "Rename", 0);
    ui_button(s, 210, 17, 42, 16, "Save", 1);
    int n = act_song_count(), cur = act_song_current(a);
    if (!n) { gfx_text_c(s, F_SMALL, 0, GW, ROW_Y0 + 40, "No songs yet: Save keeps this one here", C_TEXT_DIM); }
    for (int r = 0; r < ROWS && a->fileScroll + r < n; r++) {
        int i = a->fileScroll + r;
        const SongInfo *si = act_song(i);
        int y = ROW_Y0 + r * ROW_H, sel = i == a->fileSel;
        gfx_fill(s, 0, y, GW - 6, ROW_H, sel ? HEXC(0x4A5860) : (r & 1) ? HEXC(0x313A40) : C_WIN);
        if (sel) gfx_fill(s, 0, y, 2, ROW_H, C_ACCENT);
        gfx_disc(s, 11, y + 7, 4, i == cur ? C_ACCENT : HEXC(0x8C6A4A));
        gfx_text_fit(s, F_BODY, 22, y, 104, si->name, C_TEXT);
        if (si->bpm > 0) snprintf(t, sizeof(t), "%d BPM  %d bar%s", si->bpm, si->bars, si->bars == 1 ? "" : "s");
        else t[0] = 0;
        gfx_text_fit(s, F_SMALL, 130, y + 1, 84, t, C_TEXT);
        if (i == cur) gfx_text_r(s, F_SMALL, GW - 9, y + 1, "open", C_ACCENT);
    }
    ui_scrollbar(s, GW - 5, ROW_Y0, 4, ROWS * ROW_H, a->fileScroll, ROWS, n);

    const SongInfo *si = act_song(a->fileSel);
    if (a->fileConfirm) {
        draw_confirm(a, s);
        return;
    }
    static const char *lb[5] = { "Open", "Save new", "New...", "Delete", "Recover" };
    for (int k = 0; k < 5; k++) ui_button(s, k_fbx[k], BTN_Y, k_fbw[k], 16, lb[k], k == 0);
    if (!si) gfx_blend(s, k_fbx[0], BTN_Y, k_fbw[0], 16, C_WIN, 9);
    if (!si) gfx_blend(s, k_fbx[3], BTN_Y, k_fbw[3], 16, C_WIN, 9);
    if (!act_has_autosave()) gfx_blend(s, k_fbx[4], BTN_Y, k_fbw[4], 16, C_WIN, 9);
}

static void touch_file(App *a, int x, int y)
{
    if (a->fileTpl) {
        touch_new(a, x, y);
        return;
    }
    if (y >= 17 && y < 31 && x >= 209) {
        a->fileOpen = 0;
        act_song_save(a, 0);
        ui_mark_all(a);
        return;
    }
    if (y >= 17 && y < 31 && x >= 165 && x < 209) {
        a->fileOpen = 0;
        kb_open(a, KB_PROJECT, 0);
        return;
    }
    if (y >= 17 && y < 31 && x >= 121 && x < 165) {
        export_open(a);
        return;
    }
    if (y >= 17 && y < 31 && x >= 84 && x < 121) {
        act_web_open(a);
        return;
    }
    int n = act_song_count();
    if (y >= ROW_Y0 && y < ROW_Y0 + ROWS * ROW_H) {
        int i = a->fileScroll + (y - ROW_Y0) / ROW_H;
        if (i >= n) return;
        a->fileConfirm = 0;
        if (i == a->fileSel && a->frameNo - a->fileTapAt < 30) {
            file_ask(a, CF_OPEN);
            return;
        }
        a->fileSel = i;
        a->fileTapAt = a->frameNo;
        a->dirtyBot = 1;
        return;
    }
    if (y < BTN_Y || y >= BTN_Y + 18 || confirm_touch(a, x)) return;
    const SongInfo *si = act_song(a->fileSel);
    int k = -1;
    for (int j = 0; j < 5; j++)
        if (x >= k_fbx[j] && x < k_fbx[j] + k_fbw[j]) k = j;
    if (k == 0 && si) file_ask(a, CF_OPEN);
    else if (k == 1) {
        act_song_save(a, 1);
        a->fileSel = act_song_current(a);
        a->fileScroll = 0;
        file_clamp(a);
    } else if (k == 2) {
        a->fileTpl = 1;
        a->tplSel = 0;
        a->tplScroll = 0;
        act_midi_count(1);
    } else if (k == 3 && si) file_ask(a, CF_DELETE);
    else if (k == 4) {
        if (act_has_autosave()) file_ask(a, CF_RECOVER);
        else app_status(a, "No autosave yet");
    }
    ui_mark_all(a);
}

static void drag_file(App *a, Input *in)
{
    if (a->fileTpl || in->startY < ROW_Y0 || in->startY >= ROW_Y0 + ROWS * ROW_H) return;
    if (in->tdown) {
        a->dragB = a->fileScroll;
        return;
    }
    int dy = in->ty - in->startY, n = act_song_count(), maxS = n > ROWS ? n - ROWS : 0;
    if (dy > -6 && dy < 6) return;
    int sc = a->dragB - dy / ROW_H;
    sc = sc < 0 ? 0 : sc > maxS ? maxS : sc;
    if (sc != a->fileScroll) {
        a->fileScroll = sc;
        a->fileTapAt = 0;
        a->dirtyBot = 1;
    }
}

#define NEW_ROWS ((BTN_Y - 2 - ROW_Y0) / ROW_H)

static int new_count(void) { return 3 + act_midi_count(0); }

static void new_clamp(App *a)
{
    int n = new_count();
    if (a->tplSel >= n) a->tplSel = n - 1;
    if (a->tplSel < 0) a->tplSel = 0;
    if (a->tplSel < a->tplScroll) a->tplScroll = a->tplSel;
    if (a->tplSel >= a->tplScroll + NEW_ROWS) a->tplScroll = a->tplSel - NEW_ROWS + 1;
    int maxS = n > NEW_ROWS ? n - NEW_ROWS : 0;
    if (a->tplScroll > maxS) a->tplScroll = maxS;
    if (a->tplScroll < 0) a->tplScroll = 0;
}

static void draw_new(App *a, Surf *s)
{
    gfx_text(s, F_BODY, 6, 17, "New project", C_ACCENT);
    int nm = act_midi_count(0);
    gfx_text_r(s, F_SMALL, 250, 19, nm ? "MIDI files: from dsfl/midi" : "add .mid files to dsfl/midi", C_TEXT_DIM);
    static const char *t[3] = { "Starter beat", "Tutorial: your first beat", "Empty project" },
                      *d[3] = { "drums ready", "~5 minutes", "just the kit" };
    int n = new_count();
    new_clamp(a);
    for (int r = 0; r < NEW_ROWS; r++) {
        int i = a->tplScroll + r, y = ROW_Y0 + r * ROW_H, sel = i == a->tplSel;
        if (i >= n) {
            gfx_fill(s, 0, y, GW, ROW_H, C_WIN);
            continue;
        }
        gfx_fill(s, 0, y, GW, ROW_H, sel ? HEXC(0x4A5860) : (i & 1) ? HEXC(0x313A40) : C_WIN);
        if (sel) gfx_fill(s, 0, y, 2, ROW_H, C_ACCENT);
        if (i < 3) {
            gfx_round(s, 6, y + 2, 10, 10, i == 0 ? HEXC(0x7FB7D6) : i == 1 ? HEXC(0x7DD34F) : HEXC(0x8E989F));
            gfx_text_fit(s, F_BODY, 22, y, 160, t[i], C_TEXT);
            gfx_text_fit(s, F_SMALL, 186, y + 1, 66, d[i], C_TEXT);
        } else {
            gfx_round(s, 6, y + 2, 10, 10, HEXC(0xF0A23C));
            const char *f = act_midi_name(i - 3);
            char b[48];
            snprintf(b, sizeof(b), "%.*s", (int)(strrchr(f, '.') ? strrchr(f, '.') - f : (long)strlen(f)), f);
            gfx_text_fit(s, F_BODY, 22, y, 180, b, C_TEXT);
            gfx_text_fit(s, F_SMALL, 206, y + 1, 46, "import", C_TEXT);
        }
    }
    if (n > NEW_ROWS) ui_scrollbar(s, GW - 4, ROW_Y0, 3, NEW_ROWS * ROW_H, a->tplScroll, NEW_ROWS, n);
    if (a->fileConfirm) {
        draw_confirm(a, s);
        return;
    }
    ui_button(s, 4, BTN_Y, 60, 16, "Back", 0);
    ui_button(s, 154, BTN_Y, 98, 16, new_verb(a), 1);
}

static void touch_new(App *a, int x, int y)
{
    if (y >= ROW_Y0 && y < ROW_Y0 + NEW_ROWS * ROW_H) {
        int i = a->tplScroll + (y - ROW_Y0) / ROW_H;
        if (i < new_count()) {
            a->tplSel = i;
            a->fileConfirm = CF_NONE;
            a->dirtyBot = 1;
        }
        return;
    }
    if (y < BTN_Y || y >= BTN_Y + 18 || confirm_touch(a, x)) return;
    if (x < 65) {
        a->fileTpl = 0;
        ui_mark_all(a);
        return;
    }
    if (x >= 153) file_ask(a, CF_NEW);
}

#define SET_Y0 19
#define SET_DY 17

static void opt_row(Surf *s, int y, const char *label, const char **opts, int n, int cur)
{
    gfx_text(s, F_SMALL, 6, y + 1, label, C_TEXT_DIM);
    for (int i = 0; i < n; i++) ui_button(s, 96 + i * 52, y, 50, 16, opts[i], i == cur);
}

void menu_settings_info(App *a, Surf *s)
{
    char t[64];
    int y = SET_Y0 + 7 * SET_DY + 3, v, f, m;
    ui_panel(s, 4, y, 248, 31);
    audio_cpu_split(&v, &f, &m);
    snprintf(t, sizeof(t), "%s %lu Hz  voices %d/%d  RAM %lu/%lu KB", isDSiMode() ? "DSi" : "DS", (unsigned long)audio_rate(),
            audio_voices(), MIX_VOICES, (unsigned long)(audio_ram_used() / 1024), (unsigned long)(audio_ram_budget() / 1024));
    gfx_text_fit(s, F_SMALL, 8, y + 2, 240, t, C_TEXT);
    snprintf(t, sizeof(t), "CPU %d%%   notes %d%%  effects %d%%  master %d%%", a->cpu, v, f, m);
    gfx_text_fit(s, F_SMALL, 8, y + 15, 240, t, a->cpu > 70 ? C_REC : C_TEXT_DIM);
    ui_rows(s, y, y + 31);
}

static void draw_settings(App *a, Surf *s)
{
    static const char *aud[2] = { "32 kHz", "Fast" }, *notes[3] = { "4", "6", "8" }, *met[3] = { "Soft", "Mid", "Loud" };
    static const char *aut[2] = { "Off", "3 min" }, *knob[3] = { "Slow", "Normal", "Fast" };
    int nv = audio_synth_voices();
    opt_row(s, SET_Y0, "Audio", aud, 2, audio_is_fast());
    opt_row(s, SET_Y0 + SET_DY, "Synth voices", notes, 3, nv <= 4 ? 0 : nv <= 6 ? 1 : 2);
    opt_row(s, SET_Y0 + 2 * SET_DY, "Metronome", met, 3, a->setMetro);
    opt_row(s, SET_Y0 + 3 * SET_DY, "Autosave", aut, 2, a->setAutosave);
    opt_row(s, SET_Y0 + 4 * SET_DY, "Knob drag", knob, 3, a->setKnob);
    static const char *cin[2] = { "Off", "1 bar" };
    opt_row(s, SET_Y0 + 5 * SET_DY, "Pad count-in", cin, 2, a->setCountIn != 0);
    static const char *spk[2] = { "Normal", "Loud" };
    opt_row(s, SET_Y0 + 6 * SET_DY, "Speakers", spk, 2, a->setLoud != 0);
    menu_settings_info(a, s);
}

static void touch_settings(App *a, int x, int y)
{
    int row = (y - SET_Y0) / SET_DY, i = (x - 96) / 52;
    if (y < SET_Y0 || row > 6 || x < 96 || i > 2) return;
    static const int nv[3] = { 4, 6, 8 };
    switch (row) {
    case 0:
        if (i < 2) act_set_audio(a, i, audio_synth_voices());
        break;
    case 1: act_set_audio(a, audio_is_fast(), nv[i]); break;
    case 2:
        a->setMetro = i;
        act_save_settings(a);
        break;
    case 3:
        if (i < 2) {
            a->setAutosave = i;
            act_save_settings(a);
        }
        break;
    case 4:
        a->setKnob = i;
        act_save_settings(a);
        break;
    case 5:
        if (i < 2) {
            a->setCountIn = i;
            act_save_settings(a);
        }
        break;
    case 6:
        if (i < 2) {
            a->setLoud = i;
            audio_set_loud(i);
            act_save_settings(a);
            app_status(a, i ? "Loud: +6 dB for the speakers (not exports)" : "Speakers: normal level");
        }
        break;
    }
    a->dirtyBot = 1;
}

#define LK_THEME_Y 28
#define LK_VIS_Y 52
#define LK_ROLE_Y 84
#define LK_GRID_Y 110
#define LK_CELL_W 31
#define LK_CELL_H 11

static Col raw(uint32_t h) { return (Col)(HEXC(h) & 0x7FFF); }

static void draw_look(App *a, Surf *s)
{
    static const char *tn[SKIN_COUNT] = { "Classic", "Dark", "GameBoy", "Candy", "Mine", "Vapor", "Sunset", "Ocean", "Matrix", "Cherry" };
    static const char *vis[5] = { "Off", "Spec", "Wave", "Mirror", "Scroll" };
    gfx_text(s, F_SMALL, 6, 17, "THEME", C_TEXT_DIM);
    for (int i = 0; i < SKIN_COUNT; i++) ui_button(s, 4 + i % 5 * 50, LK_THEME_Y + i / 5 * 12, 48, 11, tn[i], a->setSkin == i);
    gfx_text(s, F_SMALL, 6, LK_VIS_Y + 1, "VISUALIZER", C_TEXT_DIM);
    for (int i = 0; i < 5; i++) ui_button(s, 84 + i * 34, LK_VIS_Y, 33, 16, vis[i], a->setVis == i);
    gfx_text(s, F_SMALL, 6, 71, "MY THEME", C_TEXT_DIM);
    gfx_text_r(s, F_SMALL, 250, 71, "tap a part, then a colour", C_TEXT_DIM);
    for (int r = 0; r < ROLE_COUNT; r++) {
        int x = 4 + r * 42, sel = r == a->lookRole;
        gfx_round(s, x, LK_ROLE_Y, 40, 13, sel ? C_ACCENT : C_BORDER);
        gfx_fill(s, x + 2, LK_ROLE_Y + 2, 36, 9, raw(skin_mine(r)));
        gfx_text_c(s, F_SMALL, x, 40, LK_ROLE_Y + 13, k_roleName[r], sel ? C_ACCENT : C_TEXT_DIM);
    }
    for (int i = 0; i < SKIN_SWATCHES; i++) {
        int x = 4 + (i % 8) * LK_CELL_W, y = LK_GRID_Y + (i / 8) * LK_CELL_H;
        gfx_fill(s, x, y, LK_CELL_W - 1, LK_CELL_H - 1, raw(k_swatch[i]));
        if (k_swatch[i] == skin_mine(a->lookRole)) gfx_rect(s, x, y, LK_CELL_W - 1, LK_CELL_H - 1, C_ACCENT);
    }
}

static void touch_look(App *a, int x, int y)
{
    if (y >= LK_THEME_Y && y < LK_THEME_Y + 23 && x >= 4 && x < 254) {
        int i = (y - LK_THEME_Y) / 12 * 5 + (x - 4) / 50;
        if (i < SKIN_COUNT) act_set_skin(a, i);
    } else if (y >= LK_VIS_Y && y < LK_VIS_Y + 15 && x >= 84) {
        int i = (x - 84) / 34;
        if (i < 5) act_set_vis(a, i);
    } else if (y >= LK_ROLE_Y && y < LK_ROLE_Y + 22 && x >= 4) {
        int r = (x - 4) / 42;
        if (r < ROLE_COUNT) a->lookRole = r;
    } else if (y >= LK_GRID_Y && y < LK_GRID_Y + 4 * LK_CELL_H && x >= 4) {
        int i = (y - LK_GRID_Y) / LK_CELL_H * 8 + (x - 4) / LK_CELL_W;
        if (i >= 0 && i < SKIN_SWATCHES && (x - 4) / LK_CELL_W < 8) {
            if (a->setSkin != SKIN_MINE) skin_copy_to_mine(a->setSkin == SKIN_GAMEBOY ? SKIN_CLASSIC : a->setSkin);
            skin_set_mine(a->lookRole, k_swatch[i]);
            act_set_skin(a, SKIN_MINE);
        }
    }
    ui_mark_all(a);
}

void menu_draw(App *a, Surf *s)
{
    gfx_fill(s, 0, 0, GW, DOCK_Y, C_WIN);
    tabbar(a, s);
    if (a->menuTab == TAB_FILE) draw_file(a, s);
    else if (a->menuTab == TAB_LOOK) draw_look(a, s);
    else if (a->menuTab == TAB_SET) draw_settings(a, s);
    else help_draw(a, s);
}

int menu_tick(App *a, Surf *s)
{
    if (a->menuTab == TAB_HELP) return help_tick(a, s);
    if (a->menuTab == TAB_SET && (a->frameNo & 15) == 0) {
        menu_settings_info(a, s);
        return 1;
    }
    return 0;
}

static void set_tab(App *a, int t)
{
    a->menuTab = t;
    a->fileTpl = 0;
    if (t == TAB_FILE) {
        act_songs_refresh();
        a->fileConfirm = 0;
    }
    ui_mark_all(a);
}

void menu_touch(App *a, Input *in)
{
    if (a->menuTab == TAB_FILE) drag_file(a, in);
    if (!in->tdown) return;
    int x = in->tx, y = in->ty;
    if (y < TITLE_H) {
        if (x >= GW - 22) {
            a->fileOpen = 0;
            a->fileTpl = 0;
            ui_mark_all(a);
        } else if (x >= 18 && x < 18 + TABS * (TAB_W + 2)) set_tab(a, (x - 18) / (TAB_W + 2));
        return;
    }
    if (a->menuTab == TAB_FILE) touch_file(a, x, y);
    else if (a->menuTab == TAB_LOOK) touch_look(a, x, y);
    else if (a->menuTab == TAB_SET) touch_settings(a, x, y);
    else help_touch(a, x, y);
}

void menu_keys(App *a, Input *in)
{
    if (a->menuTab == TAB_HELP) {
        help_keys(a, in);
        return;
    }
    if (a->menuTab == TAB_FILE && a->fileConfirm && (in->down & (KEY_A | KEY_B))) {
        confirm_touch(a, (in->down & KEY_A) ? 200 : 140);
        return;
    }
    if (a->menuTab == TAB_FILE && a->fileTpl) {
        if (in->rep & (KEY_UP | KEY_DOWN)) {
            int n = new_count();
            a->tplSel = (a->tplSel + ((in->rep & KEY_UP) ? n - 1 : 1)) % n;
            a->fileConfirm = CF_NONE;
            new_clamp(a);
            a->dirtyBot = 1;
        }
        if (in->down & KEY_A) {
            touch_new(a, 200, BTN_Y + 2);
            return;
        }
        if (in->down & KEY_B) {
            touch_new(a, 10, BTN_Y + 2);
            return;
        }
    } else if (a->menuTab == TAB_FILE) {
        int n = act_song_count();
        if (n && (in->rep & KEY_UP)) {
            a->fileSel = (a->fileSel + n - 1) % n;
            a->fileConfirm = 0;
            file_clamp(a);
            a->dirtyBot = 1;
        }
        if (n && (in->rep & KEY_DOWN)) {
            a->fileSel = (a->fileSel + 1) % n;
            a->fileConfirm = 0;
            file_clamp(a);
            a->dirtyBot = 1;
        }
        if (n && (in->down & KEY_A)) {
            file_ask(a, CF_OPEN);
            return;
        }
    }
    if (in->down & KEY_R) set_tab(a, (a->menuTab + 1) % TABS);
}
