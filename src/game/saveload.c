#include "game/saveload.h"

#include <SDL3/SDL.h>
#include <string.h>

#include "game/anim.h"
#include "game/autosave.h"
#include "game/blit.h"
#include "game/chapters.h"
#include "game/courses.h"
#include "game/gfx.h"
#include "game/gfxpath.h"
#include "game/improvements.h"
#include "game/lang.h"
#include "game/main_program.h"
#include "game/message.h"
#include "game/mouse.h"
#include "game/music.h"
#include "game/options.h"
#include "game/portcmd.h"
#include "game/routes.h"
#include "game/sound.h"
#include "game/storefull.h"
#include "game/system.h"
#include "game/textfile.h"
#include "platform/fs.h"
#include "platform/playerdir.h"

enum { SLOT_SIZE = 0x16, SLOT_COUNT = 12 };

static uint8_t *slot_entry(int16_t n)
{
    return ds.SaveLoad_SlotTable + (n - 1) * SLOT_SIZE;
}

// Port improvement (game/autosave.h): the disk screen's rows, the
// autosave the 13th, and where the first is drawn.
static int16_t slot_rows(void)
{
    return improvements.autosave ? AUTOSAVE_SLOT : SLOT_COUNT;
}

static int16_t slot_y(int16_t n)
{
    return (int16_t)((n - 1) * 9 + (improvements.autosave ? AUTOSAVE_ROWS_Y : 0x40));
}

// --- Files -------------------------------------------------------------------

static char *save_dir;
static bool save_dir_set;

void SaveLoad_SetSaveDir(const char *dir)
{
    SDL_free(save_dir);
    save_dir = nullptr;
    save_dir_set = dir != nullptr;
    if (!dir)
        return;
    size_t n = strlen(dir);
    bool slash = n > 0 && (dir[n - 1] == '/' || dir[n - 1] == '\\');
    SDL_asprintf(&save_dir, "%s%s", dir, slash ? "" : "/");
    SDL_CreateDirectory(save_dir);
}

static const char *player_dir(void)
{
    if (!save_dir_set) {
        save_dir_set = true;
        save_dir = playerdir_path("save/");
        if (save_dir)
            SDL_CreateDirectory(save_dir);
    }
    return save_dir;
}

// A slot's file: save\spidysav.<slot> in the DOS format, save/reunion.<slot>
// in the port's, in the player's directory; the autosave's is
// save/reunion.auto, in the port's only. False without a directory.
static bool slot_path(char *path, size_t size, int16_t slot, bool port)
{
    const char *dir = player_dir();
    if (!dir || (slot == AUTOSAVE_SLOT && !port))
        return false;
    if (slot == AUTOSAVE_SLOT)
        SDL_snprintf(path, size, "%sreunion.auto", dir);
    else
        SDL_snprintf(path, size, "%s%s.%d", dir, port ? "reunion" : "spidysav", slot);
    return true;
}

static SDL_IOStream *open_slot(int16_t slot, bool port, bool write)
{
    char path[1024];
    return slot_path(path, sizeof path, slot, port) ? SDL_IOFromFile(path, write ? "wb" : "rb")
                                                    : nullptr;
}

// What each slot's file is (SaveLoad_ReadSlotNames).
typedef enum : uint8_t {
    SLOT_DOS,
    SLOT_PORT,
    SLOT_NEWER,  // the port's format, of a version this port doesn't know
} SlotFormat;

static SlotFormat slot_format[AUTOSAVE_SLOT + 1];

// The port's format: a header, then the DOS blocks with the building table
// cut to its count, then the routes and, from version 2, the courses.
static const uint8_t PORT_MAGIC[8] = {'R', 'E', 'U', 'N', 'I', 'O', 'N', 0x1A};
enum : uint16_t { PORT_VERSION = 2 };

// --- The block list -----------------------------------------------------------

typedef struct SaveBlock {
    uint16_t off;   // the field, or the pointer field whose block is saved (ptr)
    uint16_t size;
    bool ptr;
} SaveBlock;

