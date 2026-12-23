#include "game/objectives.h"

#include <SDL3/SDL.h>

#include "game/dseg.h"
#include "game/groups.h"
#include "game/planetinfo.h"
#include "game/surface.h"
#include "game/system.h"

// Products (Research_Products), 1-based.
enum : int {
    P_DROID = 2, P_SATELLITE = 3, P_CARRIER = 4, P_STATION = 5, P_TRANSFER = 6, P_CONTROL = 7,
    P_COMMUNICATOR = 8, P_TRADE_SHIP = 9, P_HUNTER = 10, P_LASER = 11, P_RADIO = 12, P_TWIN = 13,
    P_HYPERSPACE = 14, P_GALLEON = 15, P_STARFIGHTER = 16, P_SPY_SAT = 20, P_TANK = 21,
    P_MISSILE = 22, P_DESTROYER = 23, P_SPACE_STATION = 24, P_AIRCRAFT = 26, P_PLASMA = 31,
    P_LAUNCHER = 32, P_CRUISER = 33, P_RADAR = 34,
};
// Building kinds.
enum : int { K_MINE = 4, K_DERRICK = 5, K_OBSERVATORY = 6, K_HOUSING = 7, K_STADIUM = 9, K_VEHICLE = 23, K_STATION = 25 };
// Races.
enum : int {
    JAANOSIANS = 2, MORGRULS = 3, KALLS = 4, PHELONIANS = 5, ERANS = 6, LISONIANS = 7,
    UNDORLINGS = 8, HIRACHI = 9, DRUEDIANS = 10, SYONIANS = 11, EARTHLINGS = 12,
};
enum : int { PILOT, BUILDER, COMMANDER, DEVELOPER };
enum : int { AMNESTY = 1, PHOENIX, MIRACH, ANTARES, ORIONIS, LYRAE, RIGEL, SUN };
enum : int { STATE_UNKNOWN = 0, STATE_DEVELOPING = 2, STATE_ANALYSING = 4, STATE_DONE = 5 };
enum : int { SPY_SATELLITE = 2, INVADE_INTEL = 40 };

typedef struct Fleet {
    int hunters, starfighters, destroyers, cruisers, tanks, aircraft, launchers;
} Fleet;

static Objectives *out;

// --- The game's state ---------------------------------------------------------

static const TProduct *product(int p) { return &ds.Research_Products[p - 1]; }
static bool done(int p) { return product(p)->State == STATE_DONE; }
static bool unknown(int p) { return product(p)->State == STATE_UNKNOWN; }
static const TRace *race(int r) { return &ds.Races_Races[r - 2]; }
static bool met(int r) { return race(r)->Status != 0; }
static bool system_known(int s) { return ds.Galaxy_SystemStatus[s - 1] >= 0; }
static bool planet_found(int s, int p) { return ds.Galaxy_PlanetStatus[s - 1][p - 1] >= 0; }
static const TBody *body(int s, int p, int m)
{
    return PlanetInfo_BodyAt((int16_t)s, (int16_t)p, (int16_t)m);
}

static int home_buildings(int kind)
{
    return Surface_CountBuildings((int16_t)kind, AMNESTY, 5, 0, false);
}

// Colonies besides New Earth, and their mines.
static int colonies(int *mines)
{
    int n = 0;
    *mines = 0;
    for (int i = 1; i <= ds.Game_PlanetForceCount; i++) {
        const TGroup *g = Groups_At(1, (int16_t)i);
        if ((g->System == AMNESTY && g->Planet == 5 && g->Moon == 0)
            || !body(g->System, g->Planet, g->Moon)->Colony)
            continue;
        n++;
        *mines += SDL_min(Surface_CountBuildings(K_MINE, g->System, g->Planet, g->Moon, false), 9);
    }
    return n;
}

static int groups_of(int kind)
{
    int n = 0;
    for (int i = 1; i <= ds.Game_GroupCount; i++)
        n += Groups_At(0, (int16_t)i)->Kind == kind;
    return n;
}

// Units of the army groups and planet forces: ships in row 0, ground units
// in row 1.
static int armed_units(int row, int type)
{
    int n = 0;
    for (int i = 1; i <= ds.Game_GroupCount; i++)
        if (Groups_At(0, (int16_t)i)->Kind == 1)
            n += Groups_At(0, (int16_t)i)->Units[row][type].Count;
    for (int i = 1; i <= ds.Game_PlanetForceCount; i++)
        n += Groups_At(1, (int16_t)i)->Units[row][type].Count;
    return n;
}

