/* Retail 800c2204: 256-byte card header, 0xec-byte recording, 0x3000 control bytes. */
#include "game_main.h"
#include "game_state.h"
#include "race_selection.h"
#include "card.h"
#include <dirent.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "asset.h"
#include "save_order.h"
#include <libapi.h>
#include "wipe/file_replace.h"
#include "wipe/trial_card.h"
#ifdef __wii__
#include "../wii/file_writer.h"
#endif
#undef close

#define DETACHED_MAGIC "S3TT"
#define PAL_POSE_MAGIC "S3TP"
#define RETAIL_INPUT_MAGIC "S3RC"
enum { CARD_HEADER = 0x100, RECORD_HEADER = 0xe8, CONTROL_OFFSET = 0x1ec,
       CONTROL_BYTES = 0x3000, MAGIC_OFFSET = 0x31ec, INPUT_MAGIC_OFFSET = 0x31f0 };

_Static_assert(offsetof(Recording, bits) == 0xe8 && sizeof(ShipTrialPose) == LINK_TRIAL_POSE_BYTES &&
               sizeof ((ShipTrial *)0)->image == LINK_TRIAL_IMAGE_BYTES, "trial disk layout");

static bool read_header(const uint8_t *image, Recording *r)
{
    memcpy(r, image + CARD_HEADER, RECORD_HEADER);
    ship_save_order_recording(r);
    return !memcmp(image, "SC", 2) && image[3] == 2 && r->race_phase == 1 &&
        r->track_id >= 1 && r->track_id <= 22 && r->speed_class < 4 && r->racer_count == 2 &&
        r->ships[0] == ship_racer_primary(2, 0) && r->ships[1] == 1 && r->classes[0] < 8 && r->classes[1] < 8 &&
        r->clock >= 0 && r->last_cursor > 0 && r->last_cursor <= CONTROL_BYTES * 8 &&
        r->extra <= 1 && r->modes[0] <= 3 && r->offsets[31] == 0;
}

/* Make sure the last change ends on a complete input before the retail reader starts. */
static bool valid_controls(const uint8_t *bits, const Recording *r)
{
    unsigned mode = r->modes[0], slot = 1;
    int32_t pos = 0;
    while (pos < r->last_cursor) {
        if (pos && r->offsets[slot] == pos) {
            mode = r->modes[slot++];
            if (mode > 3) return false;
        }
        const unsigned axes = mode == 3 ? 2 : mode == 2 ? 1 + r->extra : 0;
        for (unsigned field = 0; field <= axes; ++field) {
            if (pos >= r->last_cursor) return false;
            const bool changed = (bits[pos / 8] >> (pos % 8)) & 1;
            pos += 1 + (changed ? (field ? 8 : 16) : 0);
        }
    }
    return pos == r->last_cursor;
}

void ship_trial_close(ShipTrial *t)
{
    for (size_t i = 0; i < t->count; ++i) {
        ShipTrialCopy *copy = t->files[i].copies;
        while (copy) {
            ShipTrialCopy *next = copy->next;
            free(copy);
            copy = next;
        }
    }
    free(t->files); free(t->poses);
    t->files = NULL; t->poses = NULL;
    t->count = t->selected = t->focus = t->pose_count = t->cursor = 0;
    t->delete_choice = SHIP_TRIAL_DELETE_CLOSED;
    t->retail_controls = false;
    t->loaded = t->detached = false;
}

static int compare_file(const void *a, const void *b)
{
    const ShipTrialFile *left = a, *right = b;
    if (left->track != right->track) return left->track - right->track;
    if (left->speed != right->speed) return left->speed - right->speed;
    if (left->clock != right->clock) return (left->clock > right->clock) - (left->clock < right->clock);
    if (left->ship != right->ship) return left->ship - right->ship;
    if (left->detached != right->detached) return left->detached ? 1 : -1;
    return (left->contents > right->contents) - (left->contents < right->contents);
}

