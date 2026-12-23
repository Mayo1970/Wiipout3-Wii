#define _GNU_SOURCE
#include "saves.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../../include/wipe/card_image.h"
#include "../../include/wipe/file_replace.h"
#include "file_writer.h"

/* newlib on libogc declares no setenv, but links one. */
int setenv(const char *name, const char *value, int overwrite);

/* A held volume row changes every few fields; one write after it stops is enough. */
enum { SETTLE_FIELDS = 50 };

static HostOptions options;
static char settings_path[64];
static unsigned settle;

/* Raw option values; min and max as the game's menus allow them. */
static const struct { const char *key; uint8_t min, max; } keys[LINK_ORIGINAL_VALUES] = {
    [LINK_ORIGINAL_MUSIC_VOLUME] = {"music-volume", 0, 100},
    [LINK_ORIGINAL_SFX_VOLUME] = {"sfx-volume", 0, 100},
    [LINK_ORIGINAL_MONO] = {"mono", 0, 1},
    [LINK_ORIGINAL_MUSIC_TRACK] = {"music-track", 0, 0},
    [LINK_ORIGINAL_VIEW] = {"game-view", 0, 2},
    [LINK_ORIGINAL_OPPONENTS] = {"opponents", 1, 12},
    [LINK_ORIGINAL_WEAPONS] = {"weapons", 0, 1},
    [LINK_ORIGINAL_CHECKPOINTS] = {"checkpoints", 0, 1},
    [LINK_ORIGINAL_FLIP_TRACKS] = {"flip-tracks", 0, 1},
    [LINK_ORIGINAL_SPLIT_VERTICAL] = {"split-vertical", 0, 1},
    [LINK_ORIGINAL_WIDESCREEN] = {"widescreen", 0, 1},
    [LINK_ORIGINAL_OFFSET_X] = {"screen-x", 0, 32},
    [LINK_ORIGINAL_OFFSET_Y] = {"screen-y", 2, 34},
};

static const char *const cheat_keys[LINK_CHEATS] = {
    [LINK_CHEAT_NOFEAR] = "cheat-invulnerability",
    [LINK_CHEAT_NOPAIN] = "cheat-hyperthrust",
    [LINK_CHEAT_UNLIMIT] = "cheat-weapons",
    [LINK_CHEAT_AXCEL] = "cheat-speed-ups",
    [LINK_CHEAT_DROIDS] = "cheat-droids",
    [LINK_CHEAT_COLLIDE] = "cheat-collisions",
    [LINK_CHEAT_ALLTRACK] = "cheat-circuits",
    [LINK_CHEAT_PROTO] = "cheat-prototypes",
    [LINK_CHEAT_PHANTOM] = "cheat-phantom",
    [LINK_CHEAT_ALLTNT] = "cheat-tournaments",
    [LINK_CHEAT_ALLCNG] = "cheat-challenges",
    [LINK_CHEAT_CRAFTS] = "cheat-teams",
    [LINK_CHEAT_MIRROR] = "cheat-mirror",
};