// Weapon pieces (0 laser, 1 twin, 2 missile, 3 plasma), fitted ones too.
static int weapons(int w, int p)
{
    int n = product(p)->Stock;
    for (int row = 0; row < 2; row++)
        for (int type = 0; type < 4; type++) {
            for (int i = 1; i <= ds.Game_GroupCount; i++)
                if (Groups_At(0, (int16_t)i)->Kind == 1)
                    n += Groups_At(0, (int16_t)i)->Units[row][type].Weapons[w];
            for (int i = 1; i <= ds.Game_PlanetForceCount; i++)
                n += Groups_At(1, (int16_t)i)->Units[row][type].Weapons[w];
        }
    return n;
}

// Trade groups' ships of a class (0 Transfer ship, 1 Trade ship, 2 Galleon).
static int trade_units(int type)
{
    int n = 0;
    for (int i = 1; i <= ds.Game_GroupCount; i++)
        if (Groups_At(0, (int16_t)i)->Kind == 2)
            n += Groups_At(0, (int16_t)i)->Units[0][type].Count;
    return n;
}

// --- Building the subchapters ---------------------------------------------------

static void sub(const char *number, const char *title, bool open)
{
    SDL_assert(out->count < OBJECTIVES_SUBS);
    Subchapter *s = &out->subs[out->count++];
    *s = (Subchapter){.number = number, .title = title, .open = open};
}

static ObjectiveStep *step(const char *text, int have, int need, const char *tip)
{
    Subchapter *s = &out->subs[out->count - 1];
    SDL_assert(s->count < OBJECTIVES_STEPS);
    ObjectiveStep *t = &s->steps[s->count++];
    *t = (ObjectiveStep){.tip = tip, .have = SDL_clamp(have, 0, need), .need = need};
    SDL_strlcpy(t->text, text, sizeof t->text);
    return t;
}

// Something to do once.
static void todo(const char *text, bool is_done, const char *tip)
{
    step(text, is_done, 1, tip);
}

// The subchapter's aim is reached: its steps don't matter any more, whatever
// has been used up or lost since.
static void reached(bool aim)
{
    Subchapter *s = &out->subs[out->count - 1];
    for (int i = 0; aim && i < s->count; i++)
        s->steps[i].have = s->steps[i].need;
}

// Something due in `hours`, of a wait of `span` at most.
static void timer(const char *what, int hours, int span)
{
    if (hours <= 0)
        return;
    int i = SDL_min(out->timer_count, OBJECTIVES_TIMERS - 1);
    if (out->timer_count == OBJECTIVES_TIMERS && out->timers[i].hours <= hours)
        return;
    for (; i > 0 && out->timers[i - 1].hours > hours; i--)
        out->timers[i] = out->timers[i - 1];
    out->timers[i] = (ObjectiveTimer){what, hours, SDL_max(span, hours)};
    out->timer_count = SDL_min(out->timer_count + 1, OBJECTIVES_TIMERS);
}

static const struct { const char *name, *intro; } chapters[] = {
    {"A NEW HOME",
     "New Earth needs ore, money and people. Reach for space, and find out who else "
     "lives in this system before it is too late."},
    {"THE JAANOSIANS",
     "You are not alone: the Jaanosians live on Jade. Keep all three meetings with them. "
     "What they give you arms you for what follows."},
    {"THE MORGRULS",
     "The Morgruls come for New Earth. Beat their attacks in space, find allies among "
     "the stars, then strike at their home, Mirach 3."},
    {"THE LEAGUE",
     "Mirach 3 has fallen. Beyond it four races stand together against you. Split them, "
     "and take their worlds one by one."},
    {"EARTH",
     "The League is broken. One world is left. Find the way to Earth, and take it back."},
};

const char *Objectives_ChapterName(int number)
{
    return chapters[number - 1].name;
}

static void wait_for(const char *text, bool is_done, const char *tip)
{
    step(text, is_done, 1, tip)->wait = true;
}

static void research(int p)
{
    char name[40], text[40];
    pstr_get(name, sizeof name, &product(p)->Name);
    SDL_snprintf(text, sizeof text, "Research %s", name);
    int state = product(p)->State;
    int percent = state == STATE_DONE ? 100
                  : state == STATE_DEVELOPING || state == STATE_ANALYSING
                      ? SDL_clamp(product(p)->Progress / 100, 0, 99) : 0;
    ObjectiveStep *s = step(text, percent, 100,
                            state == STATE_UNKNOWN ? "Your developer has not had this idea yet."
                            : ds.Game_StaffHired[DEVELOPER] == 0 ? "Hire a developer first."
                            : "Research-design. If it stops, send your developer on a course.");
    s->percent = true;
    s->product = p;
    s->wait = state == STATE_UNKNOWN;
}

static void hire(int kind, int least, const char *text, const char *tip)
{
    todo(text, ds.Game_StaffHired[kind] >= least, tip);
}

static void hire_commander(void)
{
    hire(COMMANDER, 2, "Hire a war commander", "Commanders. Kyle Douglas, 45,000, or better MACH, 300,000.");
}

