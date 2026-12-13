#ifndef DSFL_HISTORY_H
#define DSFL_HISTORY_H
#include "app.h"

void history_init(int cap);
void history_reset(App *a);
void history_mark_saved(App *a);
void history_mark_unsaved(void);
int history_unsaved(const App *a);
void history_checkpoint(App *a);
void history_commit(App *a, int fromKeys);
void history_idle(App *a);
void history_undo(App *a, int redo);
void history_autosave_tick(App *a, int busy);

#endif