static bool legacy_native(const char *path)
{
    static const char suffix[] = "-native.trial";
    const size_t n = strlen(path);
    return n >= sizeof suffix - 1 && !strcmp(path + n - (sizeof suffix - 1), suffix);
}

static void trial_add(ShipTrial *t, size_t *capacity, const char *path, uint8_t *image,
                      Recording *r, bool detached, bool poses, FILE *trailer, bool card)
{
    /* Older imports can have a retail title but still carry the original
     * native stream. Normalize both media before comparing their contents. */
    if (!detached && !poses && !image[CONTROL_OFFSET - 1] &&
        memcmp(image + INPUT_MAGIC_OFFSET, RETAIL_INPUT_MAGIC, 4) &&
        ship_trial_card_recover_digital(image))
        read_header(image, r);
    uint64_t contents = UINT64_C(14695981039346656037);
    for (size_t i = CARD_HEADER; i < CONTROL_OFFSET + ((size_t)r->last_cursor + 7) / 8; ++i) {
        if (i == CARD_HEADER + RECORD_HEADER) i = CONTROL_OFFSET; /* serialized guest pointer */
        contents = (contents ^ image[i]) * UINT64_C(1099511628211);
    }
    if (trailer) {
        uint8_t block[4096];
        for (size_t n; (n = fread(block, 1, sizeof block, trailer));)
            for (size_t i = 0; i < n; ++i)
                contents = (contents ^ block[i]) * UINT64_C(1099511628211);
        if (ferror(trailer)) return;
    }
    size_t i = 0;
    while (i < t->count && (t->files[i].contents != contents || t->files[i].detached != detached)) ++i;
    if (i == *capacity) {
        const size_t n = *capacity ? *capacity * 2 : 16;
        ShipTrialFile *files = realloc(t->files, n * sizeof *files);
        if (!files) return;
        t->files = files;
        *capacity = n;
    }
    const size_t length = strlen(path) + 1;
    ShipTrialCopy *copy = malloc(sizeof *copy + length);
    if (!copy) return;
    copy->poses = poses;
    copy->card = card;
    memcpy(copy->path, path, length);
    if (i == t->count) {
        t->files[t->count++] = (ShipTrialFile){.contents = contents, .clock = r->clock,
            .track = r->track_id, .speed = r->speed_class, .ship = r->classes[0], .detached = detached};
    }
    ShipTrialCopy **link = &t->files[i].copies;
    while (*link && ((*link)->poses || (!poses && (*link)->card))) link = &(*link)->next;
    copy->next = *link;
    *link = copy;
}

static bool read_card_trial(const char *path, uint8_t image[16384])
{
    int fd = psyz_open(path, 1);
    if (fd < 0) return false;
    const bool ok = psyz_read(fd, image, 16384) == 16384;
    psyz_close(fd);
    return ok;
}

void ship_trial_list(ShipTrial *t)
{
    ship_trial_close(t);
    t->notice = NULL;
#ifdef __wii__
    file_writer_trial_wait();
#endif
    size_t capacity = 0;
    for (unsigned slot = 0; slot < 2; ++slot) {
        char path[26] = "bu00:" SHIP_TRIAL_CARD_PREFIX "*";
        path[2] += slot;
        struct DIRENTRY entry;
        for (struct DIRENTRY *e = firstfile(path, &entry); e; e = nextfile(&entry)) {
            if (e->size != 16384) continue;
            memcpy(path + 5, e->name, sizeof e->name);
            uint8_t image[16384];
            Recording r;
            if (read_card_trial(path, image) && read_header(image, &r))
                trial_add(t, &capacity, path, image, &r, false, false, NULL, true);
        }
    }
    const char *directory = getenv("SHIP3OUT_TRIALS");
    DIR *d = directory ? opendir(directory) : NULL;
    if (d) {
        for (struct dirent *e; (e = readdir(d));) {
            const char *ext = strrchr(e->d_name, '.');
            if (!ext || strcmp(ext, ".trial")) continue;
            char path[1536];
            if (snprintf(path, sizeof path, "%s/%s", directory, e->d_name) >= (int)sizeof path) continue;
            struct stat st;
            if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
            FILE *f = fopen(path, "rb");
            if (!f) continue;
            uint8_t image[16384];
            Recording r;
            if (fread(image, 1, sizeof image, f) == sizeof image && read_header(image, &r)) {
                const bool detached = !memcmp(image + MAGIC_OFFSET, DETACHED_MAGIC, 4) ||
                    (st.st_size > (off_t)sizeof image && legacy_native(path));
                const bool poses = detached || !memcmp(image + MAGIC_OFFSET, PAL_POSE_MAGIC, 4);
                trial_add(t, &capacity, path, image, &r, detached, poses, detached ? f : NULL, false);
            }
            fclose(f);
        }
        closedir(d);
    }
    if (t->count) qsort(t->files, t->count, sizeof *t->files, compare_file);
}