// A field, its first `size` bytes, or `size` bytes of the block it points to.
// The fields are the game's data in its own little-endian layout (records
// are packed as in the original), so their bytes are the file's.
#define F(field) { offsetof(DSeg, field), sizeof(((DSeg *)nullptr)->field), false }
#define PART(field, size) { offsetof(DSeg, field), (size), false }
#define P(field, size) { offsetof(DSeg, field), (size), true }

// The original's order. It writes the twelve Pub_StoryFlags one by one, the
// same bytes as the array; Staff_DevSkills only the first grade's.
static const SaveBlock blocks[] = {
    F(Staff_Level), PART(Staff_DevSkills, sizeof(ds.Staff_DevSkills[0])), P(Message_Log, 0x31B),
    F(Message_LogCount), F(Pub_People), F(Pub_Deals), F(Races_Hostile), F(Pub_StoryFlags),
    F(Galaxy_AmnestyNames), F(Galaxy_AmnestyBodies), F(Galaxy_PhoenixNames),
    F(Galaxy_PhoenixBodies), F(Galaxy_MirachNames), F(Galaxy_MirachBodies), F(Galaxy_AntaresNames),
    F(Galaxy_AntaresBodies), F(Galaxy_OrionisNames), F(Galaxy_OrionisBodies), F(Galaxy_LyraeNames),
    F(Galaxy_LyraeBodies), F(Galaxy_RigelNames), F(Galaxy_RigelBodies), F(Galaxy_SunNames),
    F(Galaxy_SunBodies), F(Galaxy_PlanetStatus), F(Galaxy_SystemStatus), F(Sim_Observatories),
    F(Sim_UniversityCount), F(Game_CurSystem), F(Game_CurPlanet), F(Game_CurMoon), F(Game_Hero),
    F(Game_HeroSpriteX), F(Research_Products), F(Game_SelInvention), F(Game_CurResearch),
    F(Game_StaffExp), F(Game_DevSkill), F(Game_ProductionRate), F(Game_StaffHired), F(Game_Credits),
    F(Game_HomeStock), F(Game_Year), F(Game_Month), F(Game_Day), F(Game_Hour),
    F(Game_ColonySetupCount), F(Game_ColonySetups), F(Game_BuildingCount), P(Game_Buildings, 14000),
    F(Races_Races), F(Game_ShownGroupCount), F(Game_GroupCount), F(Game_PlanetForceCount),
    F(Game_SelGroup), F(Game_SelGroup0), F(Game_SelGroup1), F(Game_GroupList),
    P(Game_Groups, 0x2840), F(Game_GroupsEnabled), F(Game_GroupKindAllowed), F(Game_IdeaTimer),
    F(Game_StoryStage), F(Intel_MorgrulAttack3Won), F(Intel_Flag5D3D), F(Intel_KallForceSent),
    F(Intel_KallTurnCancelled), F(Intel_LaunchTimer), F(Intel_LaunchRace), F(Intel_LaunchForce),
    F(Intel_LaunchMission), F(Intel_FirstJumpSeen), F(Intel_SatTheftTimer), F(Intel_SatTheftDone),
    F(Intel_Race2Timer1), F(Intel_Race2Done1), F(Intel_DevAwayTimer), F(Intel_Race2Timer2),
    F(Intel_Race2Done2), F(Intel_Race2Timer3), F(Intel_Race2Done3), F(Intel_Race2Timer4),
    F(Intel_Race2Done4), F(Intel_Invention14Timer), F(Intel_Invention14Revealed),
    F(Intel_MorgrulAttack1Timer), F(Intel_MorgrulAttack1Done), F(Intel_FirstBattleWon),
    F(Intel_FirstGroundLost), F(Intel_MorgrulAttack2Timer), F(Intel_MorgrulAttack2Done),
    F(Intel_MorgrulAttack2Open), F(Intel_Phoenix1Timer), F(Intel_Phoenix1Done),
    F(Intel_Phoenix1Armed), F(Intel_MorgrulAttack3Timer), F(Intel_MorgrulAttack3Done),
    F(Intel_MorgrulAttack3Open), F(Intel_Race4Timer), F(Intel_Race4Done), F(Intel_KallTurnTimer),
    F(Intel_KallTurnDone), F(Intel_JointAttackTimer), F(Intel_JointAttackDone), F(Intel_Race5Timer),
    F(Intel_Race5Done), F(Intel_Msg14Timer), F(Intel_Msg14Done), F(Intel_System3Timer),
    F(Intel_MorgrulBeaten), F(Intel_System4DestroyTimer), F(Intel_System4Destroyed),
    F(Intel_Pub4HintOff), F(Intel_System4WarnTimer), F(Intel_System4Warned),
    F(Intel_System4TalkArmed), F(Intel_Race7to10Timer), F(Intel_Race7to10Done), F(Intel_Pub10Done),
    F(Intel_Pub7Done), F(Advisor_TrainingTimer), F(Advisor_TrainingKind), F(Advisor_TrainingCourse),
    F(Advisor_TrainingPrice),
};