// Ships, tanks and the weapons that arm them fully (Groups_SlotLayout): only
// what can be built.
static void army(Fleet want)
{
    const struct { const char *text; int p, row, type, need; } units[] = {
        {"Build Hunters", P_HUNTER, 0, 0, want.hunters},
        {"Build Starfighters", P_STARFIGHTER, 0, 1, want.starfighters},
        {"Build Destroyers", P_DESTROYER, 0, 2, want.destroyers},
        {"Build Cruisers", P_CRUISER, 0, 3, want.cruisers},
        {"Build Battle tanks", P_TANK, 1, 1, want.tanks},
        {"Build Aircraft", P_AIRCRAFT, 1, 2, want.aircraft},
        {"Build Missile launchers", P_LAUNCHER, 1, 3, want.launchers},
    };
    int n[SDL_arraysize(units)] = {0};
    for (int i = 0; i < (int)SDL_arraysize(units); i++) {
        bool big = units[i].p == P_DESTROYER || units[i].p == P_CRUISER;
        if (units[i].need == 0 || !done(units[i].p) || (big && !done(P_SPACE_STATION)))
            continue;
        n[i] = units[i].need;
        step(units[i].text, armed_units(units[i].row, units[i].type) + product(units[i].p)->Stock,
             n[i], big ? "Info-buy. One at a time for each Space station you own."
                       : "Info-buy, then add them to an army group or New Earth's forces.")->product
            = units[i].p;
    }
    const int h = n[0], s = n[1], d = n[2], c = n[3], t = n[4], a = n[5], l = n[6];
    const struct { const char *text, *tip; int p, need; } arms[] = {
        {"Arm: Laser cannons", "2 for each Hunter, 3 for each tank.", P_LASER, 2 * h + 3 * t},
        {"Arm: Twin laser guns", "1 a Hunter or tank, 2 a Destroyer, 4 a Starfighter or Aircraft.",
         P_TWIN, h + 4 * s + 2 * d + t + 4 * a},
        {"Arm: Missiles", "1 a Starfighter or Aircraft, 4 a Destroyer, 6 a Cruiser, 5 a launcher.",
         P_MISSILE, s + 4 * d + 6 * c + a + 5 * l},
        {"Arm: Plasma guns", "1 for each Destroyer, 3 for each Cruiser.", P_PLASMA, d + 3 * c},
    };
    for (int i = 0; i < (int)SDL_arraysize(arms); i++)
        if (arms[i].need && done(arms[i].p))
            step(arms[i].text, weapons(i, arms[i].p), arms[i].need, arms[i].tip)->product = arms[i].p;
}

// A race's home: a spy satellite, intel 40, the invasion.
static void conquer(const char *number, const char *name, int r, int s, int p)
{
    const TBody *b = body(s, p, 0);
    char text[40];
    sub(number, name, true);
    todo("Find the way there", system_known(s), "Explorers and a better pilot open new systems.");
    SDL_snprintf(text, sizeof text, "Spy satellite at %s", name);
    todo(text, b->Satellite == SPY_SATELLITE || b->InfoLevel >= INVADE_INTEL,
         "By satellite carrier. A normal satellite would be lost.");
    todo("Meet its people", met(r), "Send a trade group. Without contact the intel stops at 31.");
    step("Gather intel", b->InfoLevel, INVADE_INTEL, "The spy satellite gathers it day by day.")->wait = true;
    SDL_snprintf(text, sizeof text, "Invade %s", name);
    todo(text, false, "Star map, Ground war: an army group with a Destroyer. Save first.");
    reached(race(r)->Status < 0 || race(r)->Status == 6 || b->Owner != r);
}

// --- The chapters -----------------------------------------------------------------

static const char *const apollo_tip = "Satellite screen: pick Apollo, New Earth's moon.";

static void supplies(const char *number)
{
    int mines, n = colonies(&mines);
    sub(number, "Supplies", true);
    step("Found colonies", n, 3, "Apollo, Mir and Penelope: 100,000 each, on a surveyed world.");
    step("Mines on New Earth", home_buildings(K_MINE), 9, "Planet main, build. Each needs a Miner droid.");
    step("Droids in those mines", body(AMNESTY, 5, 0)->Droids, 9, "Info-buy Miner droids, then assign them.");
    if (n > 0)
        step("Mines in your colonies", mines, 9 * SDL_min(n, 3), "9 in each, and a Spaceport to bring droids.");
    if (done(P_TRADE_SHIP))
        step("Build Trade ships", trade_units(1) + product(P_TRADE_SHIP)->Stock, 10,
             "They haul Energon, Raenium and Texon home.")->product = P_TRADE_SHIP;
    step("Derricks on New Earth", home_buildings(K_DERRICK), 20, "Detoxin, for the fleet to come.");
}