void ship_trial_delete(ShipTrial *t)
{
    const size_t selected = t->selected;
    bool ok = true;
    for (ShipTrialCopy *copy = t->files[selected].copies; copy; copy = copy->next) {
        if (copy->card ? !erase(copy->path) : remove(copy->path) != 0) ok = false;
    }
    ship_trial_list(t);
    if (t->count) t->focus = t->selected = selected < t->count ? selected : t->count - 1;
    t->notice = ok ? "TIME TRIAL DELETED" : "COULD NOT DELETE ALL COPIES";
}

static bool valid_poses(const ShipTrialPose *poses, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (poses[i].phase >= SHIP_TRAIL_UNITS || (i && (poses[i].clock < poses[i - 1].clock ||
            (poses[i].clock == poses[i - 1].clock && poses[i].phase <= poses[i - 1].phase))))
            return false;
    return true;
}

static void trial_loaded(ShipTrial *t, const Recording *r, bool detached)
{
    t->loaded = true;
    t->detached = detached;
    /* Retail serialized its PS1 RAM pointer. Older native saves zeroed it;
     * new exports mark the input policy in the unused card padding. */
    t->retail_controls = t->image[CONTROL_OFFSET - 1] == 0x80 ||
        !memcmp(t->image + INPUT_MAGIC_OFFSET, RETAIL_INPUT_MAGIC, 4);
    t->track = r->track_id;
    t->speed = r->speed_class;
    t->ship = r->classes[0];
}

bool ship_trial_import(ShipTrial *t, bool detached)
{
    Recording r;
    if (!read_header(t->image, &r) || !valid_controls(t->image + CONTROL_OFFSET, &r) ||
        !valid_poses(t->poses, t->pose_count) || (detached && !t->pose_count)) return false;
    trial_loaded(t, &r, detached);
    return true;
}

static bool load_trial(ShipTrial *t, const char *path, bool detached, bool poses, Recording *r)
{
    if (!strncmp(path, "bu", 2) && path[4] == ':')
        return read_card_trial(path, t->image) && read_header(t->image, r) &&
            valid_controls(t->image + CONTROL_OFFSET, r);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(t->image, 1, sizeof t->image, f) == sizeof t->image && read_header(t->image, r) &&
        valid_controls(t->image + CONTROL_OFFSET, r);
    if (ok) {
        const bool native = !memcmp(t->image + MAGIC_OFFSET, DETACHED_MAGIC, 4) || legacy_native(path);
        const bool samples = native || !memcmp(t->image + MAGIC_OFFSET, PAL_POSE_MAGIC, 4);
        ok = native == detached && samples == poses;
    }
    if (ok && poses) {
        uint32_t n;
        ok = fread(&n, sizeof n, 1, f) == 1;
        ship_save_order(&n, sizeof n, 1);
        ok = ok && n && n <= LINK_TRIAL_MAX_POSES;
        if (ok) {
            t->poses = malloc(n * sizeof *t->poses);
            ok = t->poses && fread(t->poses, sizeof *t->poses, n, f) == n && fgetc(f) == EOF;
            for (uint32_t i = 0; ok && i < n; ++i) ship_save_order_pose(&t->poses[i]);
            ok = ok && valid_poses(t->poses, n);
            if (ok) t->pose_count = n;
            else { free(t->poses); t->poses = NULL; }
        }
    }
    fclose(f);
    return ok;
}