#undef F
#undef PART
#undef P

// 1a3e:0240 Block (nested in SaveLoadGame): one BlockWrite/BlockRead + CheckIO.
static bool block(SDL_IOStream *f, void *buf, size_t size, bool save)
{
    return (save ? SDL_WriteIO(f, buf, size) : SDL_ReadIO(f, buf, size)) == size;
}

static bool word(SDL_IOStream *f, uint16_t *w, bool save)
{
    uint8_t b[2] = {(uint8_t)*w, (uint8_t)(*w >> 8)};
    bool ok = block(f, b, 2, save);
    *w = (uint16_t)(b[0] | b[1] << 8);
    return ok;
}

// One table of the port's records: its count and record size, then the
// records. A count of more than `count` or another size fails.
static bool records(SDL_IOStream *f, void *table, uint16_t count, uint16_t size, bool save)
{
    uint16_t n = count, sz = size;
    if (!word(f, &n, save) || !word(f, &sz, save) || n > count || sz != size)
        return false;
    if (!save)
        memset(table, 0, (size_t)count * size);
    return block(f, table, (size_t)n * size, save);
}

// The port's format has its records after the blocks: the routes'
// (game/routes.h), then from version 2 the courses' (game/courses.h).
static bool port_records(SDL_IOStream *f, uint16_t version, bool save)
{
    if (!records(f, Routes_Table, ROUTE_SLOTS, sizeof(Route), save))
        return false;
    if (version < 2) {
        Courses_Reset();
        return true;
    }
    return records(f, Courses_Extra, COURSE_KINDS, sizeof(Course), save);
}

// The slot name as string[19] (the first 20 bytes of the string[20] at
// `name`), then the blocks. The port's format (port) starts with its magic
// and version, has only the buildings in use of the building table, and
// ends with its records.
static bool transfer(SDL_IOStream *f, uint8_t *name, bool save, bool port)
{
    bool ok = true;
    uint16_t version = PORT_VERSION;
    if (port) {
        uint8_t magic[sizeof PORT_MAGIC];
        memcpy(magic, PORT_MAGIC, sizeof magic);
        ok = block(f, magic, sizeof magic, save) && word(f, &version, save)
             && memcmp(magic, PORT_MAGIC, sizeof magic) == 0 && version <= PORT_VERSION;
    }
    ok = ok && block(f, name, 0x14, save);
    for (size_t i = 0; ok && i < sizeof blocks / sizeof blocks[0]; i++) {
        void *p = (uint8_t *)&ds + blocks[i].off;
        if (blocks[i].ptr)
            memcpy(&p, p, sizeof p);  // the block the pointer field points to
        size_t size = blocks[i].size;
        if (blocks[i].off == offsetof(DSeg, Game_Buildings)) {
            // The count, just read or written, fails past what the format
            // holds: the DOS table's 1,000 records, or the port's limit.
            int16_t count = ds.Game_BuildingCount;
            if (count < 0 || count > (port ? BUILDINGS_MAX : BUILDINGS_DOS)
                || !Game_ReserveBuildings(count))
                return false;
            p = ds.Game_Buildings;
            if (port) {
                size = (size_t)count * sizeof(TBuilding);
                if (!save && size < blocks[i].size)
                    memset((uint8_t *)p + size, 0, blocks[i].size - size);
            }
        }
        ok = block(f, p, size, save);
    }
    if (port)
        ok = ok && port_records(f, version, save);
    else if (ok && !save) {
        Routes_Reset();
        Courses_Reset();
    }
    // Port addition: frozen cheats (game/options.h) hold the loaded stocks.
    // Saves of earlier port versions may end in a cheats trailer; it is
    // never read.
    if (ok && !save) {
        Options_Rebase();
        StoreFull_Reset();  // port improvement (game/storefull.h)
    }
    return ok;
}