static void chapter_new_home(void)
{
    // Before contact this timer is the day the Jaanosians are lost.
    const int deadline = ds.Intel_Race2Timer3;
    timer("Reach Jade", deadline, 6400);
    const TBody *apollo = body(AMNESTY, 5, 1);
    const bool on_apollo = apollo->Satellite != 0;
    const bool lost_one = ds.Intel_SatTheftTimer > 0 || ds.Intel_SatTheftDone || !unknown(P_CARRIER);
    const int sats = product(P_SATELLITE)->Stock;

    sub("1.1", "Satellite", true);
    hire(DEVELOPER, 2, "Hire a developer", "Commanders. Thomas Dempsey, 15,000.");
    research(P_SATELLITE);
    step("Build Satellites", sats + on_apollo, 1, "Info-buy.")->product = P_SATELLITE;
    todo("Launch a satellite to Apollo", on_apollo, apollo_tip);
    reached(on_apollo || !unknown(P_STATION));

    sub("1.2", "First mines", true);
    research(P_DROID);
    step("Mines on New Earth", home_buildings(K_MINE), 3, "Planet main, build.");
    step("Droids in those mines", body(AMNESTY, 5, 0)->Droids, 3, "Info-buy Miner droids, then assign them.");

    sub("1.3", "Satellite carrier", on_apollo || lost_one);
    step("Build another Satellite", sats + lost_one, 1, "Info-buy.")->product = P_SATELLITE;
    todo("Launch it at another planet", lost_one, "It will be lost. That starts the idea of the carrier.");
    research(P_CARRIER);
    hire(PILOT, 2, "Hire a pilot", "Commanders. Jack Benson, 25,000, flies to other systems too.");
    step("Build Satellite carriers", product(P_CARRIER)->Stock + groups_of(4), 1, "Info-buy, then Ship info, new group.")->product = P_CARRIER;
    todo("Survey worlds for ore", !unknown(P_STATION), "Satellites by carrier to Penelope, Mir and their neighbours.");
    reached(!unknown(P_STATION));

    sub("1.4", "The city", true);
    step("Vehicle plant", home_buildings(K_VEHICLE), 1, "Planet main, build. The Stadium needs it.");
    hire(BUILDER, 2, "Hire a builder", "Elanor Brady, 26,000, will do for now. William Forbs, 70,000, can found colonies anywhere.");
    step("Stadium", home_buildings(K_STADIUM), 1, "Planet main, build. Needs Elanor Brady or William Forbs.");
    step("Housing (Building)", home_buildings(K_HOUSING), 8, "More people, more tax: 7,000 live in each.");

    const int stations = Surface_CountBuildings(K_STATION, AMNESTY, 5, 1, false);
    const int haulers = trade_units(0) + trade_units(1) + product(P_TRANSFER)->Stock + product(P_TRADE_SHIP)->Stock;
    sub("1.5", "Miner station", !unknown(P_STATION));
    research(P_STATION);
    research(P_TRANSFER);
    step("Build a Miner station", product(P_STATION)->Stock + stations, 1, "Info-buy.")->product = P_STATION;
    step("Build a Transfer ship", haulers, 1, "Info-buy.")->product = P_TRANSFER;
    step("Form a trade group", groups_of(2), 1, "Ship info, new group. Add the ship and load the station.");
    todo("Place the station on Apollo", stations > 0, "From the group in Apollo's orbit. It starts the Control Centre.");
    reached(!unknown(P_CONTROL));

    int mines, n = colonies(&mines);
    sub("1.6", "Colonies", !unknown(P_CONTROL));
    research(P_CONTROL);
    step("Found colonies", n, 3, "Apollo, Mir and Penelope: 100,000 each, on a surveyed world.");
    step("Mines in your colonies", mines, 9, "Build them on site, and a Spaceport to bring droids.");

    sub("1.7", "First contact", done(P_TRANSFER));
    if (!planet_found(AMNESTY, 7))
        wait_for("Find Jade", false, "New Earth's observatory finds it in time. Keep it standing.");
    else
        todo("Find Jade", true, "");
    step("Have a trade group", groups_of(2), 1, "Ship info, new group.");
    todo("Send the group to Jade", false, "Meet the Jaanosians there. Without them there are no Hunters.");
    if (deadline > 0 && deadline < 60 * 24)
        out->current = out->count - 1;  // before anything else
}

