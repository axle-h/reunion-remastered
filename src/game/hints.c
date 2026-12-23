#include "game/hints.h"

#include <SDL3/SDL.h>

#include "game/dseg.h"
#include "game/gfx.h"
#include "game/improvements.h"
#include "game/objectives.h"
#include "game/options.h"
#include "platform/autopilot.h"
#include "platform/config.h"
#include "platform/input.h"
#include "platform/menu.h"
#include "platform/timing.h"
#include "platform/video.h"

// Everything is laid out in the game's own 320x200 pixels, with its font and
// the frame of its status line.
enum : int {
    CHAR = 6,
    LINE = 9,
    MENU_BOTTOM = 48,     // under the toolbar and the status line
    BAR_H = 15,           // the status line's frame
    BAR_Y = 33,           // where it is on the screen
    BAR_END = 12,         // the pillars at its ends
    FRAME = 3,
    PANEL_W = 196,
    COLS = 30,
    STEP_COLS = COLS - 2,  // after the box
    MARGIN = 8,
    PANEL_TOP = MENU_BOTTOM + BAR_H + 6,  // the drawer's first line
    TIMER_H = 13,
    SHOWN = 6,            // steps in the list
    TIMERS_SHOWN = 2,
    HANDLE_W = 9,
    HANDLE_H = 31,
    HANDLE_Y = 140,       // below the build menu of the planet screen
    EDGE = 5,             // a swipe starts this close to the edge
    SWIPE = 8,            // a shorter move is a click
    SLIDE_MS = 220,       // the whole way
    WINDOW_W = 296,
    WINDOW_COLS = (WINDOW_W - 2 * MARGIN) / CHAR,
    REFRESH_MS = 250,
    WINDOW_MIN_MS = 500,  // a click meant for the game doesn't close it
    NEW_GAME_HOURS = 48,  // a jump in the date: another game was loaded
};
enum : int { TITLE_COLS = 26 };  // in the drawer's title bar, before its arrow
enum : int { SCREEN_COMMAND = 1, SCREEN_SURFACE = 20, SCREEN_NONE = 0 };

typedef struct Color {
    uint8_t r, g, b;
} Color;
// The colours of the game's text, and a few beside them.
static const Color BLUE = {60, 138, 227}, YELLOW = {200, 186, 0}, RED = {231, 69, 24},
                   TEAL = {158, 207, 207}, GREEN = {72, 178, 96}, WHITE = {243, 243, 243},
                   GREY = {104, 118, 130}, TRACK = {24, 56, 60}, BLACK = {0, 0, 0};

static Objectives now;
static bool have_now;
static int32_t now_hours;
static uint64_t computed_ms, clock_ms;
static int16_t screen;        // the one the drawer was last seen on
static bool out;              // pulled out, or on its way
static bool centre_out;       // on the command centre, as the player left it
static float shown;           // how much of it is, 0 to 1
static uint64_t slid_ms;      // when `shown` last moved
static struct {
    bool on, moved;
    bool handle;    // the press was on the handle
    float x, from;  // where the press was, and `shown` then
} drag;
static char hint_for[40];     // the step whose hint the player has opened
static bool window_pending;   // a new chapter's window
static uint64_t window_ms;
static bool show_chapter;     // of the game just loaded

// The side column (platform/video.h), in pixels as high as the picture's.
enum : int {
    SIDE_W = 117,
    SIDE_MARGIN = 5,
    SIDE_RIGHT = SIDE_W - 7,
    SIDE_COLS = 17,
    STEP_COLS_SIDE = SIDE_COLS - 2,
    NOTE_MS = 2 * 60 * 1000,
};
static bool side_out = true;
static int side_title_end, side_hint, side_hint_end;  // lines: the title's, the hint's with its step
static uint64_t side_since;

static int32_t game_hours(void)
{
    return ((ds.Game_Year * 12 + ds.Game_Month) * 30 + ds.Game_Day) * 24 + ds.Game_Hour;
}

static bool screen_allowed(void)
{
    if (ds.Game_ScreenSwitch)
        return false;
    switch (ds.Game_CurrentScreen) {
    case 1: case 2: case 3: case 4: case 5: case 7: case 8: case 11: case 13: case 16: case 17:
    case 18: case 20: case 21: case 22: case 23: case 24: case 28: case 37: case 39:
        return true;
    default:
        return false;
    }
}

static bool visible(void)
{
    return improvements.objectives && Options_GameRunning() && screen_allowed() && have_now
           && now.current >= 0;
}

static const Subchapter *current(void) { return &now.subs[now.current]; }

static void compute(uint64_t ms)
{
    static Objectives before;
    before = now;
    int32_t hours = game_hours();
    bool same_game = have_now && hours >= now_hours && hours - now_hours <= NEW_GAME_HOURS;
    Objectives_Compute(&now);
    if (!improvements.objective_timers)
        now.timer_count = 0;
    // The game starts on this day; a loaded one is in the middle of a chapter.
    bool begins = !have_now && ds.Game_Year == 2927 && ds.Game_Month == 8 && ds.Game_Day == 13;
    if (begins || show_chapter || (same_game && now.number > before.number)) {
        window_pending = improvements.chapter_windows;
        show_chapter = false;
    } else if (!same_game) {
        window_pending = false;
    }
    now_hours = hours;
    have_now = true;
    computed_ms = ms;
}