bool SaveLoad_PortFormat(void)
{
    return Improvements_PortSaves() || Routes_Any() || Courses_Any()
           || ds.Game_BuildingCount > BUILDINGS_DOS;
}

bool SaveLoad_Transfer(bool save)
{
    int16_t slot = ds.SaveLoad_SelectedSlot;
    if (!save && (!*slot_entry(slot) || slot_format[slot] == SLOT_NEWER))
        return false;
    bool port = save ? SaveLoad_PortFormat() : slot_format[slot] == SLOT_PORT;
    SDL_IOStream *f = open_slot(slot, port, save);
    if (!f)
        return false;
    bool ok = transfer(f, slot_entry(slot) + 1, save, port);
    ok = SDL_CloseIO(f) && ok;
    if (ok && save) {
        // A slot has one file: the other format's goes.
        char other[1024];
        if (slot_path(other, sizeof other, slot, !port))
            SDL_RemovePath(other);
        slot_format[slot] = port ? SLOT_PORT : SLOT_DOS;
    }
    return ok;
}

bool SaveLoad_TransferFile(const char *path, uint8_t name[0x14], bool save)
{
    SDL_IOStream *f = SDL_IOFromFile(path, save ? "wb" : "rb");
    if (!f)
        return false;
    bool ok = transfer(f, name, save, false);
    return SDL_CloseIO(f) && ok;
}

void *SaveLoad_SaveToMemory(const uint8_t name[0x14], size_t *size)
{
    SDL_IOStream *f = SDL_IOFromDynamicMem();
    if (!f)
        return nullptr;
    uint8_t header[0x14];
    memcpy(header, name, sizeof header);
    void *data = nullptr;
    *size = 0;
    if (transfer(f, header, true, true)) {
        *size = (size_t)SDL_GetIOSize(f);
        // The stream's memory becomes the caller's.
        SDL_PropertiesID props = SDL_GetIOProperties(f);
        data = SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr);
        SDL_SetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr);
    }
    SDL_CloseIO(f);
    return data;
}

bool SaveLoad_WriteAutosave(const void *data, size_t size)
{
    char path[1024];
    return slot_path(path, sizeof path, AUTOSAVE_SLOT, true) && SDL_SaveFile(path, data, size);
}

static bool chapter_path(char *path, size_t size, int number)
{
    const char *dir = player_dir();
    if (dir)
        SDL_snprintf(path, size, "%sreunion.ch%d", dir, number);
    return dir != nullptr;
}

bool SaveLoad_WriteChapter(int number, const void *data, size_t size)
{
    char path[1024];
    return chapter_path(path, sizeof path, number) && SDL_SaveFile(path, data, size);
}

void *SaveLoad_ReadChapter(int number, size_t *size)
{
    char path[1024];
    return chapter_path(path, sizeof path, number) ? SDL_LoadFile(path, size) : nullptr;
}

bool SaveLoad_LoadFromMemory(const void *data, size_t size)
{
    SDL_IOStream *f = SDL_IOFromConstMem(data, size);
    if (!f)
        return false;
    uint8_t name[0x14];
    bool ok = transfer(f, name, false, true);
    return SDL_CloseIO(f) && ok;
}

