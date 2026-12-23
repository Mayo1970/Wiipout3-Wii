/* Wii Remotes and GameCube pads for both players, mapped as the desktop maps
 * them: race bits per player, one merged menu pad. Layout is in the README. */
#include "input.h"

#include <gccore.h>
#include <math.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/pad.h>
#include <wiiuse/wpad.h>

#include "../../include/wipe/link.h"
#include "../../include/wipe/pad.h"

#define GC_STICK_DIVISOR 72.0f
#define GC_TRIGGER_CLICK (0.15f * 255.0f)
#define STICK_HALF 0.5f
#define REAR_DOWN (-0.5f)
#define TILT_ON 0.40f
#define TILT_OFF 0.30f
/* Held Minus is a race-only bit, which becomes rear view or a change-view tap. */
#define ACT_MINUS (1u << 16)
#define MINUS_HOLD_FIELDS 15
#define VIEW_TAP_FIELDS 4
#define MENU_REPEAT_BUTTONS (PAD_UP | PAD_DOWN | PAD_L1 | PAD_R1)
#define MENU_REPEAT_MASK (MENU_REPEAT_BUTTONS | (uint32_t)MENU_REPEAT_BUTTONS << 16)
#define MENU_REPEAT_DELAY_MS 400
#define MENU_REPEAT_RATE_MS 60
#define MENU_REPEAT_RELEASE 2

typedef struct {
    float x, y;
} Vec2;

typedef enum { REMOTE_NONE, REMOTE_SIDEWAYS, REMOTE_NUNCHUK, REMOTE_CLASSIC } RemoteKind;

static const char *const kind_names[] = {"none", "sideways", "nunchuk", "classic"};

typedef struct {
    int report_key;
    float dead_zone;
    bool camera;
    RemoteKind kind;
    bool gc;
    bool home, format_sent;
    /* Remote buttons held, and those held at the last type change, which stay ignored until released. */
    uint32_t buttons, block;
    bool tilt_left, tilt_right;
    uint32_t gc_held;
    unsigned gc_left, gc_right;
    /* GameCube main, GameCube C, remote steer, Classic right. */
    Vec2 stick[4];
    bool on[4];
    /* Race-side blocks: a button held from a menu does not act until released. */
    uint32_t race_block;
    uint32_t minus_count;
    unsigned view_tap;
} Player;

typedef struct {
    int port;
    uint16_t blocked;
} InputRoute;

typedef struct {
    uint32_t held, released_at;
    uint64_t next;
    bool releasing;
} MenuRepeat;

static Player players[2];
static bool start_down;
static InputRoute menu_route = {-1, 0};
static MenuRepeat menu_repeat_state;
static bool race_entry = true;

static uint32_t when(bool on, uint32_t bits)
{
    return on ? bits : 0;
}

static uint32_t dpad(uint32_t held, uint32_t up, uint32_t down, uint32_t left, uint32_t right)
{
    return when(held & up, PAD_UP) | when(held & down, PAD_DOWN) | when(held & left, PAD_LEFT) |
        when(held & right, PAD_RIGHT);
}

static void dead_zone(Vec2 *v, float zone)
{
    const float m = sqrtf(v->x * v->x + v->y * v->y);
    if (m <= zone) {
        v->x = v->y = 0;
        return;
    }
    const float scale = (fminf(m, 1.0f) - zone) / ((1.0f - zone) * m);
    v->x *= scale;
    v->y *= scale;
}

/* libogc gives NaN for an uncalibrated stick; that reads as centre. */
static Vec2 joystick_vec(const joystick_t *j, float zone)
{
    Vec2 v = {0, 0};
    if (!isfinite(j->ang) || !isfinite(j->mag)) return v;
    const float mag = fminf(fmaxf(j->mag, 0.0f), 1.0f);
    const float angle = j->ang * (3.14159265f / 180.0f);
    v.x = sinf(angle) * mag;
    v.y = cosf(angle) * mag;
    dead_zone(&v, zone);
    return v;
}

