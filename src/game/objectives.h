// Port addition: what the player should be doing now, with numbers ("Build
// Hunters 7/20"): the story in chapters, each in numbered subchapters
// ("1.1 Satellite") of a few steps, worked out from the state of the game.
// The route and its targets are docs/walkthrough.md's. Nothing is stored and
// nothing in the game changes: a loaded game or a DOS save has its objectives
// at once, and a target missed again (ships lost in a battle) comes back.
// game/hints.h shows them.
#pragma once

#include <stdint.h>

enum : int {
    OBJECTIVES_STEPS = 12,
    OBJECTIVES_SUBS = 12,
    OBJECTIVES_TIMERS = 3,
};

typedef struct ObjectiveStep {
    char text[40];
    const char *tip;  // where or how; may be ""
    int32_t have, need;  // done when have >= need
    bool percent;        // have is per cent
    bool wait;           // nothing to do but let time pass
    int product;         // it researches (percent) or builds this product; 0 none
} ObjectiveStep;

typedef struct Subchapter {
    const char *number, *title;  // "1.1", "Satellite"
    bool open;                   // can be worked on already
    int count;
    ObjectiveStep steps[OBJECTIVES_STEPS];
} Subchapter;

// Something that comes at a set time.
typedef struct ObjectiveTimer {
    const char *text;
    int hours;  // left
    int span;   // of the whole wait, about
} ObjectiveTimer;

// The ore that holds the building up, from the second chapter on.
typedef enum : int {
    ORE_ENOUGH,
    ORE_HAUL,  // it waits at a colony (the place)
    ORE_MINE,  // a colony has it, and room for more mines (the place)
    ORE_FIND,  // a free world has it (the place); without a known one, planet 0
} OreRemedy;

typedef struct OreShortage {
    OreRemedy remedy;
    int ore;             // 0 to 5
    int32_t have, need;  // at New Earth, and for a week of what is wanted
    int16_t system, planet, moon;
} OreShortage;

typedef struct Objectives {
    int number;            // 1 to 5
    const char *chapter;   // "A NEW HOME"
    const char *recap;     // the story up to it
    const char *intro;     // what it is about
    int count;
    Subchapter subs[OBJECTIVES_SUBS];
    int32_t ore_use[6];  // what a week of the wanted ships and weapons takes
    OreShortage ore;
    int current;     // in subs: the one to work on; -1 none
    int timer_count;
    ObjectiveTimer timers[OBJECTIVES_TIMERS];  // the soonest first
} Objectives;

// The chapter the game in DS is in, 1 to 5, and a chapter's name.
int Objectives_Chapter(void);
const char *Objectives_ChapterName(int number);
// Of the game in DS, which must be running (Options_GameRunning).
void Objectives_Compute(Objectives *o);
// An ore New Earth has none of in its ground.
bool Objectives_OrePrecious(int ore);
void Objectives_OreName(int ore, char buf[16]);
bool Objectives_StepDone(const ObjectiveStep *s);
// The first step not done; s->count if the subchapter is complete.
int Objectives_FirstOpen(const Subchapter *s);
// The last subchapter complete with all before it (3.1 when 3.1 and 3.3 are
// done but not 3.2); nullptr if the first isn't.
const Subchapter *Objectives_Completed(const Objectives *o);