// 1a3e:029c
void SaveLoad_SaveLoadGame(bool save)
{
    if (!save && !*slot_entry(ds.SaveLoad_SelectedSlot))
        return;
    if (!SaveLoad_Transfer(save))
        return; // original: run-time error 100
    if (!save)
        Autosave_Reset();  // port improvement (game/autosave.h)
    Gfx_DrawGameDate();
    Gfx_DrawCredits();
}

// 1a3e:0b93
void SaveLoad_SaveGame(void)
{
    SaveLoad_SaveLoadGame(true);
}

// 1a3e:0b9d
void SaveLoad_LoadGame(void)
{
    SaveLoad_SaveLoadGame(false);
}

// 1a3e:0bb1
void SaveLoad_LoadInit(void)
{
    size_t size;
    uint8_t *d = fs_load("SAVE\\INIT", &size);
    if (!d || size < 2 + 14000) {
        SDL_free(d); // original: run-time error 100/2
        return;
    }
    memcpy(&ds.Game_BuildingCount, d, 2);
    memcpy(ds.Game_Buildings, d + 2, 14000);
    SDL_free(d);
}

// 1a3e:0c40
void SaveLoad_ReadSlotNames(void)
{
    // Allocated afresh on every call, as in the original (0x108 bytes, 12
    // slots; one more for the autosave's row).
    ds.SaveLoad_SlotTable = game_alloc((size_t)AUTOSAVE_SLOT * SLOT_SIZE);
    for (int16_t n = 1; n <= slot_rows(); n++) {
        uint8_t *e = slot_entry(n);
        // Port addition: a save in the port's format, else the DOS one.
        slot_format[n] = SLOT_DOS;
        SDL_IOStream *f = open_slot(n, true, false);
        if (f) {
            uint8_t magic[sizeof PORT_MAGIC];
            uint16_t version = 0;
            if (block(f, magic, sizeof magic, false) && memcmp(magic, PORT_MAGIC, sizeof magic) == 0
                && word(f, &version, false)) {
                slot_format[n] = version > PORT_VERSION ? SLOT_NEWER : SLOT_PORT;
            } else {
                SDL_CloseIO(f);
                f = nullptr;
            }
        }
        if (!f)
            f = open_slot(n, false, false);
        e[0] = f != nullptr;
        if (!f) {
            // The autosave's row before there is one: its name, dashed.
            char empty[21] = {};
            SDL_strlcpy(empty, Lang_Text("Empty---------------"), sizeof empty);
            if (n == AUTOSAVE_SLOT) {
                size_t len = SDL_min(SDL_strlcpy(empty, Lang_Text("Autosave"), sizeof empty), 20);
                memset(empty + len, '-', 20 - len);
            }
            e[1] = 0x14;
            memcpy(e + 2, empty, 20);
        } else {
            if (SDL_ReadIO(f, e + 1, 0x14) != 0x14)
                memset(e + 1, 0, 0x14); // original: I/O error 100
            SDL_CloseIO(f);
        }
    }
    ds.SaveLoad_SelectedSlot = 1;
}

// --- Disk screen ---------------------------------------------------------------

static uint8_t *screen_at(uint16_t off)
{
    return gfx_screen() + off;
}

// 1a3e:0d39
static void DrawSlotNames(void)
{
    for (int16_t n = 1; n <= slot_rows(); n++) {
        char name[256];
        pstr_get(name, sizeof name, slot_entry(n) + 1);
        if (n == ds.SaveLoad_SelectedSlot)
            Gfx_DrawTextB3(name, 0x10, slot_y(n), 0x13);
        else
            Gfx_DrawTextB0(name, 0x10, slot_y(n), 0x13);
    }
}

