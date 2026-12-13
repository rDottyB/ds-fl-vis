#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "audio_ds.h"
#include "history.h"
#include "midi_import.h"
#include "project.h"
#include "storage.h"
#include "ui.h"
#include "views.h"

#define SONGS_MAX 160
static SongInfo s_song[SONGS_MAX];
static int s_songN = -1;
static unsigned s_order;

static void song_path(char *out, int len, const SongInfo *si) { snprintf(out, len, "%s/projects/%s", storage_root(), si->file); }

static void index_path(char *out, int len) { snprintf(out, len, "%s/projects/index.txt", storage_root()); }

static void write_song_index(void)
{
    char ip[DSFL_PATH_MAX], tmp[DSFL_PATH_MAX + 8];
    index_path(ip, sizeof(ip));
    snprintf(tmp, sizeof(tmp), "%s.tmp", ip);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < s_songN; i++)
        fprintf(f, "%s|%u|%d|%d|%d|%s\n", s_song[i].file, s_song[i].order, s_song[i].bpm, s_song[i].channels, s_song[i].bars,
                s_song[i].name);
    fclose(f);
    remove(ip);
    rename(tmp, ip);
}

static void song_fill(SongInfo *si, const Project *p)
{
    si->bpm = p->bpm;
    si->channels = p->numChannels;
    int b = engine_song_bars(p);
    si->bars = b ? b : engine_pattern_bars(p, p->curPat);
    snprintf(si->name, sizeof(si->name), "%s", p->name);
}

static int song_cmp(const void *x, const void *y)
{
    const SongInfo *a = (const SongInfo *)x, *b = (const SongInfo *)y;
    return a->order < b->order ? 1 : a->order > b->order ? -1 : 0;
}

static void scan_projects(void)
{
    char d[DSFL_PATH_MAX];
    storage_path(d, sizeof(d), "projects");
    DIR *dir = opendir(d);
    if (!dir) return;
    struct dirent *e;
    while ((e = readdir(dir)) && s_songN < SONGS_MAX) {
        int l = (int)strlen(e->d_name);
        if (l < 6 || l >= (int)sizeof(s_song[0].file) || strcmp(e->d_name + l - 5, ".dsfl") || !strcmp(e->d_name, "autosave.dsfl"))
            continue;
        SongInfo *si = &s_song[s_songN++];
        memset(si, 0, sizeof(*si));
        snprintf(si->file, sizeof(si->file), "%s", e->d_name);
        si->bpm = -1;
    }
    closedir(dir);
}

void act_songs_refresh(void)
{
    s_songN = 0;
    if (!storage_ok()) return;
    scan_projects();
    int mine = s_songN;
    char ip[DSFL_PATH_MAX], line[160];
    index_path(ip, sizeof(ip));
    FILE *f = fopen(ip, "r");
    while (f && fgets(line, sizeof(line), f)) {
        char fn[40] = "", nm[32] = "";
        unsigned ord = 0;
        int bpm = 0, ch = 0, bars = 0;
        if (sscanf(line, "%39[^|]|%u|%d|%d|%d|%31[^\r\n]", fn, &ord, &bpm, &ch, &bars, nm) < 5) continue;
        for (int i = 0; i < mine; i++)
            if (!strcmp(s_song[i].file, fn)) {
                s_song[i].order = ord;
                s_song[i].bpm = bpm;
                s_song[i].channels = ch;
                s_song[i].bars = bars;
                snprintf(s_song[i].name, sizeof(s_song[i].name), "%s", nm);
            }
        if (ord > s_order) s_order = ord;
    }
    if (f) fclose(f);
    int fixed = 0;
    Project *tmp = &project_scratch;
    for (int i = 0; i < mine; i++) {
        if (s_song[i].bpm >= 0) continue;
        char p[DSFL_PATH_MAX];
        song_path(p, sizeof(p), &s_song[i]);
        ProjectResult r = project_load(tmp, p);
        if (r == PRJ_OK || r == PRJ_LOADED_BACKUP) song_fill(&s_song[i], tmp);
        else s_song[i].bpm = 0;
        if (!s_song[i].name[0]) {
            int k = 0;
            if (sscanf(s_song[i].file, "beat%d", &k) == 1) snprintf(s_song[i].name, sizeof(s_song[i].name), "Beat %d", k);
            else snprintf(s_song[i].name, sizeof(s_song[i].name), "%.15s", s_song[i].file);
        }
        s_song[i].order = 0;
        fixed = 1;
    }
    qsort(s_song, (size_t)s_songN, sizeof(SongInfo), song_cmp);
    if (fixed) write_song_index();
}

int act_song_count(void)
{
    if (s_songN < 0) act_songs_refresh();
    return s_songN;
}
const SongInfo *act_song(int i) { return i >= 0 && i < s_songN ? &s_song[i] : NULL; }
int act_song_current(const App *a)
{
    if (!a->projFile[0]) return -1;
    for (int i = 0; i < s_songN; i++)
        if (!strcmp(s_song[i].file, a->projFile)) return i;
    return -1;
}

static void new_song_file(char *out, int len)
{
    for (int n = 1; n < 1000; n++) {
        snprintf(out, len, "song%03d.dsfl", n);
        int used = 0;
        for (int i = 0; i < s_songN && !used; i++) used = !strcmp(s_song[i].file, out);
        if (!used) {
            char p[DSFL_PATH_MAX];
            snprintf(p, sizeof(p), "%s/projects/%s", storage_root(), out);
            FILE *f = fopen(p, "rb");
            if (!f) return;
            fclose(f);
        }
    }
}

