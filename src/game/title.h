// Unit Title (321d): the start-up menu ("options" picture), the hero choice,
// the charset/cursor setup and the main-menu palette.
//
// The Ghidra decompile of the first two routines is cut short (it shows
// dead-end loops); the ports follow the disassembly.
#pragma once

#include <stdint.h>

// Port addition (--quick-start, main.c): the next game starts without the
// start menu and the choice of the hero, which is random. `save` is
// nullptr for a new game, a slot's number, "chapter1" to
// "chapter5" (game/chapters.h), or the path of a DOS save file;
// it stays the caller's.
void Title_SetQuickStart(bool on, const char *save);
// Game_Main, once the game is set up: loads the save. False if there is none
// to load or it can't be read (the new game goes on). Ends the quick start:
// a restart shows the menu.
bool Title_QuickLoad(void);

// 321d:000d (HeroSelect): with the
// "choise" picture up, waits for a click; the left half picks hero 2, the
// right half hero 1. Plays the select jingles and fades to the hero picture.
void Title_HeroSelect(void);
// 321d:0155: shows grafika\options and waits for a click on one of its three
// buttons; DS:5DAA becomes 1 (new game), 2 (load) or 3 (quit).
void Title_StartMenu(void);
// 321d:026f
void Title_InitTitleAndMainMenu(void);
// 321d:0866
void Title_SetMainMenuPalette(void);