// 1a3e:0da2: animation frame 'frame' of disk.ani to the screen.
static void DrawDiskFrame(int16_t frame)
{
    Anim_DrawAnimKeyed((uint16_t)(frame + 1), ds.SaveLoad_BufFrame);
    Mouse_HideCursor();
    Blit_CopyRectStrided(ds.SaveLoad_BufFrame, screen_at(0xBC26), 100, 0x31, 100, 0x140);
    Mouse_ShowCursor();
}

// 1a3e:0de6: the sliding handle.
static void DrawKnob(int16_t step)
{
    int16_t frame = step / 5;
    int16_t y = (int16_t)(step * -5 + 0x98);
    if (frame > 3)
        frame = 3;
    if (y < 0x31)
        y = 0x31;
    Blit_BlitTransparent(ds.SaveLoad_BufButtons + frame * 0x4F + 0x141,
                         screen_at((uint16_t)(y * 0x140 + 0xB0)), 0x4E, 0x12, 0x40);
}

// 1a3e:0e64
static void RestoreKnobBackground(int16_t step)
{
    int16_t y = (int16_t)(step * -5 + 0x98);
    if (y < 0x31)
        y = 0x31;
    Blit_CopyRect(ds.SaveLoad_BufBack + (y - 0x31) * 0x140 + 0xB0,
                  screen_at((uint16_t)(y * 0x140 + 0xB0)), 0x4E, 0x12);
}

// 1a3e:11ea: button idx (1..6) from the "on" (diskbr) or "off" (disk) picture.
static void DrawOptionButton(int16_t idx, bool on)
{
    int16_t x = ds.SaveLoad_OptionX[idx - 1], y = ds.SaveLoad_OptionY[idx - 1];
    int16_t w = ds.SaveLoad_OptionW[idx - 1], h = ds.SaveLoad_OptionH[idx - 1];
    uint8_t *dest = screen_at((uint16_t)((y + 0x31) * 0x140 + x));
    if (on)
        Blit_CopyRect(ds.SaveLoad_BufButtons + (y - 0x27) * 0x140 + x - 0x89, dest, w, h);
    else
        Blit_CopyRect(ds.SaveLoad_BufBack + y * 0x140 + x, dest, w, h);
}

// 1a3e:12d3
static void DrawOptionButtons(void)
{
    int16_t backend = ds.Music_Backend, track = ds.Game_MusicTrack;
    DrawOptionButton(1, backend >= 1 && track >= 1);
    DrawOptionButton(2, backend >= 1 && track == 0);
    DrawOptionButton(3, ds.Game_SoundFx == 2);
    DrawOptionButton(4, backend > 0);
    DrawOptionButton(5, backend >= 1 && track == 1);
    DrawOptionButton(6, backend >= 1 && track == 2);
}

// 1a3e:1366
static void DrawPressedButton(int16_t idx, bool pressed)
{
    int16_t x = ds.SaveLoad_ButtonX[idx - 1], y = ds.SaveLoad_ButtonY[idx - 1];
    int16_t w = ds.SaveLoad_ButtonW[idx - 1], h = ds.SaveLoad_ButtonH[idx - 1];
    uint8_t *dest = screen_at((uint16_t)(x + 0x110 + (y + 0x9A) * 0x140));
    if (pressed)
        Blit_CopyRect(ds.SaveLoad_BufButtons + (y + 0x15) * 0x140 + x, dest, w, h);
    else
        Blit_CopyRect(ds.SaveLoad_BufBack + (y + 0x69) * 0x140 + x + 0x110, dest, w, h);
}

// 1a3e:146e
void SaveLoad_PressButton(int16_t which)
{
    for (int16_t i = 1; i <= 4; i++)
        DrawPressedButton(i, which == i);
}

// 1a3e:113b
static void DiskScreenOpenAnim(void)
{
    for (int16_t i = 0; i <= 0x15; i++) {
        DrawDiskFrame(i);
        Gfx_WaitFrames(3);
    }
    for (int16_t i = 0; i <= 0x15; i++) {
        DrawDiskFrame(0x16);
        DrawKnob(i);
        Gfx_WaitFrames(2);
        RestoreKnobBackground(i);
        DrawOptionButtons();
    }
    Gfx_WaitFrames(10);
}

