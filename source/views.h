#ifndef DSFL_VIEWS_H
#define DSFL_VIEWS_H

#include "app.h"
#include "gfx.h"
#include "theme.h"

#define TITLE_H 16
#define DOCK_Y 174
#define DOCK_H 18
#define CONTENT_H (DOCK_Y - TITLE_H)
#define TOOLBAR_H 22
#define HINT_Y 22
#define HINT_H 12
#define PANEL_Y 34

void rack_draw(App *a, Surf *s);
void rack_top(App *a, Surf *s);
void rack_touch(App *a, Input *in);
void rack_keys(App *a, Input *in);
int rack_partial(App *a, Surf *s);
void rack_flash(App *a, int ch);
int rack_owns_dpad(App *a);
int mixer_partial(App *a, Surf *s);
void piano_head(App *a, Surf *s);
void piano_top_head(App *a, Surf *s);
void pl_head(App *a, Surf *s);
void pl_top_head(App *a, Surf *s);
void ui_ov_rect(int x, int y, int w, int h);
void piano_draw(App *a, Surf *s);
void piano_top(App *a, Surf *s);
void piano_touch(App *a, Input *in);
void piano_keys(App *a, Input *in);
void pr_clear_marks(App *a);
void pl_draw(App *a, Surf *s);
void pl_top(App *a, Surf *s);
void pl_touch(App *a, Input *in);
void pl_keys(App *a, Input *in);
void mixer_draw(App *a, Surf *s);
void mixer_top(App *a, Surf *s);
void mixer_touch(App *a, Input *in);
void mixer_keys(App *a, Input *in);
void browser_draw(App *a, Surf *s);
void browser_top(App *a, Surf *s);
void browser_touch(App *a, Input *in);
void browser_keys(App *a, Input *in);
void browser_enter(App *a);
void pads_draw(App *a, Surf *s);
void pads_top(App *a, Surf *s);
void pads_touch(App *a, Input *in);
void pads_keys(App *a, Input *in);
int pads_partial(App *a, Surf *s);

void ui_titlebar(Surf *s, const char *title, const char *sub);
void ui_titlebar_to(Surf *s, const char *title, const char *sub, int right);
void ui_button(Surf *s, int x, int y, int w, int h, const char *label, int active);
void ui_panel(Surf *s, int x, int y, int w, int h);
void ui_window(Surf *s, int x, int y, int w, int h, const char *title);
void ui_close(Surf *s, int cx, int cy);
void ui_fruit(Surf *s, int x, int y);
void ui_close_win(Surf *s, int wx, int wy, int ww);
Col ui_ink(Col bg);
const char *ui_fit_name(const char *n, int w, char *out, int len);
void ui_knob_cell(Surf *s, int cx, int cy, const char *label, const char *value, int val, int min, int max, int bipolar, int focus);

#define COL_X 8
#define COL_W 240
#define GAP 4
#define KC_R 8
#define KC_UP 23
#define TOP_WX 3
#define TOP_WY (PANEL_Y + 3)
#define TOP_WW 250
#define TOP_WH 150
#define TOP_Y0 (TOP_WY + 19)
#define TOP_KY (TOP_WY + TOP_WH - 7 - KC_UP)
#define TOP_INFO_Y (TOP_KY - KC_UP - 14)
#define TOP_DISP_H (TOP_INFO_Y - 3 - TOP_Y0)
int ui_col_cx(int cols, int i);
void ui_kcell(Surf *s, int cx, int cy, const char *label, const char *value, int val, int min, int max, int bipolar, int focus);
void ui_topwin(Surf *s, const char *name, const char *kind);
void ui_info(Surf *s, int y, const char *left, Col lc, const char *right);
int ui_top_knobs(App *a, Surf *s, const int *prm, const char *const *lab, int n, int cols);
int ui_top_page(const App *a, const int *prm, int n, int cols);
void ui_group(Surf *s, int y, int cols, int first, int count, const char *name);
void ui_deck(Surf *s, int cy);
void ui_knob(Surf *s, int cx, int cy, int r, const char *label, const char *value, int val, int min, int max, int bipolar, int focus);
void ui_scrollbar(Surf *s, int x, int y, int w, int h, int first, int visible, int total);
void ui_wave(Surf *s, int x, int y, int w, int h, const int8_t *wave, Col c);
int ui_at(int px, int py, int x, int y, int w, int h);
const char *key_name(int key, char *buf);
int key_is_black(int key);
void ui_mark_all(App *a);
int ui_splash(int frame);
void ui_splash_focus(int f);
int ui_splash_hit(int x, int y);