void Hints_Update(uint64_t ms)
{
    clock_ms = ms;
    vid_set_side(side_out && improvements.objectives && Options_GameRunning() && have_now
                 && now.current >= 0 && vid_mode() == VID_MODE_13H);
    if (!(improvements.objectives || improvements.chapter_windows) || !Options_GameRunning()
        || !screen_allowed())
        return;
    if (ds.Game_CurrentScreen != screen) {
        screen = ds.Game_CurrentScreen;
        out = screen == SCREEN_COMMAND && centre_out;
        shown = out;
        drag.on = false;
    }
    // Slides to its place.
    if (!drag.on) {
        float step = (float)(ms - slid_ms) / SLIDE_MS;
        shown = out ? SDL_min(shown + step, 1) : SDL_max(shown - step, 0);
    }
    slid_ms = ms;
    if (!have_now || ms - computed_ms >= REFRESH_MS || ms < computed_ms)
        compute(ms);
}

void Hints_ShowChapter(void)
{
    show_chapter = improvements.chapter_windows;
    have_now = false;
}

static void pull(bool to);

bool Hints_WindowPending(void)
{
    return window_pending && improvements.chapter_windows && have_now && Options_GameRunning()
           && screen_allowed();
}

void Hints_CloseWindow(void)
{
    if (window_pending)
        pull(true);  // on to the first step
    window_pending = false;
}

// "7/20", "35%", or nothing for what is done at once.
static void progress(const ObjectiveStep *g, char *buf, size_t size)
{
    buf[0] = '\0';
    if (g->percent)
        SDL_snprintf(buf, size, "%d%%", g->have);
    else if (g->need > 1 || SDL_strncmp(g->text, "Build ", 6) == 0)
        SDL_snprintf(buf, size, "%d/%d", g->have, g->need);
}

static void time_left(const ObjectiveTimer *t, char *buf, size_t size)
{
    SDL_snprintf(buf, size, "%dd %02dh", t->hours / 24, t->hours % 24);
}

// The next line of s, at most `cols` characters, broken at a space.
static const char *next_line(const char *s, char *line, size_t cols)
{
    size_t n = SDL_strlen(s);
    if (n > cols) {
        n = cols;
        while (n > 0 && s[n] != ' ')
            n--;
        if (n == 0)
            n = cols;
    }
    SDL_memcpy(line, s, n);
    line[n] = '\0';
    s += n;
    while (*s == ' ')
        s++;
    return s;
}

static int lines(const char *s, size_t cols)
{
    char line[COLS + WINDOW_COLS];
    int n = 0;
    for (; *s; n++)
        s = next_line(s, line, cols);
    return n;
}

// The steps shown: all, or SHOWN of them around the one to do.
static int first_shown(void)
{
    const Subchapter *s = current();
    return SDL_clamp(Objectives_FirstOpen(s) - 1, 0, SDL_max(s->count - SHOWN, 0));
}

static int timers_shown(void)
{
    return SDL_min(now.timer_count, TIMERS_SHOWN);
}

// Hints may give the story away (whom to hire): only the step to do has one,
// and it opens on a click.
static const ObjectiveStep *hinted(void)
{
    const Subchapter *s = current();
    int open = Objectives_FirstOpen(s);
    return open < s->count && s->steps[open].tip[0] ? &s->steps[open] : nullptr;
}

static bool hint_open(void)
{
    return hinted() && SDL_strcmp(hint_for, hinted()->text) == 0;
}

static int step_height(const ObjectiveStep *g)
{
    char buf[24];
    progress(g, buf, sizeof buf);
    size_t cols = STEP_COLS - (buf[0] ? SDL_strlen(buf) + 1 : 0);
    return lines(g->text, cols) * LINE + (!Objectives_StepDone(g) && buf[0] ? 2 : 0);
}

// Where the hint of the step to do is in the drawer, and its height.
static int hint_top(void)
{
    const Subchapter *s = current();
    int y = PANEL_TOP + timers_shown() * TIMER_H;
    for (int i = first_shown(); i <= Objectives_FirstOpen(s); i++)
        y += step_height(&s->steps[i]);
    return y;
}

static int hint_height(void)
{
    return (hint_open() ? lines(hinted()->tip, STEP_COLS) : 1) * LINE + 2;
}

// The drawer's left edge.
static int panel_x(void)
{
    // Fast at first, then slower; a finger moves it as it goes.
    float part = drag.on ? shown : 1 - (1 - shown) * (1 - shown);
    return (int)SDL_lroundf((part - 1) * PANEL_W);
}

// Put away, the drawer has been seen, and its note with it.
static void note_seen(void)
{
    if (config.objectives_note) {
        config.objectives_note = false;
        config_save();
    }
}