static Vec2 gc_stick(s8 x, s8 y, float zone)
{
    Vec2 v = {x / GC_STICK_DIVISOR, y / GC_STICK_DIVISOR};
    dead_zone(&v, zone);
    return v;
}

static void scan_remote(int p, Player *pl)
{
    u32 type = 0;
    WPADData *data = WPAD_Data(p);
    const bool connected = WPAD_Probe(p, &type) == WPAD_ERR_NONE && data && data->err == WPAD_ERR_NONE;
    /* Probe and data disagree while a hot-plug settles; the remote gives no input then. */
    const bool matched = connected && data->exp.type == (int)type;
    RemoteKind kind = REMOTE_NONE;
    if (matched && type == WPAD_EXP_NONE) kind = REMOTE_SIDEWAYS;
    else if (matched && type == WPAD_EXP_NUNCHUK) kind = REMOTE_NUNCHUK;
    else if (matched && type == WPAD_EXP_CLASSIC) kind = REMOTE_CLASSIC;

    const bool attached = connected && type == WPAD_EXP_CLASSIC;
    if (attached && !pl->format_sent) WPAD_SetDataFormat(p, WPAD_FMT_BTNS_ACC_IR);
    pl->format_sent = attached;

    const bool changed = kind != pl->kind;
    pl->kind = kind;
    const uint32_t held = kind != REMOTE_NONE ? data->btns_h : 0;
    if (changed) {
        pl->block = held;
        pl->minus_count = 0;
        pl->view_tap = 0;
        pl->tilt_left = pl->tilt_right = false;
    } else {
        pl->block &= held;
    }
    pl->buttons = held & ~pl->block;

    if (kind == REMOTE_SIDEWAYS) {
        const float y = data->gforce.y;
        pl->tilt_left = pl->tilt_left ? y >= TILT_OFF : y >= TILT_ON;
        pl->tilt_right = pl->tilt_right ? y <= -TILT_OFF : y <= -TILT_ON;
    } else {
        pl->tilt_left = pl->tilt_right = false;
    }
    pl->home = connected && (data->btns_d & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME));

    pl->on[2] = pl->on[3] = false;
    if (kind == REMOTE_NUNCHUK) {
        pl->stick[2] = joystick_vec(&data->exp.nunchuk.js, pl->dead_zone);
        pl->on[2] = true;
    } else if (kind == REMOTE_CLASSIC) {
        pl->stick[2] = joystick_vec(&data->exp.classic.ljs, pl->dead_zone);
        pl->stick[3] = joystick_vec(&data->exp.classic.rjs, pl->dead_zone);
        pl->on[2] = pl->on[3] = true;
    }
}

static void scan_gc(int p, bool connected, Player *pl)
{
    pl->gc = connected;
    pl->on[0] = pl->on[1] = connected;
    if (!connected) {
        pl->gc_held = 0;
        pl->gc_left = pl->gc_right = 0;
        return;
    }
    pl->gc_held = PAD_ButtonsHeld(p);
    pl->gc_left = PAD_TriggerL(p);
    pl->gc_right = PAD_TriggerR(p);
    pl->stick[0] = gc_stick(PAD_StickX(p), PAD_StickY(p), pl->dead_zone);
    pl->stick[1] = gc_stick(PAD_SubStickX(p), PAD_SubStickY(p), pl->dead_zone);
}

void input_init(void)
{
    WPAD_Init();
    PAD_Init();
    for (int p = 0; p < 2; p++) {
        WPAD_SetDataFormat(p, WPAD_FMT_BTNS_ACC_IR);
        players[p].report_key = -1;
        players[p].dead_zone = LINK_DEAD_ZONE_DEFAULT / 100.0f;
    }
}

