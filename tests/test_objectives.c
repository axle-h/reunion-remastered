// objectives: the hints (game/objectives.h, game/hints.h): the subchapter a
// state of the game is in, its numbers and timers, that working them out
// changes nothing in the game, and the drawer's swipes and clicks.
#include <SDL3/SDL.h>
#include <stdio.h>

#include "game/dseg.h"
#include "game/groups.h"
#include "game/hints.h"
#include "game/improvements.h"
#include "game/main_program.h"
#include "game/message.h"
#include "game/objectives.h"
#include "game/planetinfo.h"
#include "game/options.h"
#include "game/system.h"
#include "platform/config.h"
#include "platform/video.h"

static bool ok = true;
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); ok = false; } } while (0)

static Objectives o;

static void reset(void)
{
    dseg_clear();
    vid_clear();
    dseg_init();
    system_init();
    Game_InitGameData();
    Message_Init();
    ds.Game_BuildingCount = 0;
    ds.Game_StoryStage = 1;
    ds.Game_Year = 2927;
    ds.Game_Month = 8;
    ds.Game_Day = 13;
    ds.Game_Hour = 0;
    ds.Game_CurrentScreen = 1;
    ds.Game_ScreenSwitch = 0;
    ds.Intel_Race2Timer3 = 6200;
}

static void compute(void)
{
    static DSeg before;
    SDL_memcpy(&before, &ds, sizeof ds);
    Objectives_Compute(&o);
    CHECK(SDL_memcmp(&before, &ds, sizeof ds) == 0);
}

static bool in(const char *number)
{
    if (o.current < 0 || SDL_strcmp(o.subs[o.current].number, number) != 0) {
        printf("in %s, not %s\n", o.current < 0 ? "none" : o.subs[o.current].number, number);
        return false;
    }
    return true;
}

static const ObjectiveStep *step(const char *text)
{
    static const ObjectiveStep none;
    for (int i = 0; o.current >= 0 && i < o.subs[o.current].count; i++)
        if (SDL_strcmp(o.subs[o.current].steps[i].text, text) == 0)
            return &o.subs[o.current].steps[i];
    printf("no step \"%s\"\n", text);
    return &none;
}

static void test_satellite(void)
{
    reset();
    compute();
    CHECK(o.number == 1 && in("1.1") && o.timer_count == 1 && o.timers[0].hours == 6200);
    CHECK(Objectives_FirstOpen(&o.subs[o.current]) == 0);
    ds.Game_StaffHired[3] = 2;
    ds.Research_Products[2].State = 2;
    ds.Research_Products[2].Progress = 3500;
    compute();
    CHECK(Objectives_FirstOpen(&o.subs[o.current]) == 1);
    CHECK(step("Research Satellite")->have == 35 && step("Research Satellite")->percent);
    ds.Research_Products[2].State = 5;
    compute();
    CHECK(step("Build Satellites")->have == 0 && step("Build Satellites")->need == 1);
    ds.Research_Products[2].Stock = 1;
    compute();
    CHECK(Objectives_FirstOpen(&o.subs[o.current]) == 3);
    // Launched to Apollo: the next subchapter.
    ds.Research_Products[2].Stock = 0;
    TBody *apollo = nullptr;
    for (int i = 0; i < ds.Galaxy_MoonLists[0][4].Count; i++)
        apollo = &ds.Galaxy_Bodies[0][ds.Galaxy_MoonLists[0][4].Moons[0] - 1];
    CHECK(apollo != nullptr);
    if (apollo)
        apollo->Satellite = 1;
    compute();
    CHECK(in("1.2"));
}

static void test_deadline(void)
{
    // With little time left, Jade comes before the economy.
    reset();
    ds.Research_Products[5].State = 5;
    ds.Intel_Race2Timer3 = 500;
    compute();
    CHECK(in("1.7"));
}

static void test_wars(void)
{
    reset();
    ds.Game_StoryStage = 2;
    ds.Intel_MorgrulAttack1Timer = 480;
    ds.Research_Products[9].State = 5;
    ds.Research_Products[9].Stock = 7;
    ds.Research_Products[10].State = 5;
    compute();
    CHECK(o.number == 3 && in("3.1") && step("Build Hunters")->have == 7);
    CHECK(step("Build Hunters")->need == 20 && step("Arm: Laser cannons")->need == 40);
    CHECK(o.timer_count == 1 && o.timers[0].hours == 480);
    ds.Game_StoryStage = 5;
    compute();
    CHECK(o.number == 4 && in("4.1"));
    ds.Game_StoryStage = 6;
    compute();
    CHECK(o.number == 5 && in("5.1"));
    CHECK(SDL_strlen(o.recap) > 0);
}

// The last subchapter done without a gap before it.
static void test_completed(void)
{
    o = (Objectives){.count = 3};
    for (int i = 0; i < 3; i++)
        o.subs[i] = (Subchapter){.open = true, .count = 1, .steps = {{.have = i != 1, .need = 1}}};
    CHECK(Objectives_Completed(&o) == &o.subs[0]);
    o.subs[1].steps[0].have = 1;
    CHECK(Objectives_Completed(&o) == &o.subs[2]);
    o.subs[0].steps[0].have = 0;
    CHECK(Objectives_Completed(&o) == nullptr);
}