static bool set_buttons(unsigned player, const char *text)
{
    unsigned b[8];
    if (sscanf(text, "%4x %4x %4x %4x %4x %4x %4x %4x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]) != 8)
        return false;
    for (unsigned row = 0; row < 8; row++) options.original.buttons[player][row] = (uint16_t)b[row];
    options.original.present |= 0xffu << (LINK_ORIGINAL_BUTTON + player * 8);
    return true;
}

static bool set_option(const char *key, const char *value)
{
    for (unsigned player = 0; player < 2; player++) {
        char name[32];
        snprintf(name, sizeof name, "player-%u-name", player + 1);
        if (!strcmp(key, name)) {
            if (strlen(value) > 8) return false;
            memset(options.original.names[player], 0, sizeof options.original.names[player]);
            memcpy(options.original.names[player], value, strlen(value));
            options.original.present |= 1u << (LINK_ORIGINAL_NAME + player);
            return true;
        }
        snprintf(name, sizeof name, "player-%u-buttons", player + 1);
        if (!strcmp(key, name)) return set_buttons(player, value);
    }
    char *end;
    errno = 0;
    const unsigned long n = strtoul(value, &end, 10);
    if (*value < '0' || *value > '9' || *end || errno) return false;
    if (!strcmp(key, "language")) {
        options.language = n <= 5 ? (uint32_t)n : 0;
        return n <= 5;
    }
    if (!strcmp(key, "music") || !strcmp(key, "skip-movies")) {
        *(*key == 'm' ? &options.music : &options.skip_movies) = n != 0;
        return n <= 1;
    }
    for (unsigned player = 0; player < 2; player++) {
        char name[32];
        snprintf(name, sizeof name, "player-%u-deadzone", player + 1);
        if (!strcmp(key, name)) {
            if (n > LINK_DEAD_ZONE_MAX) return false;
            options.wii.dead_zone[player] = (uint8_t)n;
            return true;
        }
        snprintf(name, sizeof name, "player-%u-camera", player + 1);
        if (!strcmp(key, name)) {
            if (n > 1) return false;
            options.wii.camera[player] = (uint8_t)n;
            return true;
        }
    }
    for (unsigned cheat = 0; cheat < LINK_CHEATS; cheat++) {
        if (strcmp(key, cheat_keys[cheat])) continue;
        if (n > 1) return false;
        options.wii.cheats = (uint16_t)((options.wii.cheats & ~(1u << cheat)) | (unsigned)n << cheat);
        return true;
    }
    for (unsigned field = 0; field < LINK_ORIGINAL_VALUES; field++) {
        if (strcmp(key, keys[field].key)) continue;
        if (field == LINK_ORIGINAL_MUSIC_TRACK) {
            link_original_set_music_track(&options.original, (uint32_t)n);
        } else {
            if (n < keys[field].min || n > keys[field].max) return false;
            options.original.value[field] = (uint8_t)n;
        }
        options.original.present |= 1u << field;
        return true;
    }
    return false;
}

/* Each line is `key = value`; the value runs to the line end, so a name can hold spaces. */
static void load_settings(void)
{
    FILE *f = fopen(settings_path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *value = strstr(line, " = ");
        if (!line[0] || line[0] == '#') continue;
        if (value) {
            *value = '\0';
            value += 3;
        }
        if (!value || !set_option(line, value)) printf("%s: bad line \"%s\"\n", settings_path, line);
    }
    fclose(f);
    printf("Settings: %s\n", settings_path);
}

static void write_settings(FILE *f)
{
    fprintf(f, "# Wiipout3 settings. The game writes this file.\n");
    fprintf(f, "language = %lu\nmusic = %d\nskip-movies = %d\n", (unsigned long)options.language, options.music,
            options.skip_movies);
    for (unsigned field = 0; field < LINK_ORIGINAL_VALUES; field++)
        if (options.original.present & (1u << field))
            fprintf(f, "%s = %lu\n", keys[field].key, field == LINK_ORIGINAL_MUSIC_TRACK ?
                    (unsigned long)link_original_music_track(&options.original) : (unsigned long)options.original.value[field]);
    for (unsigned player = 0; player < 2; player++) {
        if (options.original.present & (1u << (LINK_ORIGINAL_NAME + player)))
            fprintf(f, "player-%u-name = %.8s\n", player + 1, options.original.names[player]);
        if (((options.original.present >> (LINK_ORIGINAL_BUTTON + player * 8)) & 0xff) != 0xff) continue;
        fprintf(f, "player-%u-buttons =", player + 1);
        for (unsigned row = 0; row < 8; row++) fprintf(f, " %04x", options.original.buttons[player][row]);
        fputc('\n', f);
    }
    for (unsigned player = 0; player < 2; player++)
        fprintf(f, "player-%u-deadzone = %u\nplayer-%u-camera = %u\n", player + 1, options.wii.dead_zone[player],
                player + 1, options.wii.camera[player]);
    for (unsigned cheat = 0; cheat < LINK_CHEATS; cheat++)
        if (options.wii.cheats & (1u << cheat)) fprintf(f, "%s = 1\n", cheat_keys[cheat]);
}

static bool make_folder(const char *path)
{
    struct stat st;
    return stat(path, &st) ? mkdir(path, 0777) == 0 : S_ISDIR(st.st_mode);
}

/* Makes a missing card. An unreadable one is kept as it is and not used. */
static bool prepare_card(unsigned slot, const char *path)
{
    ship_file_recover(path);
    uint8_t *image = malloc(MC_SIZE);
    if (!image) return false;
    struct stat st;
    bool ok;
    if (stat(path, &st) == 0) {
        ok = mc_read(path, image);
    } else if (errno != ENOENT) {
        ok = false;
    } else {
        mc_format(image);
        ok = mc_save(path, image);
    }
    if (ok) file_writer_card_add(slot, path, image);
    free(image);
    return ok;
}

void saves_open(const char *drive)
{
    /* Stereo until the player picks mono, as the desktop's default; G itself boots with retail's mono. */
    options = (HostOptions){.original.present = 1u << LINK_ORIGINAL_MONO, .music = true,
                            .wii = {.dead_zone = {LINK_DEAD_ZONE_DEFAULT, LINK_DEAD_ZONE_DEFAULT}, .camera = {1, 1}}};
    snprintf(settings_path, sizeof settings_path, "%s:/apps/wiipout3/wiipout3.cfg", drive);
    ship_file_recover(settings_path);
    load_settings();
    if (!file_writer_start()) printf("No save thread: saves stop the game for a moment\n");

    char folder[64], path[96];
    snprintf(folder, sizeof folder, "%s:/apps/wiipout3/memcard", drive);
    const bool cards = make_folder(folder);
    for (unsigned slot = 0; slot < 2; slot++) {
        snprintf(path, sizeof path, "%s/" SHIP_CARD_FILENAME, folder, slot + 1);
        if (cards && prepare_card(slot, path)) {
            setenv(slot ? "SHIP3OUT_CARD_2" : "SHIP3OUT_CARD", path, 1);
            printf("Memory card %u: %s\n", slot + 1, path);
        } else {
            printf("Memory card %u: cannot use %s\n", slot + 1, path);
        }
    }
    /* G then loads the card's game save at the first menu and saves progress by itself. */
    setenv("SHIP3OUT_CARD_AUTO", "1", 1);
    snprintf(folder, sizeof folder, "%s:/apps/wiipout3/timetrials", drive);
    if (make_folder(folder)) setenv("SHIP3OUT_TRIALS", folder, 1);
    else printf("Time trials: cannot use %s\n", folder);
}

HostOptions *saves_options(void)
{
    return &options;
}

void saves_options_changed(void)
{
    settle = SETTLE_FIELDS;
}

static void queue_settings(void)
{
    if (!settle) return;
    settle = 0;
    char text[2048];
    FILE *f = fmemopen(text, sizeof text, "w");
    if (!f) return;
    write_settings(f);
    const bool ok = !fflush(f);
    const long size = ftell(f);
    fclose(f);
    if (ok && size > 0) file_writer_settings(settings_path, text, (size_t)size);
}

void saves_flush(void)
{
    queue_settings();
    file_writer_flush();
}

void saves_tick(void)
{
    if (settle > 1) settle--;
    else queue_settings();
}