void input_scan(void)
{
    WPAD_ScanPads();
    const u32 gc_bits = PAD_ScanPads();
    start_down = (PAD_ButtonsDown(0) & PAD_BUTTON_START) != 0;
    for (int p = 0; p < 2; p++) {
        Player *pl = &players[p];
        scan_remote(p, pl);
        scan_gc(p, (gc_bits >> p & 1) != 0, pl);
        const int key = (int)pl->kind * 2 + (pl->gc ? 1 : 0);
        if (key != pl->report_key) {
            pl->report_key = key;
            SYS_Report("WIIPOUT3: input P%d remote=%s gc=%d\n", p + 1, kind_names[pl->kind], pl->gc ? 1 : 0);
        }
    }
}

bool input_home_pressed(void)
{
    return players[0].home || players[1].home;
}

bool input_start_pressed(void)
{
    return start_down;
}

/* Sideways: the remote lies flat, so its physical buttons map rotated. */
static uint32_t remote_race(const Player *pl)
{
    const uint32_t b = pl->buttons;
    switch (pl->kind) {
    case REMOTE_SIDEWAYS:
        return dpad(b, WPAD_BUTTON_RIGHT, WPAD_BUTTON_LEFT, WPAD_BUTTON_UP, WPAD_BUTTON_DOWN) |
            when(b & WPAD_BUTTON_2, PAD_CROSS) | when(b & WPAD_BUTTON_1, PAD_CIRCLE) |
            when(b & WPAD_BUTTON_A, PAD_SQUARE) | when(b & WPAD_BUTTON_B, PAD_R1) |
            when(b & WPAD_BUTTON_PLUS, PAD_START) | when(b & WPAD_BUTTON_MINUS, ACT_MINUS) |
            when(pl->tilt_left, PAD_L2) | when(pl->tilt_right, PAD_R2);
    case REMOTE_NUNCHUK:
        return (pl->camera ? when(b & WPAD_BUTTON_DOWN, PAD_L1) :
                dpad(b, WPAD_BUTTON_UP, WPAD_BUTTON_DOWN, WPAD_BUTTON_LEFT, WPAD_BUTTON_RIGHT)) |
            when(b & WPAD_BUTTON_A, PAD_CROSS) | when(b & WPAD_BUTTON_B, PAD_CIRCLE) |
            when(b & WPAD_BUTTON_2, PAD_SQUARE) | when(b & WPAD_BUTTON_1, PAD_R1) |
            when(b & WPAD_BUTTON_PLUS, PAD_START) | when(b & WPAD_BUTTON_MINUS, ACT_MINUS) |
            when(b & WPAD_NUNCHUK_BUTTON_Z, PAD_L2) | when(b & WPAD_NUNCHUK_BUTTON_C, PAD_R2);
    case REMOTE_CLASSIC:
        return dpad(b, WPAD_CLASSIC_BUTTON_UP, WPAD_CLASSIC_BUTTON_DOWN, WPAD_CLASSIC_BUTTON_LEFT,
                    WPAD_CLASSIC_BUTTON_RIGHT) |
            when(b & WPAD_CLASSIC_BUTTON_B, PAD_CROSS) | when(b & WPAD_CLASSIC_BUTTON_Y, PAD_CIRCLE) |
            when(b & WPAD_CLASSIC_BUTTON_X, PAD_TRIANGLE) | when(b & WPAD_CLASSIC_BUTTON_A, PAD_SQUARE) |
            when(b & WPAD_CLASSIC_BUTTON_MINUS, PAD_R1) | when(b & WPAD_CLASSIC_BUTTON_PLUS, PAD_START) |
            when(b & (WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_ZL), PAD_L2) |
            when(b & (WPAD_CLASSIC_BUTTON_FULL_R | WPAD_CLASSIC_BUTTON_ZR), PAD_R2);
    default:
        return 0;
    }
}