static void chapter_jaanosians(void)
{
    if (!ds.Intel_Race2Done1)
        timer("Meeting 1", ds.Intel_Race2Timer1, 720);
    else if (!ds.Intel_Race2Done2)
        timer("Meeting 2", ds.Intel_Race2Timer2, 770);
    else if (!ds.Intel_Race2Done3)
        timer("Meeting 3", ds.Intel_Race2Timer3, 1320);
    if (ds.Intel_DevAwayTimer > 0)
        timer("Developer back", ds.Intel_DevAwayTimer, 90);

    sub("2.1", "Communicator", true);
    research(P_COMMUNICATOR);

    sub("2.2", "The meetings", true);
    wait_for("Meeting 1: lend your scientist", ds.Intel_Race2Done1, "They call you. Agree: the developer comes back.");
    if (!ds.Intel_Race2Done2)
        step("Credits for their device", (int)SDL_min(ds.Game_Credits, 16000), 16000, "Keep them until meeting 2.");
    wait_for("Meeting 2: buy the device", ds.Intel_Race2Done2, "16,000 credits.");
    wait_for("Meeting 3: agree to help", ds.Intel_Race2Done3, "It brings the plans of the Hunter.");

    sub("2.3", "Hunters", done(P_HUNTER));
    hire_commander();
    army((Fleet){.hunters = 20});
    step("Form an army group", groups_of(1), 1, "Ship info, new group. It must wait at New Earth.");

    supplies("2.4");
}

static void chapter_morgruls(void)
{
    const int stage = ds.Game_StoryStage;
    if (!ds.Intel_MorgrulAttack1Done)
        timer("Morgruls set out", ds.Intel_MorgrulAttack1Timer, 650);
    else if (!ds.Intel_MorgrulAttack2Done)
        timer("Morgruls set out", ds.Intel_MorgrulAttack2Timer, 1400);
    else if (!ds.Intel_MorgrulAttack3Done)
        timer("Morgruls set out", ds.Intel_MorgrulAttack3Timer, 1150);

    if (unknown(P_HUNTER)) {
        sub("3.1", "No Hunters", true);
        todo("Load an earlier save", false, "All three Jaanosian meetings need the Communicator.");
        return;
    }
    const char *const defend = "Win in space. Keep trade groups away from New Earth.";
    sub("3.1", "The first attack", true);
    hire_commander();
    army((Fleet){.hunters = 20});
    step("Form an army group", groups_of(1), 1, "Ship info, new group. It must wait at New Earth.");
    wait_for("Defend New Earth", false, defend);
    reached(ds.Intel_FirstBattleWon || stage > 2);

    sub("3.2", "Radio", true);
    todo("Land a trade group on Jade", !unknown(P_RADIO), "What is left of the Jaanosians starts the Radio.");
    research(P_RADIO);

    sub("3.3", "The second attack", ds.Intel_FirstBattleWon != 0);
    army((Fleet){.hunters = 20, .starfighters = 30, .tanks = 20});
    wait_for("Defend New Earth", false, defend);
    reached(stage > 2);

    sub("3.4", "Hyperspace", !unknown(P_HYPERSPACE));
    research(P_HYPERSPACE);
    research(P_GALLEON);
    step("Build a Galleon", trade_units(2) + product(P_GALLEON)->Stock, 1, "Info-buy. It takes a trade group out of the system.")->product = P_GALLEON;
    reached(met(KALLS) && done(P_GALLEON));

    sub("3.5", "Phoenix", system_known(PHOENIX) && done(P_GALLEON));
    todo("Send the Galleon to Phoenix 3", met(KALLS), "Ask the Kalls for their weapons.");
    todo("Find Phoenix 5", met(PHELONIANS), "Space Local: the Informer knows the way, for 500.");
    if (ds.Intel_Phoenix1Armed && !ds.Intel_Phoenix1Done && !ds.Intel_KallTurnCancelled) {
        if (ds.Intel_KallForceSent)
            todo("Send a group to Phoenix 1", false, "Ask the ship: \"Tell me, what are your plans?\"");
        else
            wait_for("Kall fleet moves to Phoenix 5", false, "Answer Phoenix 1's S.O.S. only after that.");
    }

    sub("3.6", "The third attack", stage >= 3);
    army((Fleet){.hunters = 20, .starfighters = 30, .tanks = 20});
    wait_for("Defend New Earth", false, defend);
    reached(stage > 3);

    sub("3.7", "The Stranger", stage >= 4);
    step("Credits for the Stranger", (int)SDL_min(ds.Game_Credits, 30000), 30000, "Space Local.");
    todo("Hire him and ask what he knows", false, "Space Local: ask the bartender about him first.");
    reached(system_known(MIRACH));

    sub("3.8", "Destroyers", system_known(MIRACH));
    todo("Scout Mirach 2 Moon 1", !unknown(P_DESTROYER), "Land a group or put a satellite there.");
    research(P_MISSILE);
    research(P_DESTROYER);
    research(P_SPACE_STATION);
    step("Build a Space station", product(P_SPACE_STATION)->Stock, 1, "Info-buy. Destroyers are built there.")->product = P_SPACE_STATION;

    sub("3.9", "Invasion fleet", done(P_SPACE_STATION));
    army((Fleet){.hunters = 20, .starfighters = 30, .destroyers = 5, .tanks = 60});

    conquer("3.10", "Mirach 3", MORGRULS, MIRACH, 3);
    out->subs[out->count - 1].open = system_known(MIRACH);
}

