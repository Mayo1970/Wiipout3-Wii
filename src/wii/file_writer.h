/* Saves go to the SD card on a worker thread, so that no field waits for the card. */
#ifndef SHIP_WII_FILE_WRITER_H
#define SHIP_WII_FILE_WRITER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Without a worker (this fails) every save is written at once by its caller. */
bool file_writer_start(void);
/* Retries a failed save once and waits until every save is on the card. Call it before the app ends. */
void file_writer_flush(void);

/* Keeps a card image in memory: later reads come from there. */
void file_writer_card_add(unsigned slot, const char *path, const uint8_t *image);
/* As mc_read and mc_save. A save is false when the one before it did not reach the SD card. */
bool file_writer_card_read(const char *path, uint8_t *image);
bool file_writer_card_save(const char *path, const uint8_t *image);

bool file_writer_settings(const char *path, const char *text, size_t size);

/* A stream in memory for one trial file; close queues it when `ok`. */
FILE *file_writer_trial_open(void);
bool file_writer_trial_close(FILE *f, const char *path, bool ok);
/* Waits for a trial file that is still queued, so that the folder shows it. */
void file_writer_trial_wait(void);

#endif