// 1a3e:1197
static void DiskScreenCloseAnim(void)
{
    for (int16_t i = 0x15; i >= 0; i--) {
        DrawDiskFrame(0x16);
        DrawKnob(i);
        Gfx_WaitFrames(2);
        RestoreKnobBackground(i);
        DrawOptionButtons();
    }
    for (int16_t i = 0x15; i >= 0; i--) {
        DrawDiskFrame(i);
        Gfx_WaitFrames(3);
    }
}

// 1a3e:0ee5
static void DiskScreenInit(void)
{
    ds.Anim_Record = game_alloc(sizeof(TAnimRecord));
    ds.Anim_Script = game_alloc(0x230);
    ds.SaveLoad_BufFrame = game_alloc(0x1324);
    ds.Anim_Record->Loaded = 0;
    Anim_LoadMainAnim(0x11);
    ds.SaveLoad_BufBack = game_alloc(0xBCC0);
    ds.SaveLoad_BufButtons = game_alloc(0x5140);
    uint8_t *pal = Gfx_PalettePtr();
    Gfx_LoadPic("grafika\\disk", ds.SaveLoad_BufBack, 1, 0x97, 0,
                0, 0x140, ds.Game_StartChoice != 2, pal, 0, 0xB0, 0x40, 0, 0xBE);
    Gfx_LoadPic("grafika\\diskbr", ds.SaveLoad_BufButtons, 1, 0x41,
                0, 0, 0x140, false, pal, 0, 0xB0, 0x40, 0, 0xBE);
    Blit_CopyRect(ds.SaveLoad_BufBack, screen_at(0x3D40), 0x140, 0x97);
    DrawDiskFrame(ds.Game_MusicTrack == 0 ? 0x16 : 0);
    DrawOptionButtons();
    DrawSlotNames();
    Gfx_FadeIn(0x40, 0xFE, pal);
    // StartChoice 2 (load from the start menu): the first showing, palette not faded.
    if (ds.Game_StartChoice == 2)
        ds.Game_StartChoice = 0;
}

// 1a3e:103b
static void SetupDiskHotspots(void)
{
    ds.Mouse_HotspotCount = 5;
    Mouse_SetHotspot(1, 0x111, 0x9B, 0x10, 0x0D, Lang_Text("Music 1"), 1, 0);
    Mouse_SetHotspot(2, 0x122, 0x9B, 0x10, 0x0D, Lang_Text("Music 2"), 1, 0);
    Mouse_SetHotspot(3, 0x111, 0xA9, 0x22, 0x0D, Lang_Text("Stop music"), 1, 0);
    Mouse_SetHotspot(4, 0x111, 0xB7, 0x22, 0x0D, Lang_Text("Effects on/off"), 1, 0);
    Mouse_SetHotspot(5, 0x0B, slot_y(1), 0x82, (int16_t)(slot_rows() * 9), Lang_Text("Select slot"), 0, 0);
}