static void chapter_league(void)
{
    static const int league[] = {LISONIANS, UNDORLINGS, HIRACHI, DRUEDIANS};
    int contacts = 0;
    for (int i = 0; i < 4; i++)
        contacts += met(league[i]);
    if (ds.Intel_System4Warned && !ds.Intel_System4Destroyed)
        timer("Leave Antares", ds.Intel_System4DestroyTimer, 1100);

    sub("4.1", "The best crew", true);
    hire(PILOT, 3, "Hire Julie-Anne Roxford", "Commanders, 120,000. Only she flies beyond Mirach.");
    hire(DEVELOPER, 3, "Hire Klaatoo", "Commanders, 250,000. The last inventions need this developer.");

    const bool allied = race(ERANS)->Status == 6;
    sub("4.2", "Antares", system_known(ANTARES));
    todo("Found a colony on Antares 3", body(ANTARES, 3, 0)->Colony != 0, "100,000 credits, on a surveyed world.");
    step("Observatory there", Surface_CountBuildings(K_OBSERVATORY, ANTARES, 3, 0, false), 1, "Its warning brings the Erans.");
    wait_for("Wait for the warning", ds.Intel_System4Warned != 0, "The Observatory needs some time.");
    todo("Send a group to the Erans", allied, "At Antares 3. Welcome them to your worlds, then leave.");
    reached(allied || ds.Intel_System4Destroyed);

    sub("4.3", "Meet the League", true);
    step("Meet the four races", contacts, 4, "Trade groups to Orionis 3 and Lyrae 3, 5 and 7. One attack follows.");

    sub("4.4", "Split the League", allied && met(LISONIANS) && met(UNDORLINGS));
    todo("Buy the bartender's tip", ds.Pub_StoryFlags[4] != 0, "Space Local, 5,000 credits.");
    todo("Send the Eran to the Undorlings", ds.Pub_StoryFlags[5] != 0, "Space Local. They change sides and bring the Aircraft.");
    reached(race(UNDORLINGS)->Status == 6 || race(UNDORLINGS)->Status < 0);

    sub("4.5", "War fleet", true);
    army((Fleet){.hunters = 40, .starfighters = 45, .destroyers = 8, .tanks = 60, .aircraft = 20});

    conquer("4.6", "Orionis 3", DRUEDIANS, ORIONIS, 3);
    conquer("4.7", "Lyrae 5", HIRACHI, LYRAE, 5);
    conquer("4.8", "Lyrae 7", LISONIANS, LYRAE, 7);
    if (race(UNDORLINGS)->Status != 6) {
        conquer("4.9", "Lyrae 3", UNDORLINGS, LYRAE, 3);
        out->subs[out->count - 1].open = race(HIRACHI)->Status < 0 && race(LISONIANS)->Status < 0;
    }
}

static void chapter_earth(void)
{
    sub("5.1", "Rigel 1", true);
    hire(PILOT, 3, "Hire Julie-Anne Roxford", "Commanders, 120,000. Only she flies beyond Mirach.");
    todo("Scout Rigel 1", !unknown(P_PLASMA), "Land a group or put a satellite there.");
    research(P_PLASMA);
    research(P_LAUNCHER);

    sub("5.2", "The Syonians", true);
    hire(DEVELOPER, 3, "Hire Klaatoo", "Commanders, 250,000. The Mental radar needs this developer.");
    research(P_RADAR);
    wait_for("Find Rigel 2", planet_found(RIGEL, 2), "The Mental radar finds it within days.");
    todo("Send a trade group to Rigel 2", false, "Thank the Syonians for their confidence.");
    reached(system_known(SUN));

    sub("5.3", "The last fleet", true);
    army((Fleet){.hunters = 50, .starfighters = 50, .destroyers = 10, .cruisers = 10, .tanks = 60,
                 .aircraft = 20, .launchers = 50});

    conquer("5.4", "Earth", EARTHLINGS, SUN, 3);
    out->subs[out->count - 1].open = system_known(SUN);
}

// --- Which one is on ----------------------------------------------------------------

bool Objectives_StepDone(const ObjectiveStep *s)
{
    return s->have >= s->need;
}

int Objectives_FirstOpen(const Subchapter *s)
{
    int i = 0;
    while (i < s->count && Objectives_StepDone(&s->steps[i]))
        i++;
    return i;
}

// The first subchapter after `from` with something to do; with `waiting`
// also one where only time has to pass.
const Subchapter *Objectives_Completed(const Objectives *o)
{
    int n = 0;
    while (n < o->count && o->subs[n].open && Objectives_FirstOpen(&o->subs[n]) == o->subs[n].count)
        n++;
    return n ? &o->subs[n - 1] : nullptr;
}

static int find(int from, bool waiting)
{
    for (int i = from; i < out->count; i++) {
        const Subchapter *s = &out->subs[i];
        for (int k = Objectives_FirstOpen(s); s->open && k < s->count; k++)
            if (!Objectives_StepDone(&s->steps[k])) {
                if (waiting || !s->steps[k].wait)
                    return i;
                break;  // the steps after it have to wait too
            }
    }
    return -1;
}