static void pull(bool to)
{
    if (out && !to)
        note_seen();
    out = to;
    if (screen == SCREEN_COMMAND)
        centre_out = to;
}

// In the column, or beside the picture where it would be.
static bool side_pointer(PointerPhase phase, float x, float y)
{
    static bool held;
    static float from;
    const bool over = x < 0 && vid_side_room() && improvements.objectives && have_now;
    if (phase == POINTER_HOVER)
        return over;
    if (phase == POINTER_PRESS) {
        held = over;
        from = x;
        return held;
    }
    if (!held)
        return false;
    if (phase == POINTER_RELEASE) {
        held = false;
        if (!vid_side()) {
            side_out = true;
        } else if (x - from < -3 * SWIPE || y < (float)side_title_end) {
            side_out = false;
            note_seen();
        } else if (hinted() && y >= (float)side_hint && y < (float)side_hint_end) {
            SDL_strlcpy(hint_for, hint_open() ? "" : hinted()->text, sizeof hint_for);
        }
    }
    return true;
}

bool Hints_Pointer(PointerPhase phase, float x, float y)
{
    y /= 1.2f;  // the picture's lines
    if (side_pointer(phase, x, y))
        return true;
    if (phase == POINTER_HOVER || vid_side_room())
        return false;
    if (phase == POINTER_PRESS) {
        if (!visible())
            return false;
        // A finger needs more than the handle's width. The surface map
        // scrolls at its edge.
        bool handle = x < HANDLE_W + 5 && y >= HANDLE_Y - 3 && y < HANDLE_Y + HANDLE_H + 3;
        bool edge = x < EDGE && y >= MENU_BOTTOM && screen != SCREEN_SURFACE;
        if (out ? x >= PANEL_W || y < MENU_BOTTOM : !handle && !edge)
            return false;
        drag.on = true;
        drag.moved = false;
        drag.handle = handle;
        drag.x = x;
        drag.from = shown;
        return true;
    }
    if (!drag.on)
        return true;  // the screen changed meanwhile
    float moved = x - drag.x;
    if (SDL_fabsf(moved) >= SWIPE)
        drag.moved = true;
    if (drag.moved)
        shown = SDL_clamp(drag.from + moved / PANEL_W, 0, 1);
    if (phase == POINTER_RELEASE) {
        drag.on = false;
        if (drag.moved)  // a short pull is enough
            pull(out ? moved > -PANEL_W / 5 : moved > PANEL_W / 6);
        else if (out ? y < MENU_BOTTOM + BAR_H + 3 : drag.handle)
            pull(!out);
        else if (out && hinted() && y >= hint_top() - step_height(hinted())  // the step too
                 && y < hint_top() + hint_height())
            SDL_strlcpy(hint_for, hint_open() ? "" : hinted()->text, sizeof hint_for);
    }
    return true;
}

static void upper(char *dst, const char *src, size_t size)
{
    SDL_strlcpy(dst, src, size);
    for (; *dst; dst++)
        *dst = (char)SDL_toupper(*dst);
}

// Until the drawer is first put away.
static void note_text(char *buf, size_t size)
{
    SDL_snprintf(buf, size, "To turn this off: port menu (%s), Improvements.", menu_opened_by());
}

// How far the player is, not what comes: "3.1 THE FIRST ATTACK DONE". Before
// a chapter's first one, the chapter behind.
static void title_text(char *buf, size_t size)
{
    const Subchapter *s = Objectives_Completed(&now);
    char name[40];
    if (!s && now.number == 1) {
        SDL_strlcpy(buf, "OBJECTIVES", size);
        return;
    }
    upper(name, s ? s->title : Objectives_ChapterName(now.number - 1), sizeof name);
    if (s)
        SDL_snprintf(buf, size, "%s %s", s->number, name);
    else
        SDL_snprintf(buf, size, "%d %s", now.number - 1, name);
    const char *const words[] = {" COMPLETED", " DONE"};  // the longer if it fits
    for (int i = 0; i < 2; i++)
        if (SDL_strlen(buf) + SDL_strlen(words[i]) <= TITLE_COLS) {
            SDL_strlcat(buf, words[i], size);
            return;
        }
}

const char *Hints_Describe(char *buf, int size)
{
    buf[0] = '\0';
    if (!visible())
        return buf;
    size_t cap = (size_t)size;
#define ADD(...) SDL_snprintf(buf + SDL_strlen(buf), cap - SDL_strlen(buf), __VA_ARGS__)
    if (window_pending)
        ADD("window: %d %s\n", now.number, now.chapter);
    const Subchapter *s = current();
    char title[48];
    title_text(title, sizeof title);
    ADD("%s%s\n", title, out ? "" : " (away)");
    char p[24];
    for (int i = 0; i < timers_shown(); i++) {
        time_left(&now.timers[i], p, sizeof p);
        ADD("! %s %s\n", now.timers[i].text, p);
    }
    for (int i = first_shown(); out && i < SDL_min(s->count, first_shown() + SHOWN); i++) {
        progress(&s->steps[i], p, sizeof p);
        ADD("[%c] %s%s%s\n", Objectives_StepDone(&s->steps[i]) ? 'x' : ' ', s->steps[i].text,
            p[0] ? " " : "", p);
        if (&s->steps[i] == hinted())
            ADD("%s\n", hint_open() ? hinted()->tip : "+ Hint");
    }
    if (out && config.objectives_note) {
        char note[80];
        note_text(note, sizeof note);
        ADD("%s\n", note);
    }
#undef ADD
    return buf;
}