// Ore that holds the building up: a step before the one that waits for it,
// roughly where; the tip says exactly where.
static void test_ore(void)
{
    reset();
    Groups_InitPlanetForce();
    Groups_At(1, 1)->Storage = 200;
    ds.Galaxy_SystemStatus[0] = 1;
    ds.Game_StoryStage = 2;
    ds.Game_ProductionRate = 10;
    ds.Game_StaffHired[2] = 2;
    ds.Intel_MorgrulAttack1Timer = 600;
    ds.Research_Products[9].State = ds.Research_Products[10].State = 5;
    for (int k = 0; k < 6; k++)
        ds.Game_HomeStock[k] = 100000;
    compute();
    CHECK(o.ore.remedy == ORE_ENOUGH && o.ore_use[4] == 8 * 78 + 21 * 78);  // a week's Hunters and lasers
    ds.Game_HomeStock[4] = 100;
    compute();
    CHECK(o.ore.remedy == ORE_FIND && o.ore.ore == 4 && o.ore.have == 100 && o.ore.need == 29 * 78);
    const Subchapter *s = &o.subs[o.current];
    const ObjectiveStep *t = &s->steps[Objectives_FirstOpen(s)];
    char where[40];
    PlanetInfo_GetBodyName(where, sizeof where, o.ore.system, o.ore.planet, o.ore.moon);
    printf("%s: %s\n", t->text, t->tip);
    CHECK(SDL_strncmp(t->text, "Find Raenium", 12) == 0 && t[1].product == 10);
    CHECK(SDL_strstr(t->text, where) == nullptr && SDL_strstr(t->tip, where) != nullptr);
    // It waits at a colony.
    TBody *moon = PlanetInfo_BodyAt(1, 5, 1);
    moon->Owner = 1;
    moon->Colony = 1;
    moon->Droids = 9;
    moon->Stores[4] = 5000;
    compute();
    CHECK(o.ore.remedy == ORE_HAUL && o.ore.planet == 5 && o.ore.moon == 1);
    moon->Stores[4] = 0;
    moon->Droids = 3;
    compute();
    CHECK(o.ore.remedy == ORE_MINE && o.ore.moon == 1);
}

// Every chapter, in games where nothing was done: no crash, texts that fit.
static void test_texts(void)
{
    for (int stage = 1; stage <= 6; stage++)
        for (int state = 0; state <= 5; state += 5) {
            reset();
            ds.Game_StoryStage = (uint8_t)stage;
            for (int i = 0; i < 35; i++)
                ds.Research_Products[i].State = (int16_t)state;
            for (int s = 0; s < 8; s++)
                ds.Galaxy_SystemStatus[s] = state ? 1 : -1;
            compute();
            CHECK(o.current >= 0);
            for (int i = 0; i < o.count; i++)
                for (int k = 0; k < o.subs[i].count; k++)
                    CHECK(o.subs[i].steps[k].text[0] && SDL_strlen(o.subs[i].steps[k].text) < 39
                          && SDL_strlen(o.subs[i].steps[k].tip) <= 90);
        }
}

static bool says(const char *what)
{
    char buf[1000];
    return SDL_strstr(Hints_Describe(buf, sizeof buf), what) != nullptr;
}

static void swipe(float from, float to, float y)
{
    if (Hints_Pointer(POINTER_PRESS, from, y)) {
        Hints_Pointer(POINTER_MOVE, to, y);
        Hints_Pointer(POINTER_RELEASE, to, y);
    }
}

static void test_drawer(void)
{
    reset();
    improvements = (Improvements){0};
    Options_Frame();
    CHECK(Options_GameRunning());
    Hints_Update(1000);
    char buf[1000];
    CHECK(Hints_Describe(buf, sizeof buf)[0] == '\0' && !Hints_Pointer(POINTER_PRESS, 1, 150));
    improvements.objectives = improvements.objective_timers = improvements.chapter_windows = true;
    Hints_Update(2000);
    CHECK(says("OBJECTIVES (away)") && says("! Reach Jade 258d 08h"));
    // The game starts: the window, and after it the drawer.
    CHECK(Hints_WindowPending() && says("window: 1 A NEW HOME"));
    Hints_CloseWindow();
    CHECK(!Hints_WindowPending() && says("[ ] Hire a developer") && !says("(away)"));
    // The hint opens and closes on a click, and the next step's is closed.
    CHECK(says("+ Hint") && !says("Dempsey"));
    const float hint = 1.2f * (48 + 15 + 6 + 13 + 9 + 4);
    swipe(30, 30, hint);
    CHECK(says("Dempsey") && !says("+ Hint"));
    swipe(30, 30, hint);
    CHECK(says("+ Hint"));
    swipe(30, 30, hint);
    ds.Game_StaffHired[3] = 2;
    Hints_Update(2500);
    CHECK(says("[x] Hire a developer") && says("+ Hint"));
    CHECK(says("port menu (F1)"));
    swipe(150, 60, 150);
    CHECK(says("(away)") && !config.objectives_note);
    CHECK(!Hints_Pointer(POINTER_PRESS, 100, 150));  // the game's
    swipe(2, 6, 210);                                // too short
    CHECK(says("(away)"));
    swipe(2, 90, 210);
    CHECK(!says("(away)"));
    CHECK(!says("port menu"));                       // told once
    CHECK(!Hints_Pointer(POINTER_PRESS, 100, 30));   // the toolbar
    swipe(100, 100, 65);                             // the title
    CHECK(says("(away)"));
    swipe(4, 4, 186);                                // the handle
    CHECK(!says("(away)"));
    improvements.objective_timers = false;
    Hints_Update(3000);
    CHECK(!says("Reach Jade"));
    // A battle shows nothing.
    ds.Game_CurrentScreen = 29;
    CHECK(Hints_Describe(buf, sizeof buf)[0] == '\0');
}

int main(void)
{
    test_satellite();
    test_deadline();
    test_wars();
    test_completed();
    test_ore();
    test_texts();
    test_drawer();
    if (ok)
        printf("ok\n");
    return !ok;
}
