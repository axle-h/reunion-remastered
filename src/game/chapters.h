// Port improvement (improvements.chapter_saves): the game saved as each
// chapter of the story (game/objectives.h) starts, and LOAD CHAPTER on the
// disk screen's toolbar, before EXIT TO DOS, to go back to one.
//
// A chapter's file is save/reunion.ch<N> in the player's directory, in the
// port's format, from the last time the player came to it. For a chapter not
// reached yet, SAVE\CHAPTER.<N> of the game data is offered if it is there: a
// file of the same format, which the port doesn't come with
// (a copy of a reunion.ch<N> will do).
#pragma once

#include <stdint.h>

enum : int { CHAPTER_COUNT = 5 };

// A game was started or loaded.
void Chapters_Reset(void);
// Once per frame of the game's main loop: saves when a chapter begins.
void Chapters_Frame(void);
// LOAD CHAPTER: lets the player choose. True if a game was loaded.
bool Chapters_Choose(void);
// Loads chapter 1 to 5; false if there is no save of it.
bool Chapters_Load(int number);