// --- The canvas ----------------------------------------------------------------------

// Drawn over the frame like the frame itself is. Alpha 0: the game shows.
static uint32_t canvas[VID_HEIGHT][VID_WIDTH];
static uint8_t light;  // the picture's own brightness: the drawer fades with it

static uint8_t picture_light(void)
{
    int brightest = 0;
    for (int i = 0; i < 256; i++)
        for (int k = 0; k < 3; k++)
            brightest = SDL_max(brightest, vid_palette[i][k] & 63);
    return (uint8_t)(SDL_min(brightest, 60) * 255 / 60);
}

static void put(int x, int y, uint32_t argb)
{
    if (x >= 0 && x < VID_WIDTH && y >= 0 && y < VID_HEIGHT)
        canvas[y][x] = argb;
}

static uint32_t argb(Color c)
{
    return 0xFF000000u | (uint32_t)(c.r * light / 255) << 16 | (uint32_t)(c.g * light / 255) << 8
           | (uint32_t)(c.b * light / 255);
}

// The game's own pixel at (x, y), as the screen shows it.
static uint32_t of_screen(int x, int y)
{
    const uint8_t *c = vid_palette[vid_screen[y][x]];
    uint32_t v = 0xFF;
    for (int k = 0; k < 3; k++)
        v = v << 8 | (uint32_t)((c[k] & 63) * 255 / 63);
    return v;
}

static void fill(int x, int y, int w, int h, Color c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            put(i, j, argb(c));
}

// The game's font; a glyph's pixels are 0, 1 (the letter) and 2 (its shade).
static void text(int x, int y, const char *s, Color c)
{
    const Color shade = {(uint8_t)(c.r * 5 / 8), (uint8_t)(c.g * 3 / 4), (uint8_t)(c.b * 13 / 16)};
    for (; *s; s++, x += CHAR) {
        const uint8_t *g = ds.Gfx_Charset + gfx_glyph_offset(gfx_text_glyph((uint8_t)*s));
        for (int j = 0; *s != ' ' && j < 8; j++)
            for (int i = 0; i < CHAR; i++) {
                uint8_t v = g[j * 320 + i];
                if (v)
                    put(x + i, y + j, argb(v == 1 ? c : shade));
            }
    }
}

static void text_right(int x, int y, const char *s, Color c)
{
    text(x - (int)SDL_strlen(s) * CHAR, y, s, c);
}

static void text_centered(int x, int y, const char *s, Color c)
{
    text(x - (int)SDL_strlen(s) * CHAR / 2, y, s, c);
}

// Wrapped text; the y after it.
static int wrapped(int x, int y, const char *s, size_t cols, Color c)
{
    while (*s) {
        char line[WINDOW_COLS + 1];
        s = next_line(s, line, cols);
        text(x, y, line, c);
        y += LINE;
    }
    return y;
}

// The status line's frame, `w` wide, with a title.
static void title_bar(int x, int y, int w, const char *title)
{
    for (int j = 0; j < BAR_H; j++)
        for (int i = 0; i < w; i++) {
            int from = i < BAR_END ? i : i >= w - BAR_END ? VID_WIDTH - (w - i) : BAR_END + 8;
            bool inside = i >= BAR_END && i < w - BAR_END && j >= FRAME && j < BAR_H - FRAME;
            put(x + i, y + j, inside ? argb(BLACK) : of_screen(from, BAR_Y + j));
        }
    text(x + BAR_END + 4, y + 4, title, BLUE);
}

// A black box in a frame like the status line's.
static void box(int x, int y, int w, int h)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int in = SDL_min(SDL_min(i, w - 1 - i), SDL_min(j, h - 1 - j));
            bool low = in == j || in == i;  // lit from above
            int line = low ? in : BAR_H - 1 - in;
            put(x + i, y + j, in >= FRAME ? argb(BLACK) : of_screen(BAR_END + 8, BAR_Y + line));
        }
}

static void arrow(int x, int y, bool left, Color c)
{
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 2; k++) {
            int dx = left ? i + k : 4 - i - k;
            put(x + dx, y + 3 - i, argb(c));
            put(x + dx, y + 3 + i, argb(c));
        }
}

static void tick_mark(int x, int y, Color c)
{
    static const int8_t up[7] = {2, 1, 0, 1, 2, 3, 4};  // above the lowest point
    for (int i = 0; i < 7; i++) {
        put(x + i, y + 5 - up[i], argb(c));
        put(x + i, y + 6 - up[i], argb(c));
    }
}

// One texture for good; a new renderer (tests) has destroyed its last.
typedef struct Sheet {
    SDL_Texture *texture;
    SDL_Renderer *owner;
} Sheet;

