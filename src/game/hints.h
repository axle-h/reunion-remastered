// Port addition: the objectives (game/objectives.h) over the game, at its
// lower left: the subchapter ("1.1 SATELLITE"), the time left to what is
// coming, its steps with their progress, where to do the next one, and the
// subchapter after it. Switched by improvements.objectives, .objective_timers
// and .chapter_windows (game/improvements.h).
//
// Where the window has room beside the picture (platform/video.h) they stand
// there all the time; a swipe to the left or a click on the title puts them
// away, and a click beside the picture brings them back. Else it is a
// drawer: a swipe from the left edge, or a click on its handle there,
// pulls it out, and a swipe to the left or a click on its title puts it back.
// On the command centre it is out until it is put back; on the other
// screens, which have controls there, it waits behind its handle, which
// turns red when time runs short. A finished subchapter is announced at the
// top for a few seconds; a new chapter opens a window with the story so far,
// and the game stands still until it is closed.
// Battles, talks, the disk screen and scripted runs show nothing.
//
// It is drawn by the renderer, not into the game's frame, and its state is
// its own: the game, its saves and its replays don't know about it.
#pragma once

#include <stdint.h>

#include "platform/input.h"

// While the game runs (main.c): shows the objectives, or stops.
void Hints_Start(void);
void Hints_Stop(void);

// The loaded game's chapter is introduced as a new one is.
void Hints_ShowChapter(void);

typedef struct HintsChoice {
    const char *title, *note;
    bool enabled;
} HintsChoice;

// A window to choose from `list`, up to 9, by click, tap or number key; the
// game stands still. The index, or -1: Escape or a click beside it.
int Hints_Choose(const char *title, const HintsChoice *list, int count);

// Tests: takes the state of the game now; what the panel says, a line each,
// into buf ("" while nothing shows). `ms` is the time.
void Hints_Update(uint64_t ms);
const char *Hints_Describe(char *buf, int size);
// True while the window of a new chapter waits to be shown or closed; closes it.
bool Hints_WindowPending(void);
void Hints_CloseWindow(void);
// The left button at (x, y) of the 320x240 picture. True if it is the
// drawer's.
bool Hints_Pointer(PointerPhase phase, float x, float y);