static uint32_t gc_race(const Player *pl)
{
    const uint32_t g = pl->gc_held;
    return dpad(g, PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT) |
        when(g & PAD_BUTTON_A, PAD_CROSS) | when(g & PAD_BUTTON_B, PAD_CIRCLE) |
        when(g & PAD_BUTTON_Y, PAD_TRIANGLE) | when(g & PAD_BUTTON_X, PAD_SQUARE) |
        when(g & PAD_TRIGGER_Z, PAD_R1) | when(g & PAD_BUTTON_START, PAD_START) |
        when((g & PAD_TRIGGER_L) || pl->gc_left > GC_TRIGGER_CLICK, PAD_L2) |
        when((g & PAD_TRIGGER_R) || pl->gc_right > GC_TRIGGER_CLICK, PAD_R2);
}

static uint32_t race_act(const Player *pl)
{
    uint32_t act = remote_race(pl) | gc_race(pl);
    if (pl->on[1] && pl->stick[1].y < REAR_DOWN) act |= PAD_L1;
    if (pl->on[3] && pl->stick[3].y < REAR_DOWN) act |= PAD_L1;
    return act;
}

static uint32_t remote_menu(const Player *pl)
{
    const uint32_t b = pl->buttons;
    switch (pl->kind) {
    case REMOTE_SIDEWAYS:
        return dpad(b, WPAD_BUTTON_RIGHT, WPAD_BUTTON_LEFT, WPAD_BUTTON_UP, WPAD_BUTTON_DOWN) |
            when(b & WPAD_BUTTON_2, PAD_CROSS) | when(b & WPAD_BUTTON_1, PAD_TRIANGLE) |
            when(b & WPAD_BUTTON_PLUS, PAD_START) | when(b & WPAD_BUTTON_MINUS, PAD_SQUARE);
    case REMOTE_NUNCHUK:
        return dpad(b, WPAD_BUTTON_UP, WPAD_BUTTON_DOWN, WPAD_BUTTON_LEFT, WPAD_BUTTON_RIGHT) |
            when(b & WPAD_BUTTON_A, PAD_CROSS) | when(b & WPAD_BUTTON_B, PAD_TRIANGLE) |
            when(b & WPAD_BUTTON_PLUS, PAD_START) | when(b & WPAD_BUTTON_MINUS, PAD_SQUARE) |
            when(b & WPAD_NUNCHUK_BUTTON_Z, PAD_L1) | when(b & WPAD_NUNCHUK_BUTTON_C, PAD_R1);
    case REMOTE_CLASSIC:
        return dpad(b, WPAD_CLASSIC_BUTTON_UP, WPAD_CLASSIC_BUTTON_DOWN, WPAD_CLASSIC_BUTTON_LEFT,
                    WPAD_CLASSIC_BUTTON_RIGHT) |
            when(b & WPAD_CLASSIC_BUTTON_B, PAD_CROSS) |
            when(b & (WPAD_CLASSIC_BUTTON_Y | WPAD_CLASSIC_BUTTON_A), PAD_TRIANGLE) |
            when(b & WPAD_CLASSIC_BUTTON_PLUS, PAD_START) | when(b & WPAD_CLASSIC_BUTTON_X, PAD_SQUARE) |
            when(b & (WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_ZL), PAD_L1) |
            when(b & (WPAD_CLASSIC_BUTTON_FULL_R | WPAD_CLASSIC_BUTTON_ZR), PAD_R1);
    default:
        return 0;
    }
}

static uint32_t gc_menu(const Player *pl)
{
    const uint32_t g = pl->gc_held;
    return dpad(g, PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT) |
        when(g & PAD_BUTTON_A, PAD_CROSS) | when(g & (PAD_BUTTON_B | PAD_BUTTON_X), PAD_TRIANGLE) |
        when(g & PAD_BUTTON_START, PAD_START) | when(g & PAD_BUTTON_Y, PAD_SQUARE) |
        when((g & PAD_TRIGGER_L) || pl->gc_left > GC_TRIGGER_CLICK, PAD_L1) |
        when((g & PAD_TRIGGER_R) || pl->gc_right > GC_TRIGGER_CLICK, PAD_R1);
}