static bool fill_sheet(Sheet *s, SDL_Renderer *r)
{
    if (!s->texture || s->owner != r) {
        s->owner = r;
        s->texture = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                       VID_WIDTH, VID_HEIGHT);
        SDL_SetTextureBlendMode(s->texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(s->texture, SDL_SCALEMODE_PIXELART);
    }
    return s->texture && SDL_UpdateTexture(s->texture, nullptr, canvas, sizeof canvas[0]);
}

static void present_canvas(SDL_Renderer *r, uint8_t dim)
{
    static Sheet sheet;
    int w, h;
    SDL_RendererLogicalPresentation lp;
    SDL_Rect view;
    const bool viewport = SDL_RenderViewportSet(r);
    SDL_GetRenderViewport(r, &view);
    SDL_GetRenderLogicalPresentation(r, &w, &h, &lp);
    vid_view_picture(VID_WIDTH);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    if (dim) {
        SDL_SetRenderDrawColor(r, 0, 0, 0, dim);
        SDL_RenderFillRect(r, nullptr);
    }
    if (fill_sheet(&sheet, r))
        SDL_RenderTexture(r, sheet.texture, nullptr, nullptr);
    SDL_SetRenderLogicalPresentation(r, w, h, lp);
    SDL_SetRenderViewport(r, viewport ? &view : nullptr);
}

static void present_side(SDL_Renderer *r, int w)
{
    static Sheet sheet;
    SDL_FRect to = vid_side_rect();
    const SDL_FRect from = {0, 0, (float)w, VID_HEIGHT};
    // Whole pixels for the letters if that leaves no gap.
    const float whole = SDL_floorf(to.w / (float)w) * (float)w;
    if (to.w - whole < to.w / 32)
        to.w = whole;
    vid_view_screen();
    if (fill_sheet(&sheet, r))
        SDL_RenderTexture(r, sheet.texture, &from, &to);
    vid_view_picture(vid_mode() == VID_MODE_12H ? VID12_WIDTH : VID_WIDTH);
}

// --- The drawer -----------------------------------------------------------------------

static bool is_late(const ObjectiveTimer *t)
{
    return t->hours * 5 < t->span;
}

// The time left: a bar that runs out, red and pulsing for the last fifth.
static int draw_timer(const ObjectiveTimer *t, int x, int y, int right)
{
    char buf[24];
    bool late = is_late(t);
    Color c = late ? RED : YELLOW;
    if (late && clock_ms / 400 % 2)
        c = (Color){160, 40, 16};
    // A clock.
    fill(x, y, 7, 7, c);
    fill(x + 1, y + 1, 5, 5, BLACK);
    fill(x + 3, y + 1, 1, 3, c);
    fill(x + 3, y + 3, 2, 1, c);
    text(x + 2 * CHAR, y, t->text, late ? RED : YELLOW);
    time_left(t, buf, sizeof buf);
    text_right(right, y, buf, c);
    fill(x, y + 9, right - x, 2, TRACK);
    fill(x, y + 9, SDL_max((right - x) * t->hours / t->span, 1), 2, c);
    return y + TIMER_H;
}

static int draw_step(const ObjectiveStep *g, bool first, int x, int y, int right)
{
    char buf[24];
    bool is_done = Objectives_StepDone(g);
    Color c = is_done ? GREY : first ? WHITE : BLUE;
    if (is_done) {
        tick_mark(x, y, GREEN);
    } else {
        fill(x, y, 7, 7, first ? YELLOW : BLUE);
        if (!first)
            fill(x + 1, y + 1, 5, 5, BLACK);
    }
    progress(g, buf, sizeof buf);
    size_t cols = STEP_COLS - (buf[0] ? SDL_strlen(buf) + 1 : 0);
    text_right(right, y, buf, is_done ? GREY : first ? YELLOW : BLUE);
    y = wrapped(x + 2 * CHAR, y, g->text, cols, c);
    if (!is_done && buf[0]) {
        int full = right - x - 2 * CHAR;
        fill(x + 2 * CHAR, y - 1, full, 1, TRACK);
        fill(x + 2 * CHAR, y - 1, (int)((int64_t)full * g->have / g->need), 1, YELLOW);
        y += 2;
    }
    return y;
}

// A button with a plus, or a minus and the hint.
static void draw_hint(int x, int y, size_t cols)
{
    fill(x, y, 7, 7, TEAL);
    fill(x + 1, y + 1, 5, 5, BLACK);
    fill(x + 2, y + 3, 3, 1, TEAL);
    if (!hint_open())
        fill(x + 3, y + 2, 1, 3, TEAL);
    wrapped(x + 2 * CHAR, y, hint_open() ? hinted()->tip : "Hint", cols, TEAL);
}

