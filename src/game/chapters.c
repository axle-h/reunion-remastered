#include "game/chapters.h"

#include <SDL3/SDL.h>

#include "game/dseg.h"
#include "game/hints.h"
#include "game/improvements.h"
#include "game/objectives.h"
#include "game/saveload.h"
#include "platform/fs.h"

static int current;    // the chapter the game is in; 0: not looked at yet
static int32_t looked;  // the hour it was looked at

void Chapters_Reset(void)
{
    current = 0;
    looked = -1;
}

void Chapters_Frame(void)
{
    if (!improvements.chapter_saves || !ds.Game_ClockRunning)
        return;
    // The story moves by the hour, in talks and in battles.
    int32_t hour = ((ds.Game_Year * 12 + ds.Game_Month) * 30 + ds.Game_Day) * 24 + ds.Game_Hour;
    static int16_t screen;
    if (hour == looked && screen == ds.Game_CurrentScreen)
        return;
    looked = hour;
    screen = ds.Game_CurrentScreen;
    int number = Objectives_Chapter();
    bool starts = current == 0 ? ds.Game_Year == 2927 && ds.Game_Month == 8 && ds.Game_Day == 13
                               : number > current;
    current = number;
    if (!starts)
        return;
    char text[32];
    SDL_snprintf(text, sizeof text, "Chapter %d %d-%d", number, ds.Game_Year, ds.Game_Month);
    uint8_t name[0x14] = {};
    size_t len = SDL_min(SDL_strlen(text), sizeof name - 1), size;
    name[0] = (uint8_t)len;
    SDL_memcpy(name + 1, text, len);
    void *data = SaveLoad_SaveToMemory(name, &size);
    if (!data || !SaveLoad_WriteChapter(number, data, size))
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Chapter save: %s", SDL_GetError());
    SDL_free(data);
}

// The player's save of the chapter, else the game data's. SDL_free it.
static void *read_chapter(int number, size_t *size, bool *own)
{
    void *data = SaveLoad_ReadChapter(number, size);
    *own = data != nullptr;
    if (!data) {
        char path[32];
        SDL_snprintf(path, sizeof path, "SAVE\\CHAPTER.%d", number);
        data = fs_load(path, size);
    }
    return data;
}

bool Chapters_Load(int number)
{
    size_t size;
    bool own;
    void *data = number >= 1 && number <= CHAPTER_COUNT ? read_chapter(number, &size, &own) : nullptr;
    bool ok = data && SaveLoad_LoadFromMemory(data, size);
    SDL_free(data);
    if (ok)
        Hints_ShowChapter();
    return ok;
}

bool Chapters_Choose(void)
{
    HintsChoice list[CHAPTER_COUNT] = {};
    for (int i = 0; i < CHAPTER_COUNT; i++) {
        size_t size;
        bool own;
        void *data = read_chapter(i + 1, &size, &own);
        list[i].title = Objectives_ChapterName(i + 1);
        list[i].note = !data ? "not reached" : own ? "yours" : "ready-made";
        list[i].enabled = data != nullptr;
        SDL_free(data);
    }
    int choice = Hints_Choose("LOAD CHAPTER", list, CHAPTER_COUNT);
    return choice >= 0 && Chapters_Load(choice + 1);
}
