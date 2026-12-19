# Frame time (WP3-29)

`make wii WII_PROFILE=1` builds a DOL in `build/wii-profile` that logs the time of each subsystem for every race field. `sh tools/profile.sh [TRACK...]` builds it, plays one autopilot race per track in headless Dolphin and prints the tables. It needs the data from `sh tools/data_tool.sh`, and Python on the PC. The logs and recordings go to `build/profile`.

| Variable | Use |
|---|---|
| `PROFILE_SPEED` | `vector`, `venom`, `rapier` or `phantom` (default). |
| `PROFILE_JOBS` | Races at the same time. The default is 4. |
| `TIMEOUT` | The limit per race in seconds. The default is 1500. |
| `SMOKE_ASSETS`, `DOLPHIN_IMAGE` | As in [SMOKE.md](SMOKE.md). |

## Method

- `src/wii/profile.c` keeps one ledger. At any moment one slot is current, so the slots add up to the wall time.
- The music worker can interrupt every other part. Its time is taken out of their slots and has its own column. Its waits for the SD card do not count.
- "Frame time" is all the work of one PAL field. The vsync wait does not count.
- The profile build draws every picture. The normal build drops the picture of a late field.
- Each race is a single race at Phantom speed with 12 ships, on PAL 576i, from the grid to the end of the player's race.

Limits:

- Dolphin does not model the Wii's caches, its memory speed or the time that GX needs to draw. `gx_wait` is therefore close to 0. Real hardware can be slower.
- The times repeat: two runs of Porto Kora differ by about 1 us per field.

## Result per track

A PAL field has 20.0 ms and a 60 Hz field has 16.7 ms. Times are in ms.

| Track | Mean | 95% | 99% | Slowest | Fields over 16.7 ms |
|---|---|---|---|---|---|
| Gare d'Europa | 22.1 | 32.8 | 36.3 | 48.8 | 61% |
| Odessa Keys | 22.1 | 30.5 | 32.5 | 40.4 | 62% |
| Sagarmatha | 22.1 | 31.3 | 32.8 | 34.8 | 59% |
| Porto Kora | 21.9 | 31.8 | 33.6 | 35.3 | 59% |
| Talons Reach | 21.9 | 30.0 | 31.2 | 33.8 | 61% |
| Hi-Fumii | 21.9 | 31.4 | 34.7 | 37.0 | 59% |
| Terramax | 21.8 | 29.7 | 30.8 | 40.6 | 60% |
| Stanza Inter | 21.7 | 31.1 | 33.1 | 35.0 | 60% |
| Arridos IV | 21.7 | 29.8 | 31.2 | 33.4 | 59% |
| Phenitia Park | 21.6 | 29.4 | 30.7 | 39.7 | 59% |
| Altima VII | 21.5 | 29.9 | 31.3 | 39.3 | 61% |
| Manor Top | 21.5 | 29.6 | 31.0 | 33.0 | 59% |
| Prototype 6 | 21.4 | 29.1 | 30.3 | 32.3 | 57% |
| Mega Mall | 21.4 | 29.8 | 31.3 | 39.8 | 57% |
| Terminal | 21.3 | 30.5 | 31.9 | 37.0 | 59% |
| P-Mar Project | 21.1 | 29.1 | 31.2 | 40.0 | 58% |
| Prototype 3 | 21.0 | 30.3 | 32.0 | 39.5 | 58% |
| Sampa Run | 20.8 | 28.8 | 30.2 | 40.0 | 57% |
| Prototype 5 | 20.7 | 27.7 | 29.1 | 31.7 | 57% |
| Prototype 1 | 19.9 | 26.1 | 27.4 | 36.7 | 58% |
| Prototype 4 | 19.8 | 25.8 | 26.8 | 36.7 | 58% |
| Prototype 2 | 19.8 | 25.5 | 26.6 | 27.7 | 58% |

On every track, 50.0% of the fields are over 20.0 ms.

## The heaviest track: Gare d'Europa

It has the highest mean, 95%, 99% and slowest field. Times are in ms per field.

| Subsystem | Mean | Share | Slowest 5% of fields | Field with a new picture | Field without one |
|---|---|---|---|---|---|
| Game update | 0.12 | 0.5% | 0.23 | 0.24 | 0.00 |
| Classic draw | 1.97 | 8.9% | 6.12 | 3.76 | 0.18 |
| GX | 4.26 | 19.3% | 12.38 | 8.51 | 0.01 |
| Picture and link copies | 10.45 | 47.3% | 10.45 | 10.45 | 10.45 |
| SPU | 4.84 | 21.9% | 4.92 | 4.83 | 4.85 |
| Music | 0.41 | 1.9% | 0.58 | 0.41 | 0.41 |
| Other | 0.05 | 0.2% | 0.05 | 0.05 | 0.05 |
| **Total** | **22.10** | | **34.72** | **28.24** | **15.95** |

The game updates and draws every second field, so heavy and light fields take turns.

## What it shows for WP3-30

1. **Copies, 10.45 ms in every field.** The finished picture goes from VRAM to RGB24 and then to an RGB565 texture (6.08 ms), and through the link's ring buffer (4.37 ms). This also happens when the picture did not change.
2. **SPU, 4.84 ms in every field.** The software mix costs the same with and without a new picture.
3. **GX, 8.51 ms in a field with a new picture.** 4.33 ms of it copies the EFB back to VRAM for the scanout. Sending the primitives takes 3.38 ms. Page and palette textures take 0.63 ms, but up to 4.49 ms in one field.
4. **Classic draw, 3.76 ms in a field with a new picture.**

The slowest field of all (48.8 ms) is a heavy field in which the music worker also took 13.4 ms, when the music started its next track. WP3-31 covers that.

## Open fault: the replay recorder fills MEM1

The profile recordings leave out `LINK_SETTINGS_GAME_MENU`. With it, G stopped after 4092 race fields (82 s) on Porto Kora and Terminal. The flag turns on Ship3out's race replay recorder. It doubles its buffer with `realloc`, MEM1 is too small for that, and `race_replay_motion` in `src/game/game_race_physics.c` aborts. The message of the abort does not reach the log.

Live play sets the same flag since WP3-22, so a live race probably stops there too. That is not tested, and the fault is not fixed.