bool ship_trial_load(ShipTrial *t)
{
    if (t->selected >= t->count) return false;
    const ShipTrialFile *row = &t->files[t->selected];
    Recording r;
    bool ok = false;
    for (const ShipTrialCopy *copy = row->copies; copy && !ok; copy = copy->next)
        ok = load_trial(t, copy->path, row->detached, copy->poses, &r);
    if (ok) trial_loaded(t, &r, row->detached);
    else t->loaded = t->detached = t->retail_controls = false;
    return ok;
}

void ship_trial_restore(const ShipTrial *t, Recording *remote)
{
    memcpy(remote, t->image + CARD_HEADER, RECORD_HEADER);
    ship_save_order_recording(remote);
    memcpy(remote->bits, t->image + CONTROL_OFFSET, CONTROL_BYTES);
    ship_save_order(remote->bits, 2, CONTROL_BYTES / 2);
}

static bool pose_write(FILE *f, const ShipReplaySample *s, const ShipGameRace *race, int32_t clock, unsigned phase)
{
    ShipTrialPose p = {.clock = clock, .phase = phase, .section = s->section ? (int32_t)(s->section - race->circuit.circuit.sections) : -1};
    memcpy(p.position, s->position, sizeof p.position);
    memcpy(p.angle, s->angle, sizeof p.angle);
    ship_save_order_pose(&p);
    return fwrite(&p, sizeof p, 1, f) == 1;
}