static void draw_panel(void)
{
    const Subchapter *s = current();
    const int open = Objectives_FirstOpen(s);
    const int left = panel_x(), x = left + MARGIN, right = left + PANEL_W - MARGIN;
    char title[48];
    title_text(title, sizeof title);
    title_bar(left, MENU_BOTTOM, PANEL_W, title);
    arrow(right - 14, MENU_BOTTOM + 4, true, BLUE);
    box(left, MENU_BOTTOM + BAR_H, PANEL_W, VID_HEIGHT - MENU_BOTTOM - BAR_H);

    int y = PANEL_TOP;
    int bottom = VID_HEIGHT - FRAME - LINE;
    if (config.objectives_note) {
        char note[80];
        note_text(note, sizeof note);
        bottom -= 2 * LINE + 3;
        fill(x, bottom + LINE, right - x, 1, TRACK);
        wrapped(x, bottom + LINE + 4, note, COLS, GREY);
    }
    for (int i = 0; i < timers_shown(); i++)
        y = draw_timer(&now.timers[i], x, y, right);
    int from = first_shown();
    for (int i = from; i < SDL_min(s->count, from + SHOWN) && y <= bottom; i++) {
        y = draw_step(&s->steps[i], i == open, x, y, right);
        if (i == open && hinted()) {
            draw_hint(x, hint_top(), STEP_COLS);
            y = hint_top() + hint_height();
        }
    }
}

// The drawer's handle at the edge, while it is put back.
static void draw_handle(void)
{
    bool late = timers_shown() && is_late(&now.timers[0]);
    box(-FRAME, HANDLE_Y, HANDLE_W + FRAME, HANDLE_H);
    arrow(0, HANDLE_Y + HANDLE_H / 2 - 4, false,
          !late ? YELLOW : clock_ms / 400 % 2 ? RED : (Color){160, 40, 16});
}

// Draws a step, or only measures it; the y after it.
static int side_step(const ObjectiveStep *g, bool first, int y, bool measure)
{
    enum : int { X = SIDE_MARGIN + 2 * CHAR, COLS_IN = SIDE_COLS - 2 };
    char buf[24];
    const bool is_done = Objectives_StepDone(g);
    const Color c = is_done ? GREY : first ? WHITE : BLUE;
    progress(g, buf, sizeof buf);
    if (is_done)
        buf[0] = '\0';
    const int rows = lines(g->text, COLS_IN);
    // The numbers go behind a short text, else under it.
    const bool beside = rows == 1 && (int)(SDL_strlen(g->text) + 1 + SDL_strlen(buf)) <= COLS_IN;
    const int text_end = y + rows * LINE, end = text_end + (buf[0] ? (beside ? 0 : LINE) + 3 : 0) + 2;
    if (measure)
        return end;
    if (is_done) {
        tick_mark(SIDE_MARGIN, y, GREEN);
    } else {
        fill(SIDE_MARGIN, y, 7, 7, first ? YELLOW : BLUE);
        if (!first)
            fill(SIDE_MARGIN + 1, y + 1, 5, 5, BLACK);
    }
    wrapped(X, y, g->text, COLS_IN, c);
    if (buf[0]) {
        const int full = SIDE_RIGHT - X;
        text_right(SIDE_RIGHT, end - 5 - LINE, buf, first ? YELLOW : BLUE);
        fill(X, end - 5, full, 1, TRACK);
        fill(X, end - 5, (int)((int64_t)full * SDL_min(g->have, g->need) / g->need), 1, YELLOW);
    }
    return end;
}

static int side_hint_height(void)
{
    return (hint_open() ? lines(hinted()->tip, STEP_COLS_SIDE) : 1) * LINE + 3;
}

static void draw_side(SDL_Renderer *r)
{
    const Subchapter *s = current();
    const int open = Objectives_FirstOpen(s);
    char buf[80];
    light = 255;
    SDL_memset(canvas, 0, sizeof canvas);
    fill(0, 0, SIDE_W, VID_HEIGHT, BLACK);
    fill(SIDE_W - 3, 0, 1, VID_HEIGHT, TRACK);
    fill(SIDE_W - 2, 0, 1, VID_HEIGHT, (Color){96, 150, 150});
    fill(SIDE_W - 1, 0, 1, VID_HEIGHT, TRACK);

    title_text(buf, sizeof buf);
    int y = wrapped(SIDE_MARGIN, 5, buf, SIDE_COLS - 1, TEAL) + 1;
    arrow(SIDE_RIGHT - 5, 5, true, BLUE);
    side_title_end = y;
    fill(SIDE_MARGIN, y, SIDE_RIGHT - SIDE_MARGIN, 1, TRACK);
    y += 5;
    for (int i = 0; i < timers_shown(); i++) {
        const ObjectiveTimer *t = &now.timers[i];
        const Color c = !is_late(t) ? YELLOW : clock_ms / 400 % 2 ? RED : (Color){160, 40, 16};
        y = wrapped(SIDE_MARGIN, y, t->text, SIDE_COLS, c);
        time_left(t, buf, sizeof buf);
        text_right(SIDE_RIGHT, y, buf, c);
        y += LINE;
        const int full = SIDE_RIGHT - SIDE_MARGIN;
        fill(SIDE_MARGIN, y, full, 2, TRACK);
        fill(SIDE_MARGIN, y, SDL_clamp(full * t->hours / t->span, 1, full), 2, c);
        y += 6;
    }

    int bottom = VID_HEIGHT - 3;
    if (config.objectives_note) {
        if (!side_since)
            side_since = clock_ms;
        note_text(buf, sizeof buf);
        bottom -= lines(buf, SIDE_COLS) * LINE + 4;
        fill(SIDE_MARGIN, bottom, SIDE_RIGHT - SIDE_MARGIN, 1, TRACK);
        wrapped(SIDE_MARGIN, bottom + 4, buf, SIDE_COLS, GREY);
        if (clock_ms - side_since > NOTE_MS)
            note_seen();
    }
    // If not all fits, what is done goes first.
    int height = hinted() ? side_hint_height() : 0, from = 0;
    for (int i = 0; i < s->count; i++)
        height += side_step(&s->steps[i], false, 0, true);
    for (; from < open && y + height > bottom; from++)
        height -= side_step(&s->steps[from], false, 0, true);
    side_hint = side_hint_end = 0;
    for (int i = from; i < s->count && side_step(&s->steps[i], false, y, true) <= bottom + 2; i++) {
        const int top = y;
        y = side_step(&s->steps[i], i == open, y, false);
        if (i == open && hinted()) {
            draw_hint(SIDE_MARGIN, y, STEP_COLS_SIDE);
            y += side_hint_height();
            side_hint = top;
            side_hint_end = y;
        }
    }
    present_side(r, SIDE_W);
}