// --- Ore --------------------------------------------------------------------------------

bool Objectives_OrePrecious(int ore)
{
    return body(AMNESTY, 5, 0)->Deposits[ore] == 0;
}

void Objectives_OreName(int ore, char buf[16])
{
    pstr_get(buf, 16, &ds.Names_Ores[ore]);
    for (size_t n = SDL_strlen(buf); n > 0 && buf[n - 1] == ' '; n--)
        buf[n - 1] = '\0';
}

static bool uses(const ObjectiveStep *s, int ore)
{
    return s->product && !s->percent && !Objectives_StepDone(s) && product(s->product)->Ores[ore];
}

// What the wanted pieces take that a week can build, those in the queue being
// paid for.
static void ore_use(void)
{
    bool counted[36] = {};
    SDL_zeroa(out->ore_use);
    for (int i = 0; i < out->count; i++)
        for (int k = 0; out->subs[i].open && k < out->subs[i].count; k++) {
            const ObjectiveStep *s = &out->subs[i].steps[k];
            if (!s->product || s->percent || Objectives_StepDone(s) || counted[s->product]
                || !done(s->product))
                continue;
            counted[s->product] = true;
            const TProduct *p = product(s->product);
            int week = SDL_max(7 * 24 * ds.Game_ProductionRate / SDL_max(p->WorkPerPiece, 1), 1);
            if (p->SpaceBuilt)
                week = SDL_max(product(P_SPACE_STATION)->Stock, 1);
            int n = SDL_min(s->need - s->have - p->Queued, week);
            for (int o = 0; n > 0 && o < 6; o++)
                out->ore_use[o] += p->Ores[o] * n;
        }
}

// Where more of an ore can come from: waiting at a colony, a colony with room
// for mines, the free world with most of it (its other precious ores count a
// little).
static void ore_source(OreShortage *w)
{
    int32_t most = 0;
    int mine = 0, find = 0;
    OreShortage at_mine = *w, at_find = *w;
    for (int16_t s = 1; s <= 8; s++)
        for (int16_t p = 1; ds.Galaxy_SystemStatus[s - 1] == 1 && p <= ds.Galaxy_PlanetCount[s - 1]; p++) {
            if (!planet_found(s, p))
                continue;
            const int moons = *(const uint8_t *)(ds.Galaxy_MoonLists[s - 1] + (p - 1));
            for (int16_t m = 0; m <= moons; m++) {
                const TBody *b = body(s, p, m);
                const bool home = s == AMNESTY && p == 5 && m == 0;
                if (b->SurfaceType == 2)  // gaseous
                    continue;
                if (b->Owner == 1 && !home && b->Stores[w->ore] > most) {
                    most = b->Stores[w->ore];
                    w->system = s, w->planet = p, w->moon = m;
                }
                if (b->Owner == 1 && b->Colony && b->Deposits[w->ore] > mine
                    && (w->ore == 0 ? b->Deposits[0] >= 10 && Surface_CountBuildings(K_DERRICK, s, p, m, false) < 20
                                    : b->Mineable && b->Droids < 9)) {
                    mine = b->Deposits[w->ore];
                    at_mine.system = s, at_mine.planet = p, at_mine.moon = m;
                }
                int worth = b->Deposits[w->ore] * 10;
                for (int o = 0; o < 6 && worth; o++)
                    worth += Objectives_OrePrecious(o) ? b->Deposits[o] : 0;
                if (b->Owner == 0 && b->Mineable && !b->Droids && w->ore != 0 && worth > find) {
                    find = worth;
                    at_find.system = s, at_find.planet = p, at_find.moon = m;
                }
            }
        }
    if (most >= SDL_max((w->need - w->have) / 2, 1000)) {
        w->remedy = ORE_HAUL;
    } else if (mine >= 20) {
        *w = at_mine;
        w->remedy = ORE_MINE;
    } else {
        *w = at_find;
        w->remedy = ORE_FIND;
    }
}

// The ore that is furthest from enough, a precious one before the others.
static void ore_shortage(void)
{
    ore_use();
    out->ore = (OreShortage){};
    if (out->number < 2)
        return;
    const int32_t room = Groups_PlanetStorage(AMNESTY, 5, 0) * 900;
    int64_t worst = 0;
    for (int o = 0; o < 6; o++) {
        int32_t need = SDL_min(out->ore_use[o], room), have = SDL_max(ds.Game_HomeStock[o], 0);
        if (have >= need)
            continue;
        int64_t lack = (int64_t)(need - have) * 1000 / need + (Objectives_OrePrecious(o) ? 2000 : 1);
        if (lack > worst) {
            worst = lack;
            out->ore = (OreShortage){.remedy = ORE_FIND, .ore = o, .have = have, .need = need};
        }
    }
    if (out->ore.remedy)
        ore_source(&out->ore);
}