static uint32_t stick_dpad(const Vec2 *v)
{
    return when(v->x > STICK_HALF, PAD_RIGHT) | when(v->x < -STICK_HALF, PAD_LEFT) |
        when(v->y > STICK_HALF, PAD_UP) | when(v->y < -STICK_HALF, PAD_DOWN);
}

static uint16_t menu_bits(const Player *pl)
{
    uint32_t bits = remote_menu(pl) | gc_menu(pl);
    for (int i = 0; i < 4; i++) {
        if (pl->on[i]) bits |= stick_dpad(&pl->stick[i]);
    }
    return (uint16_t)bits;
}

static uint32_t axis_byte(float v)
{
    const float b = v < 0 ? 128.0f + v * 128.0f : 128.0f + v * 127.0f;
    return b <= 0.0f ? 0u : b >= 255.0f ? 255u : (uint32_t)b;
}

/* Where the player points the camera. Down is the rear view (race_act), so it never lowers the camera. */
static Vec2 camera_vec(const Player *pl)
{
    Vec2 v = {0, 0};
    if (!pl->camera) return v;
    if (pl->on[1]) v = pl->stick[1];
    if (pl->on[3] && fabsf(pl->stick[3].x) + fabsf(pl->stick[3].y) > fabsf(v.x) + fabsf(v.y)) v = pl->stick[3];
    if (pl->kind == REMOTE_NUNCHUK) {
        const uint32_t b = pl->buttons;
        if (b & (WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT))
            v.x = (b & WPAD_BUTTON_RIGHT ? 1.0f : 0.0f) - (b & WPAD_BUTTON_LEFT ? 1.0f : 0.0f);
        if (b & WPAD_BUTTON_UP) v.y = 1.0f;
    }
    v.y = fmaxf(v.y, 0.0f);
    return v;
}

/* Steer and pitch from the larger of the GameCube and the remote stick. */
static uint32_t axes_for(const Player *pl, bool in_menu)
{
    const bool analog = pl->gc || pl->kind == REMOTE_NUNCHUK || pl->kind == REMOTE_CLASSIC;
    if (!analog) return 0;
    if (in_menu) return 0x80808080u;
    Vec2 s = {0, 0};
    float best = -1.0f;
    for (int i = 0; i < 4; i += 2) {
        const Vec2 *v = &pl->stick[i];
        const float m = v->x * v->x + v->y * v->y;
        if (pl->on[i] && m > best) {
            best = m;
            s = *v;
        }
    }
    const Vec2 look = camera_vec(pl);
    return axis_byte(look.x) | axis_byte(-look.y) << 8 | axis_byte(s.x) << 16 | axis_byte(-s.y) << 24;
}

static bool menu_has_back(const LinkFrame *frame)
{
    return frame->phase == PHASE_MENU || (frame->game_flags & LINK_GAME_WATCHING_RECORDING) ||
        (frame->phase == PHASE_RACE && (frame->halt == 1 || (frame->game_flags & LINK_GAME_RESULTS_MENU)));
}

static uint32_t route_buttons(InputRoute *route, int port, uint16_t held)
{
    if (port != route->port) route->blocked = held;
    else route->blocked &= held;
    route->port = port;
    return port < 0 ? 0 : (uint32_t)(held & ~route->blocked) << (16 * port);
}

static uint32_t menu_repeat(MenuRepeat *r, uint32_t live, uint64_t now, uint32_t frame)
{
    const uint32_t held = live & MENU_REPEAT_MASK;
    if (held != r->held) {
        *r = (MenuRepeat){.held = held, .next = now + MENU_REPEAT_DELAY_MS};
        return live;
    }
    if (!held) return live;
    if (r->releasing) {
        if (frame - r->released_at < MENU_REPEAT_RELEASE) return live & ~held;
        r->releasing = false;
        r->next = now + MENU_REPEAT_RATE_MS;
        return live;
    }
    if (now < r->next) return live;
    r->releasing = true;
    r->released_at = frame;
    return live & ~held;
}