// Put away: its handle at the window's edge.
static void draw_side_handle(SDL_Renderer *r)
{
    light = 255;
    SDL_memset(canvas, 0, sizeof canvas);
    fill(0, HANDLE_Y, 11, HANDLE_H, TRACK);
    fill(0, HANDLE_Y + 1, 10, HANDLE_H - 2, BLACK);
    arrow(2, HANDLE_Y + HANDLE_H / 2 - 4, false, YELLOW);
    present_side(r, SIDE_W);
}

static void draw(SDL_Renderer *r)
{
    Hints_Update(SDL_GetTicks());
    if (vid_side_room() && improvements.objectives) {
        if (!Options_GameRunning() || !have_now || now.current < 0 || vid_mode() != VID_MODE_13H)
            return;
        if (vid_side())
            draw_side(r);
        else if (!side_out)
            draw_side_handle(r);
        return;
    }
    if (vid_mode() != VID_MODE_13H || !visible())
        return;
    light = picture_light();
    if (light == 0)
        return;
    SDL_memset(canvas, 0, sizeof canvas);
    if (shown > 0)
        draw_panel();
    else
        draw_handle();
    present_canvas(r, 0);
}

// --- The window of a new chapter -----------------------------------------------------

static void draw_window(SDL_Renderer *r)
{
    SDL_memset(canvas, 0, sizeof canvas);
    light = 255;
    // The subchapters done and the one to do: what comes is not given away.
    const Subchapter *listed[OBJECTIVES_SUBS];
    int n = 0;
    for (int i = 0; i <= now.current; i++)
        if (i == now.current || Objectives_FirstOpen(&now.subs[i]) == now.subs[i].count)
            listed[n++] = &now.subs[i];
    const int rows = (n + 1) / 2;
    const int h = BAR_H + 6 + (lines(now.recap, WINDOW_COLS) + lines(now.intro, WINDOW_COLS)) * LINE
                  + 2 * LINE + 8 + now.timer_count * TIMER_H + rows * LINE + 20;
    const int left = (VID_WIDTH - WINDOW_W) / 2, x = left + MARGIN, right = left + WINDOW_W - MARGIN;
    int y = SDL_max((VID_HEIGHT - h) / 2, 0);
    char buf[64];
    SDL_snprintf(buf, sizeof buf, "CHAPTER %d: %s", now.number, now.chapter);
    title_bar(left, y, WINDOW_W, buf);
    box(left, y + BAR_H, WINDOW_W, h - BAR_H);
    const int foot = y + h - 13;
    y += BAR_H + 6;
    text(x, y, "The story so far", YELLOW);
    y = wrapped(x, y + LINE, now.recap, WINDOW_COLS, TEAL) + 4;
    text(x, y, "Now", YELLOW);
    y = wrapped(x, y + LINE, now.intro, WINDOW_COLS, WHITE) + 4;
    for (int i = 0; i < now.timer_count; i++)
        y = draw_timer(&now.timers[i], x, y, right);
    for (int i = 0; i < n; i++) {
        const Subchapter *s = listed[i];
        bool is_done = Objectives_FirstOpen(s) == s->count;
        int at = x + i / rows * (WINDOW_W / 2), row = y + i % rows * LINE;
        text(at, row, s->number, is_done ? GREEN : YELLOW);
        text(at + 5 * CHAR, row, s->title, is_done ? GREY : BLUE);
    }
    text_centered(VID_WIDTH / 2, foot, "Click or press a key to go on",
                  clock_ms / 600 % 2 ? YELLOW : GREY);
    present_canvas(r, 130);
}

