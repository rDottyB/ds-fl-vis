#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_ds.h"
#include "automation.h"
#include "history.h"
#include "project.h"
#include "storage.h"
#include "ui.h"
#include "views.h"

static Project s_autoRef;

#define UNDO_MAX 16
static Project *s_undo[UNDO_MAX], *s_redo[UNDO_MAX];
static int s_undoN, s_redoN, s_undoCap;
static Project s_pending;
static int s_pendingOk;
static uint32_t s_lastKeyPush;

static int s_refOk;
static uint32_t s_savedCrc;
static int s_savedOk;

static void push(Project **stack, int *n, const Project *p)
{
    if (*n == s_undoCap) {
        Project *old = stack[0];
        memmove(stack, stack + 1, sizeof(stack[0]) * (size_t)(s_undoCap - 1));
        stack[s_undoCap - 1] = old;
        (*n)--;
    }
    if (!stack[*n]) stack[*n] = (Project *)malloc(sizeof(Project));
    if (!stack[*n]) return;
    *stack[*n] = *p;
    (*n)++;
}

static void undo_resync(App *a)
{
    s_pending = a->proj;
    s_refOk = 1;
}

void history_checkpoint(App *a)
{
    if (!s_refOk) undo_resync(a);
    s_pendingOk = 1;
}

// memcmp here goes byte by byte: about 20 ms for a Project on DS, a word loop about 3 ms. It runs on every key repeat.
static int same_project(const Project *x, const Project *y)
{
    typedef uint32_t __attribute__((may_alias)) Word;
    const Word *a = (const Word *)x, *b = (const Word *)y;
    for (size_t i = 0; i < sizeof(Project) / sizeof(Word); i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

void history_commit(App *a, int fromKeys)
{
    if (!s_pendingOk) return;
    s_pendingOk = 0;
    auto_sync_targets(&s_pending, &a->proj);
    if (same_project(&s_pending, &a->proj)) return;
    if (fromKeys && a->frameNo - s_lastKeyPush < 45 && s_undoN) {
        s_lastKeyPush = a->frameNo;
        undo_resync(a);
        return;
    }
    if (fromKeys) s_lastKeyPush = a->frameNo;
    push(s_undo, &s_undoN, &s_pending);
    s_redoN = 0;
    undo_resync(a);
}

static void restore(App *a, const Project *to)
{
    static Channel before[DSFL_CHANNELS];
    memcpy(before, a->proj.ch, sizeof(before));
    int wasN = a->proj.numChannels, thresh = a->proj.clipThresh, post = a->proj.clipPost;
    app_lock();
    a->proj = *to;
    app_unlock();
    for (int ch = 0; ch < DSFL_CHANNELS; ch++) {
        const Channel *o = &before[ch], *n = &a->proj.ch[ch];
        int was = ch < wasN, now = ch < a->proj.numChannels;
        if (was != now || o->type != n->type || o->kit != n->kit || o->preset != n->preset || strcmp(o->samplePath, n->samplePath) ||
                o->nSlices != n->nSlices || memcmp(o->slice, n->slice, sizeof(o->slice))) {
            char err[48];
            if (now) audio_setup_channel(ch, err, sizeof(err));
            else if (was) audio_channels_shifted(ch);
        }
    }
    if (a->proj.clipThresh != thresh || a->proj.clipPost != post) audio_update_clipper();
    if (a->sel >= a->proj.numChannels) a->sel = a->proj.numChannels - 1;
    if (a->prSel >= a->proj.noteCount) a->prSel = -1;
    pr_clear_marks(a);
    a->plSel = -1;
    a->plLane = a->plPt = -1;
    ui_mark_all(a);
}

void history_undo(App *a, int redo)
{
    Project **from = redo ? s_redo : s_undo, **to = redo ? s_undo : s_redo;
    int *fn = redo ? &s_redoN : &s_undoN, *tn = redo ? &s_undoN : &s_redoN;
    if (!*fn) {
        app_status(a, redo ? "Nothing to redo" : "Nothing to undo");
        return;
    }
    push(to, tn, &a->proj);
    (*fn)--;
    restore(a, from[*fn]);
    undo_resync(a);
    char msg[32];
    snprintf(msg, sizeof(msg), "%s  (%d more)", redo ? "Redo" : "Undo", *fn);
    app_status(a, msg);
}

static void autosave_path(char *out, int len) { snprintf(out, len, "%s/projects/autosave.dsfl", storage_root()); }

int act_has_autosave(void)
{
    if (!storage_ok()) return 0;
    char p[DSFL_PATH_MAX];
    autosave_path(p, sizeof(p));
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

void act_load_autosave(App *a)
{
    char path[DSFL_PATH_MAX];
    autosave_path(path, sizeof(path));
    Project *p = &project_scratch;
    ProjectResult r = project_load(p, path);
    if (r != PRJ_OK && r != PRJ_LOADED_BACKUP) {
        app_status(a, project_error_str(r));
        return;
    }
    audio_stop();
    audio_replace_project(p);
    act_project_changed(a, "Recovered the autosave");
    history_mark_unsaved();
}

void history_autosave_tick(App *a, int busy)
{
    static uint32_t busyAt;
    if (busy) busyAt = a->frameNo;
    if (!a->setAutosave || !storage_ok() || busy) return;
    if (a->tr.playing && a->frameNo - busyAt < 120) return;
    if (a->frameNo - a->lastAutosave < 60u * 180) return;
    a->lastAutosave = a->frameNo;
    auto_sync_targets(&s_autoRef, &a->proj);
    if (same_project(&s_autoRef, &a->proj)) return;
    char path[DSFL_PATH_MAX];
    autosave_path(path, sizeof(path));
    if (project_save(&a->proj, path) == PRJ_OK) {
        s_autoRef = a->proj;
        app_status(a, "Autosaved");
    }
}

void history_init(int cap) { s_undoCap = cap < UNDO_MAX ? cap : UNDO_MAX; }

void history_reset(App *a)
{
    s_undoN = s_redoN = 0;
    s_pendingOk = 0;
    s_refOk = 0;
    s_autoRef = a->proj;
    history_mark_saved(a);
}

static uint32_t proj_crc(const App *a) { return project_crc32((const uint8_t *)&a->proj, sizeof(Project)); }

void history_mark_saved(App *a)
{
    s_savedCrc = proj_crc(a);
    s_savedOk = 1;
}

/* Recovered or imported songs are not in a file yet. */
void history_mark_unsaved(void) { s_savedOk = 0; }

int history_unsaved(const App *a) { return !s_savedOk || proj_crc(a) != s_savedCrc; }

void history_idle(App *a)
{
    if (!s_pendingOk) undo_resync(a);
}