#ifdef WIIPOUT3_INPUT_LOG
static void log_changes(uint32_t pad, const uint32_t *axes, bool menu, const LinkFrame *last)
{
    static uint32_t last_pad, last_axes[2];
    static int last_menu = -1, last_screen = -1, last_players;
    const int players_on = !!(last->game_flags & LINK_GAME_DRIVING_1) + !!(last->game_flags & LINK_GAME_DRIVING_2);
    if (last->screen == last_screen && players_on == last_players && pad == last_pad && axes[0] == last_axes[0] && axes[1] == last_axes[1] && (int)menu == last_menu) return;
    last_pad = pad;
    last_axes[0] = axes[0];
    last_axes[1] = axes[1];
    last_menu = (int)menu;
    last_screen = last->screen;
    last_players = players_on;
    SYS_Report("WIIPOUT3_INPUT pad %08x axes %08x %08x menu %d screen %d players %d\n", (unsigned)pad, (unsigned)axes[0],
               (unsigned)axes[1], (int)menu, last_screen, players_on);
}
#endif

void input_fill(const LinkFrame *last, LinkAsk *ask)
{
    const bool menu_back = menu_has_back(last);
    const bool in_menu = menu_back || last->phase == PHASE_ELSEWHERE;
    uint32_t pad = 0;
    for (int p = 0; p < 2; p++) {
        players[p].dead_zone = ask->wii.dead_zone[p] / 100.0f;
        players[p].camera = ask->wii.camera[p] != 0;
    }
    if (in_menu) {
        uint16_t menu = menu_bits(&players[0]) | menu_bits(&players[1]);
        if (menu_back && (menu & PAD_START)) menu = (menu & ~PAD_START) | PAD_CROSS;
        const int port = last->game_flags & LINK_GAME_MENU_PAD_2 ? 1 : 0;
        pad = menu_repeat(&menu_repeat_state, route_buttons(&menu_route, port, menu),
                          (uint64_t)ticks_to_millisecs(gettime()), last->frame);
        for (int p = 0; p < 2; p++) {
            players[p].minus_count = 0;
            players[p].view_tap = 0;
        }
        race_entry = true;
    } else {
        menu_route.port = -1;
        menu_repeat_state = (MenuRepeat){0};
        for (int p = 0; p < 2; p++) {
            Player *pl = &players[p];
            const uint32_t act = race_act(pl);
            /* Accelerate may stay held through the menu: it is never blocked. */
            if (race_entry) pl->race_block = act & ~PAD_CROSS;
            else pl->race_block &= act;
            uint32_t out = act & ~pl->race_block;
            const bool minus = (out & ACT_MINUS) != 0;
            if (minus) {
                if (pl->minus_count < 255) pl->minus_count++;
            } else {
                if (pl->minus_count && pl->minus_count < MINUS_HOLD_FIELDS) pl->view_tap = VIEW_TAP_FIELDS;
                pl->minus_count = 0;
            }
            if (minus && pl->minus_count >= MINUS_HOLD_FIELDS) out |= PAD_L1;
            if (pl->view_tap) {
                out |= PAD_TRIANGLE;
                pl->view_tap--;
            }
            pad |= (out & 0xffffu) << (16 * p);
        }
        race_entry = false;
    }
    ask->pad = pad;
    for (int p = 0; p < 2; p++) ask->controllers.axes[p] = axes_for(&players[p], in_menu);
#ifdef WIIPOUT3_INPUT_LOG
    log_changes(pad, ask->controllers.axes, in_menu, last);
#endif
}