// Events of an open window: false when it closes. The left button's press goes
// to *x, *y in the game's pixels (else -1), a key to *key.
static bool window_event(const SDL_Event *e, float *x, float *y, SDL_Keycode *key)
{
    *x = *y = -1;
    *key = 0;
    switch (e->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
        SDL_Event again = *e;  // for the game
        SDL_PushEvent(&again);
        return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        SDL_RenderCoordinatesFromWindow(vid_renderer(), e->button.x, e->button.y, x, y);
        *y /= 1.2f;
        break;
    case SDL_EVENT_KEY_DOWN:
        if (!e->key.repeat)
            *key = e->key.key;
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        vid_window_event(e);
        break;
    default:
        break;
    }
    return true;
}

static void open_window(void (*draw_it)(SDL_Renderer *))
{
    window_ms = clock_ms = SDL_GetTicks();
    SDL_ShowCursor();
    vid_set_overlay(draw_it);
}

static void show_window(void)
{
    clock_ms = SDL_GetTicks();
    vid_present();
    SDL_Delay(15);
}

static void close_window(void)
{
    vid_set_overlay(nullptr);
    SDL_HideCursor();
    input_release();  // leaves no click or key for the game
    vid_present();
}

// At a retrace of the game: holds it, as the port menu does, while the window
// is open.
static void hold(void)
{
    if (!Hints_WindowPending() || vid_mode() != VID_MODE_13H || ds.TextFile_InputActive
        || picture_light() < 255)
        return;
    open_window(draw_window);
    while (window_pending) {
        SDL_Event e;
        float x, y;
        SDL_Keycode key;
        while (window_pending && SDL_PollEvent(&e))
            if (!window_event(&e, &x, &y, &key)
                || ((x >= 0 || key) && SDL_GetTicks() - window_ms >= WINDOW_MIN_MS))
                Hints_CloseWindow();
        show_window();
    }
    close_window();
}

// --- Choosing ---------------------------------------------------------------------------

enum : int { CHOICE_H = 15, CHOICE_W = 230 };

static struct {
    const char *title;
    const HintsChoice *list;
    int count;
} choice;

static int choice_y(void)
{
    return (VID_HEIGHT - 2 * BAR_H - choice.count * CHOICE_H - 9) / 2;
}

static void draw_choice(SDL_Renderer *r)
{
    SDL_memset(canvas, 0, sizeof canvas);
    light = 255;
    const int left = (VID_WIDTH - CHOICE_W) / 2, x = left + MARGIN, right = left + CHOICE_W - MARGIN;
    int y = choice_y();
    title_bar(left, y, CHOICE_W, choice.title);
    y += BAR_H;
    box(left, y, CHOICE_W, choice.count * CHOICE_H + 9 + BAR_H);
    y += 7;
    for (int i = 0; i < choice.count; i++, y += CHOICE_H) {
        const HintsChoice *c = &choice.list[i];
        char number[8];
        SDL_snprintf(number, sizeof number, "%d", i + 1);
        fill(left + FRAME, y + 11, CHOICE_W - 2 * FRAME, 1, TRACK);
        text(x, y, number, c->enabled ? YELLOW : GREY);
        text(x + 3 * CHAR, y, c->title, c->enabled ? BLUE : GREY);
        text_right(right, y, c->note, c->enabled ? TEAL : GREY);
    }
    text_centered(VID_WIDTH / 2, y, "Click beside to cancel", GREY);
    present_canvas(r, 130);
}

int Hints_Choose(const char *title, const HintsChoice *list, int count)
{
    choice.title = title;
    choice.list = list;
    choice.count = count;
    int result = -1;
    const int left = (VID_WIDTH - CHOICE_W) / 2, top = choice_y();
    open_window(draw_choice);
    for (bool open = true; open; show_window()) {
        SDL_Event e;
        while (open && SDL_PollEvent(&e)) {
            float x, y;
            SDL_Keycode key;
            open = window_event(&e, &x, &y, &key) && key != SDLK_ESCAPE;
            int i = key >= SDLK_1 && key <= SDLK_9 ? (int)(key - SDLK_1) : -1;
            if (x >= 0 || y >= 0) {
                int first = top + BAR_H + 4;
                if (x < left || x >= left + CHOICE_W || y < top
                    || y >= first + count * CHOICE_H + BAR_H + 5)
                    open = false;
                else if (y >= first)
                    i = (int)(y - first) / CHOICE_H;
            }
            if (open && i >= 0 && i < count && list[i].enabled) {
                result = i;
                open = false;
            }
        }
    }
    close_window();
    return result;
}

void Hints_Start(void)
{
    have_now = false;
    window_pending = false;
    screen = SCREEN_NONE;
    centre_out = false;
    if (autopilot_active())
        return;
    vid_set_hud(draw);
    input_set_pointer_hook(Hints_Pointer);
    timing_set_hold_hook(hold);
}

void Hints_Stop(void)
{
    vid_set_hud(nullptr);
    vid_set_side(false);
    input_set_pointer_hook(nullptr);
    timing_set_hold_hook(nullptr);
    window_pending = false;
    have_now = false;
}