// Its step goes before the one it holds up; the text says about where, the
// tip exactly.
static void ore_step(void)
{
    static char tip[100];
    const OreShortage *w = &out->ore;
    if (!w->remedy || out->current < 0 || out->subs[out->current].count >= OBJECTIVES_STEPS)
        return;
    char ore[16], where[40] = "", near[40], text[40];
    Objectives_OreName(w->ore, ore);
    if (w->planet)
        PlanetInfo_GetBodyName(where, sizeof where, w->system, w->planet, w->moon);
    if (w->remedy == ORE_HAUL) {
        SDL_snprintf(text, sizeof text, "Bring %s home", ore);
        SDL_snprintf(tip, sizeof tip, "%d t wait on %s. Send a trade group, or give it a route.",
                     (int)body(w->system, w->planet, w->moon)->Stores[w->ore], where);
    } else if (w->remedy == ORE_MINE) {
        SDL_snprintf(text, sizeof text, "Mine more %s", ore);
        SDL_snprintf(tip, sizeof tip, w->ore == 0 ? "%s has it. Build more Derricks there."
                                                  : "%s has it: up to 9 mines there, each with a droid.", where);
    } else if (!w->planet) {
        SDL_snprintf(text, sizeof text, "Find %s", ore);
        SDL_strlcpy(tip, "No free world you can reach has any. Trade for it, or conquer.", sizeof tip);
    } else {
        PlanetInfo_GetBodyName(near, sizeof near, w->system, w->planet, 0);
        if (w->moon)
            SDL_snprintf(text, sizeof text, "Find %s near %s", ore, near);
        else
            SDL_snprintf(text, sizeof text, "Find %s on a free planet", ore);
        SDL_snprintf(tip, sizeof tip, "%s has most. Found a colony, or place a Miner station.", where);
    }
    Subchapter *s = &out->subs[out->current];
    int at = Objectives_FirstOpen(s);
    while (at < s->count && !uses(&s->steps[at], w->ore))
        at++;
    SDL_memmove(&s->steps[at + 1], &s->steps[at], (size_t)(s->count - at) * sizeof *s->steps);
    s->count++;
    s->steps[at] = (ObjectiveStep){.tip = tip, .have = w->have, .need = w->need};
    SDL_strlcpy(s->steps[at].text, text, sizeof s->steps[at].text);
}

// The story up to the chapter, as it went in this game.
static const char *recap(int number)
{
    switch (number) {
    case 1:  // the intro
        return "Two research ships left Earth to find new worlds. Then an uprising overthrew the "
               "old regime. Its last order let Explorer 2 go. Asteroids wrecked the ship, and most "
               "of the crew never reached the ground. Those who did founded New Earth.";
    case 2:
        return "New Earth dug its first mines and sent its ships out into the system. On Jade "
               "they found others: the Jaanosians.";
    case 3:
        if (unknown(P_HUNTER))
            return "The Jaanosians called for help, and no help came. The Morgruls destroyed their "
                   "base and took Jade.";
        return "The Jaanosians shared what they knew, and with their last call for help came the "
               "plans of the Hunter. It did not save them: the Morgruls destroyed their base and "
               "took Jade.";
    case 4:
        return "The Morgruls came for New Earth, and it held. Explorer 1, lost on a moon of Mirach "
               "2, gave you the Destroyer. Your army followed the Morgruls home and took Mirach 3.";
    default:
        if (race(UNDORLINGS)->Status == 6)
            return "The Undorlings left the League and joined you. The Druedians, the Hirachi and "
                   "the Lisonians fought on, and lost their home worlds one after the other.";
        return "The four races of the League fought side by side. All of them have lost their home "
               "worlds to your army.";
    }
}

int Objectives_Chapter(void)
{
    return ds.Game_StoryStage >= 6 ? 5 : ds.Game_StoryStage == 5 ? 4 : ds.Game_StoryStage >= 2 ? 3
           : met(JAANOSIANS) ? 2 : 1;
}

void Objectives_Compute(Objectives *o)
{
    static void (*const compute[])(void) = {chapter_new_home, chapter_jaanosians, chapter_morgruls,
                                            chapter_league, chapter_earth};
    out = o;
    o->number = Objectives_Chapter();
    o->chapter = chapters[o->number - 1].name;
    o->recap = recap(o->number);
    o->intro = chapters[o->number - 1].intro;
    o->count = 0;
    o->timer_count = 0;
    o->current = -1;
    compute[o->number - 1]();
    if (o->current >= 0 && !o->subs[o->current].open)
        o->current = -1;
    if (o->current < 0)
        o->current = find(0, false);
    if (o->current < 0)
        o->current = find(0, true);
    ore_shortage();
    ore_step();
}