void ship_game_trial_save(ShipGame *game)
{
    const char *directory = getenv("SHIP3OUT_TRIALS");
    if (!directory) return;
    ShipTrial *t = &game->frontend.trial;
    unsigned player = race_primary_racer_index;
    const Recording *r = &race_racers[player].recording;
    const ShipRaceReplay *replay = &game->race.replay;
    bool detached = replay->detached || game->frame.fixed_race;
    uint8_t image[16384] = {0};
    memcpy(image, t->header, 256);
    memcpy(image + CARD_HEADER, r, RECORD_HEADER);
    ship_save_order_recording(image + CARD_HEADER);
    int32_t clock = race_ships[player].race_time;
    ship_trial_card_time(image, (unsigned)clock);
    ship_asset_put32(image + CARD_HEADER + offsetof(Recording, clock), (uint32_t)clock);
    memcpy(image + CONTROL_OFFSET, r->bits, CONTROL_BYTES);
    ship_save_order(image + CONTROL_OFFSET, 2, CONTROL_BYTES / 2);
    if (!detached && (game->port_settings.values.input_devices & LINK_INPUT_RETAIL_TRIAL))
        memcpy(image + INPUT_MAGIC_OFFSET, RETAIL_INPUT_MAGIC, 4);
    char path[1536];
    snprintf(path, sizeof path, "%s/%02u-%u-%u-%d-%s.trial", directory, r->track_id, r->speed_class,
             r->classes[0], clock, detached ? "native" : "pal");
    bool card_ok = detached;
    if (!detached && ship_psyz_card_present(0)) {
        /* SCES-02845 allocates this remote buffer in the permanent heap
         * before opening the menu (801339a4). Its loader (800c2354) copies
         * the serialized pointer before writing the input stream to it. */
        ship_asset_put32(image + CARD_HEADER + RECORD_HEADER, 0x801f9744);
        char card[32], old[32] = "", legacy[32];
        memcpy(card, "bu00:", 5);
        ship_trial_card_name(card + 5, r->track_id, r->speed_class, r->classes[0], (unsigned)clock);
        snprintf(legacy, sizeof legacy, SHIP_TRIAL_CARD_PREFIX "TT%02X%X%X", r->track_id, r->speed_class, r->classes[0]);
        unsigned blocks = 0;
        char pattern[] = "bu00:*";
        struct DIRENTRY entry;
        for (struct DIRENTRY *e = firstfile(pattern, &entry); e; e = nextfile(&entry)) {
            const bool previous = !strncmp(e->name, legacy, sizeof e->name) ||
                (!strncmp(e->name, SHIP_TRIAL_CARD_PREFIX, 12) && !memcmp(e->name + 17, card + 22, 3));
            if (previous && !*old) snprintf(old, sizeof old, "bu00:%.20s", e->name);
            else blocks += ((unsigned)e->size + 8191) / 8192;
        }
        card_ok = (unsigned)clock <= 99999 && blocks <= 13 &&
            ship_psyz_card_replace_named(card, *old ? old : NULL, image, sizeof image);
    }
    if (replay->count) memcpy(image + MAGIC_OFFSET, detached ? DETACHED_MAGIC : PAL_POSE_MAGIC, 4);
#ifdef __wii__
    FILE *f = file_writer_trial_open();
#else
    char tmp[1552];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
    int fd = mkstemp(tmp);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
#endif
    bool ok = f && fwrite(image, 1, sizeof image, f) == sizeof image;
    if (ok && replay->count) {
        const size_t count = replay->count + replay->sample_count;
        uint32_t n = (uint32_t)count;
        ship_save_order(&n, sizeof n, 1);
        ok = count <= LINK_TRIAL_MAX_POSES && n && fwrite(&n, sizeof n, 1, f) == 1;
        for (size_t i = 0; ok && i < replay->count; i++) {
            const ShipReplayFrame *frame = &replay->frames[i];
            ok = pose_write(f, &frame->ship[ship_replay_slot(player)].sample, &game->race, frame->clock, 0);
            for (unsigned j = 0; ok && j < frame->phases; ++j)
                ok = pose_write(f, &replay->samples[frame->substep + j][player], &game->race, frame->clock,
                                (j + 1) * SHIP_TRAIL_UNITS / frame->steps);
        }
    }
#ifdef __wii__
    ok = file_writer_trial_close(f, path, ok);
#else
    if (f) { if (fclose(f)) ok = false; } else if (fd >= 0) close(fd);
    if (ok) ok = ship_file_replace(tmp, path);
    if (!ok) unlink(tmp);
#endif
    t->notice = !ok ? "Trial file save failed" : !card_ok ? "File saved / card unavailable" : "Time trial saved";
    fprintf(stderr, "[G] %s: %s\n", t->notice, path);
}

void ship_game_trial_pose(ShipGame *game, unsigned phase)
{
    ShipTrial *t = &game->frontend.trial;
    if (!t->pose_count || race_phase != 1) return;
    int32_t clock = game->race.frame_clock;
    unsigned fraction = phase ? phase * SHIP_TRAIL_UNITS / game->motion_step.count : 0;
    if (clock < t->poses[t->cursor].clock) t->cursor = 0;
    /* Keep the recorded finish pose instead of reverting to AI at end of tape. */
    while (t->cursor + 1 < t->pose_count) {
        ShipTrialPose *next = &t->poses[t->cursor + 1];
        if (next->clock > clock || (next->clock == clock && next->phase > fraction)) break;
        t->cursor++;
    }
    ShipTrialPose *p = &t->poses[t->cursor];
    if (p->clock > clock || (unsigned)p->section >= (unsigned)game->race.circuit.circuit.section_count) return;
    Ship *ship = &race_ships[race_replay_target_index];
    ship->pos.vx = p->position[0]; ship->pos.vy = p->position[1]; ship->pos.vz = p->position[2];
    ship->last_section = ship->section;
    ship->section = &game->race.circuit.circuit.sections[p->section];
    memcpy(ship->angle, p->angle, sizeof p->angle);
}