// 1a3e:0008
void SaveLoad_DiskScreen(void)
{
    if (ds.Game_ScreenEntered) {
        GfxPath_SetToolbarAndShow(ds.Game_StartChoice == 2 ? 0x26 : 0x0C);
        SaveLoad_ReadSlotNames();
        DiskScreenInit();
        SetupDiskHotspots();
    }
    if (ds.Game_MenuCommand == 0x2F && slot_format[ds.SaveLoad_SelectedSlot] == SLOT_NEWER
        && *slot_entry(ds.SaveLoad_SelectedSlot) != 0) {
        // Port addition: listed, but not loaded.
        Message_ShowMessageNoLog(Lang_Text(" This save is from a newer version of the game! "));
    } else if (ds.Game_MenuCommand == 0x2F && *slot_entry(ds.SaveLoad_SelectedSlot) != 0) {
        SaveLoad_LoadGame();
        ds.Game_ScreenSwitch = true;
        ds.Game_CurrentScreen = 1;
        ds.GfxPath_PageFlagB = 1;
    }
    if (ds.Game_MenuCommand == 0x30 && ds.SaveLoad_SelectedSlot == AUTOSAVE_SLOT) {
        // Port improvement (game/autosave.h): the autosave's row only loads.
        Message_ShowMessageNoLog(Lang_Text(" The autosave can only be loaded! "));
    } else if (ds.Game_MenuCommand == 0x30) {
        int16_t sel = ds.SaveLoad_SelectedSlot;
        uint8_t *name = slot_entry(sel) + 1;
        if (*slot_entry(sel) == 0) {
            // "Save <n>" for an empty slot, truncated to 20 characters.
            char tmp[32];
            int len = SDL_snprintf(tmp, sizeof tmp, "Save %d", sel);
            name[0] = (uint8_t)len;
            memcpy(name + 1, tmp, (size_t)len);
        }
        TextFile_InputLine(name, 0x10, slot_y(sel), 0x13, true);
        if (ds.TextFile_InputEscaped == 0)
            SaveLoad_SaveGame();
        ds.Game_ScreenSwitch = true;
        ds.Game_CurrentScreen = 1;
        ds.GfxPath_PageFlagB = 1;
    }
    if (ds.Game_MenuCommand == CMD_LOAD_CHAPTER && Chapters_Choose()) {  // port improvement
        Autosave_Reset();
        Gfx_DrawGameDate();
        Gfx_DrawCredits();
        ds.Game_ScreenSwitch = true;
        ds.Game_CurrentScreen = 1;
        ds.GfxPath_PageFlagB = 1;
    }
    if (ds.Game_MenuCommand == 0x49)
        Gfx_FatalExit();
    if ((uint16_t)ds.Game_HotspotHit > 0x14 && (uint16_t)ds.Game_HotspotHit < 0x19) {
        Sound_PlayButtonSfx("x");
        SaveLoad_PressButton((int16_t)(ds.Game_HotspotHit - 0x14));
        Gfx_WaitFrames(0x14);
        SaveLoad_PressButton(0);
    }
    int16_t hit = ds.Game_HotspotHit;
    if (hit == 0x15 && ds.Music_Backend > 0 && ds.Game_MusicTrack != 1) {
        if (ds.Game_MusicTrack > 0)
            DiskScreenOpenAnim();
        DiskScreenCloseAnim();
        ds.Game_MusicTrack = 1;
        Music_ApplyMusicTrack();
        DrawOptionButtons();
    }
    if (hit == 0x16 && ds.Music_Backend > 0 && ds.Game_MusicTrack != 2) {
        if (ds.Game_MusicTrack > 0)
            DiskScreenOpenAnim();
        DiskScreenCloseAnim();
        ds.Game_MusicTrack = 2;
        Music_ApplyMusicTrack();
        DrawOptionButtons();
    }
    if (hit == 0x17 && ds.Music_Backend > 0 && ds.Game_MusicTrack != 0) {
        DiskScreenOpenAnim();
        ds.Game_MusicTrack = 0;
        Music_ApplyMusicTrack();
        DrawOptionButtons();
    }
    if (hit == 0x18 && ds.Sound_Enabled != 0 && ds.Game_SoundFx > 0) {
        ds.Game_SoundFx = (int16_t)(3 - ds.Game_SoundFx);
        DrawOptionButtons();
    }
    if (hit == 0x19) {
        int16_t slot = (int16_t)((ds.Mouse_ClickY - slot_y(1)) / 9 + 1);
        if (slot < 1)
            slot = 1;
        if (slot > slot_rows())
            slot = slot_rows();
        if (ds.SaveLoad_SelectedSlot != slot) {
            ds.SaveLoad_SelectedSlot = slot;
            DrawSlotNames();
        }
    }
}

void SaveLoad_SlotArea(int16_t *y, int16_t *rows)
{
    *y = slot_y(1);
    *rows = slot_rows();
}

// 1a3e:14b5
void SaveLoad_Init(void)
{
}