void act_song_save(App *a, int asNew)
{
    if (!storage_ok()) {
        app_status(a, "No SD card - can't save");
        return;
    }
    act_song_count();
    char file[40], path[DSFL_PATH_MAX], msg[64];
    if (asNew || !a->projFile[0]) new_song_file(file, sizeof(file));
    else snprintf(file, sizeof(file), "%s", a->projFile);
    if (!a->proj.name[0]) {
        snprintf(a->proj.name, sizeof(a->proj.name), "Beat %d", (s_songN + 1) % 1000);
    } else if (asNew && a->projFile[0]) {
        char nm[16];
        snprintf(nm, sizeof(nm), "%.10s copy", a->proj.name);
        memcpy(a->proj.name, nm, sizeof(a->proj.name));
    }
    snprintf(path, sizeof(path), "%s/projects/%s", storage_root(), file);
    ProjectResult r = project_save(&a->proj, path);
    if (r != PRJ_OK) {
        app_status(a, project_error_str(r));
        return;
    }
    snprintf(a->projFile, sizeof(a->projFile), "%s", file);
    history_mark_saved(a);
    int k = -1;
    for (int i = 0; i < s_songN; i++)
        if (!strcmp(s_song[i].file, file)) k = i;
    if (k < 0 && s_songN < SONGS_MAX) {
        k = s_songN++;
        memset(&s_song[k], 0, sizeof(s_song[k]));
        snprintf(s_song[k].file, sizeof(s_song[k].file), "%s", file);
    }
    if (k >= 0) {
        song_fill(&s_song[k], &a->proj);
        s_song[k].order = ++s_order;
    }
    qsort(s_song, (size_t)s_songN, sizeof(SongInfo), song_cmp);
    write_song_index();
    snprintf(msg, sizeof(msg), "Saved \"%s\"", a->proj.name);
    app_status(a, msg);
}

void act_song_delete(App *a, int i)
{
    const SongInfo *si = act_song(i);
    if (!si) return;
    char p[DSFL_PATH_MAX], b[DSFL_PATH_MAX + 8], msg[48];
    song_path(p, sizeof(p), si);
    snprintf(b, sizeof(b), "%s.bak", p);
    remove(p);
    remove(b);
    snprintf(msg, sizeof(msg), "Deleted \"%s\"", si->name);
    if (!strcmp(si->file, a->projFile)) a->projFile[0] = 0;
    memmove(&s_song[i], &s_song[i + 1], sizeof(SongInfo) * (size_t)(s_songN - i - 1));
    s_songN--;
    write_song_index();
    app_status(a, msg);
}

void act_song_open(App *a, int i)
{
    const SongInfo *si = act_song(i);
    if (!si || !storage_ok()) return;
    char path[DSFL_PATH_MAX], msg[64];
    song_path(path, sizeof(path), si);
    Project *p = &project_scratch;
    ProjectResult r = project_load(p, path);
    if (r != PRJ_OK && r != PRJ_LOADED_BACKUP) {
        app_status(a, project_error_str(r));
        return;
    }
    audio_preview_stop();
    audio_stop();
    audio_replace_project(p);
    snprintf(a->projFile, sizeof(a->projFile), "%s", si->file);
    s_song[i].order = ++s_order;
    write_song_index();
    snprintf(msg, sizeof(msg), r == PRJ_OK ? "Opened \"%s\"" : "\"%s\": opened the backup", si->name);
    act_project_changed(a, msg);
}

#define MIDI_MAX 64
static char s_midi[MIDI_MAX][DSFL_PATH_MAX];
static int s_midiN = -1;

static int midi_cmp(const void *x, const void *y) { return strcasecmp((const char *)x, (const char *)y); }

int act_midi_count(int refresh)
{
    if (s_midiN >= 0 && !refresh) return s_midiN;
    s_midiN = 0;
    if (!storage_ok()) return 0;
    char d[DSFL_PATH_MAX];
    storage_path(d, sizeof(d), "midi");
    DIR *dir = opendir(d);
    struct dirent *e;
    while (dir && (e = readdir(dir)) && s_midiN < MIDI_MAX) {
        const char *dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot || (strcasecmp(dot, ".mid") && strcasecmp(dot, ".midi"))) continue;
        if (strlen(e->d_name) < sizeof(s_midi[0])) strcpy(s_midi[s_midiN++], e->d_name);
    }
    if (dir) closedir(dir);
    qsort(s_midi, (size_t)s_midiN, sizeof(s_midi[0]), midi_cmp);
    return s_midiN;
}

const char *act_midi_name(int i) { return i >= 0 && i < s_midiN ? s_midi[i] : ""; }

void act_midi_import(App *a, int i)
{
    if (i < 0 || i >= s_midiN || !storage_ok()) return;
    char path[2 * DSFL_PATH_MAX + 16], sub[DSFL_PATH_MAX + 8], kit[40] = "", msg[80];
    snprintf(sub, sizeof(sub), "midi/%s", s_midi[i]);
    storage_path(path, sizeof(path), sub);
    for (int c = 0; c < a->proj.numChannels && !kit[0]; c++) {
        const char *sp = a->proj.ch[c].samplePath;
        if (!strncmp(sp, "kits/", 5)) {
            const char *e = strchr(sp + 5, '/');
            if (e) snprintf(kit, sizeof(kit), "%.*s", (int)(e - sp - 5), sp + 5);
        }
    }
    app_status(a, "Importing MIDI...");
    ui_draw(a);
    ui_present(1, 1);
    Project *p = &project_scratch;
    if (!midi_import(p, path, kit, msg, sizeof(msg))) {
        app_status(a, msg);
        return;
    }
    audio_preview_stop();
    audio_stop();
    audio_replace_project(p);
    a->projFile[0] = 0;
    size_t l = strlen(msg);
    snprintf(msg + l, sizeof(msg) - l, " - Save keeps it");
    act_project_changed(a, msg);
    history_mark_unsaved();
}