void act_play_toggle(App *a);
void act_audition(App *a, int ch, int semis);
int act_load_sample(App *a, int ch, const char *path);
void act_select_channel(App *a, int ch);
void act_set_view(App *a, View v);
void act_set_pattern(App *a, int pat);
int act_add_channel(App *a, int type, int which);
void act_set_preset(App *a, int ch, int preset);
int act_import_audio(App *a, const char *path);
int act_load_kit(App *a, const char *dir);
typedef struct {
    char file[40];
    char name[16];
    int bpm, channels, bars;
    unsigned order;
} SongInfo;
void act_songs_refresh(void);
int act_song_count(void);
const SongInfo *act_song(int i);
int act_song_current(const App *a);
void act_song_open(App *a, int i);
void act_song_save(App *a, int asNew);
void act_song_delete(App *a, int i);
void act_new_project(App *a);
void act_new_empty(App *a);
void act_project_changed(App *a, const char *ok);
int act_midi_count(int refresh);
const char *act_midi_name(int i);
void act_midi_import(App *a, int i);
void act_set_audio(App *a, int fast, int synthVoices);
void act_save_settings(App *a);
void act_save_recent(App *a);
void act_load_settings(App *a);
int act_has_autosave(void);
void act_load_autosave(App *a);
void act_open_menu(App *a, int tab);
void act_set_skin(App *a, int id);
void act_set_vis(App *a, int mode);
enum {
    HP_BUTTONS = 0,
    HP_RACK,
    HP_PIANO,
    HP_PLAYLIST,
    HP_PADS,
    HP_MIXER,
    HP_SOUNDS,
    HP_SHARE,
    HP_AUTO,
    HP_CHOP,
    HP_EXPORT,
    HP_ABOUT,
    HELP_PAGES
};
int help_page_for_view(int view);
void help_draw(App *a, Surf *s);
int help_tick(App *a, Surf *s);
void help_touch(App *a, int x, int y);
void help_keys(App *a, Input *in);
int rack_row_h(const App *a);
void tut_start(App *a);
void act_new_tutorial(App *a);
void tut_tick(App *a);
void tut_draw_top(App *a, Surf *s);
void tut_draw_bot(App *a, Surf *s);
int tut_menu_touch(App *a, Input *in);
int share_write_card(const App *a, const char *wavPath, char *pngPath, int pngLen);
void share_draw_card(const App *a, Surf *s, int x, int y);
int share_write_png(const App *a, const char *path);
void vis_strip(App *a, Surf *s, int x, int y, int w, int h);
int vis_full_on(void);
void vis_full_keys(App *a, int *down, int held);
void vis_full(App *a, Surf *s);
int autorec_index(const App *a, int param);
void autorec_lane_label(const Project *p, int lane, char *top, int tn, char *bot, int bn);
void autorec_toggle(App *a);
void autorec_value(App *a, int param);
void autorec_tick(App *a);
void autorec_forget(void);
void autorec_format(int param, int v, char *out, int n);
void ui_rec_button(App *a, Surf *s, int x, int y);
void popup_draw(App *a, Surf *s);
int chop_can_open(App *a);
void chop_open(App *a);
void chop_draw(App *a, Surf *s);
void chop_input(App *a, Input *in);
void export_open(App *a);
void export_draw(App *a, Surf *s);
void export_input(App *a, Input *in);
void menu_draw(App *a, Surf *s);
int menu_tick(App *a, Surf *s);
void menu_touch(App *a, Input *in);
void menu_keys(App *a, Input *in);

#define CELL_X0 30
#define CELL_DX 49
typedef struct {
    int p, cx, cy, r;
    const char *label;
    int cell;
} Ctl;
int plugin_ctls(App *a, Ctl *out);
void plugin_draw(App *a, Surf *s);
void web_top(App *a, Surf *s);
void web_bot(App *a, Surf *s);
int web_touch(App *a, Input *in);
void act_web_open(App *a);
void act_web_close(App *a);
void wifi_tick(App *a);
const char *web_start_error(void);
void ui_preset_step(App *a, int dir);
void plugin_wave_partial(App *a, Surf *s);
int plugin_touch(App *a, Input *in);

enum { DD_NONE = 0, DD_PRESET, DD_PATTERN, DD_CHANNEL, DD_ADD };
#define ADD_BANK 100
const char *chan_type_name(const Channel *c);
void add_item(int i, char *b, int n, const char **hint, uint32_t *col);
void rack_open_add(App *a);
void rack_add_pick(App *a, int i);
enum { PD_NEW = 0, PD_DUP, PD_RENAME, PD_CLEAR, PD_EXTRAS };
enum { CM_PLUGIN = 0, CM_RENAME, CM_DUP, CM_BOUNCE, CM_CLEAR, CM_CHOP, CM_SWING, CM_DELETE, CM_COUNT };
int act_is_bounced(App *a, int ch);

enum { KB_PROJECT = 0, KB_PATTERN, KB_CHANNEL };
void kb_open(App *a, int target, int idx);
void kb_draw(App *a, Surf *s);
void kb_input(App *a, Input *in);
void act_channel_menu(App *a, int ch, int cmd);
void ui_dd_open(App *a, int kind, int x, int y, int w);

typedef struct {
    int val, min, max, bipolar;
    char label[10];
    char text[24];
} ParamInfo;
int view_params(App *a, int *out);
void param_info(App *a, int p, ParamInfo *pi);
void param_set(App *a, int p, int val);
int param_valid(App *a, int p);
int ch_bank(const Channel *c);
const char *snap_name(int t);
void param_next(App *a);
void preset_tick(App *a);
int preset_count(App *a, int ch);
const char *preset_name(App *a, int ch, int i);

#endif
