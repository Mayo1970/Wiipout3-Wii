# Frame time (WP3-29, WP3-30, WP3-31, WP3-33)

`make wii WII_PROFILE=1` builds a DOL in `build/wii-profile` that logs the time of each subsystem for every race picture. `sh tools/profile.sh [TRACK...]` builds it, plays one autopilot race per track in headless Dolphin and prints the tables. It needs the data from `sh tools/data_tool.sh`, and Python on the PC. The logs and recordings go to `build/profile`, or `build/profile-60` at 60 Hz.

| Variable | Use |
|---|---|
| `PROFILE_SPEED` | `vector`, `venom`, `rapier` or `phantom` (default). |
| `PROFILE_VIDEO` | `pal` (576i 50 Hz, default) or `eurgb60` (480i 60 Hz). |
| `PROFILE_SPLIT` | `horizontal` or `vertical` profiles a two-player race with 4 ships. The output folder gets that suffix. |
| `PROFILE_JOBS` | Races at the same time. The default is 4. |
| `TIMEOUT` | The limit per race in seconds. The default is 1500. |
| `SMOKE_ASSETS`, `DOLPHIN_IMAGE` | As in [SMOKE.md](SMOKE.md). |

`make wii WII_PROFILE=1 WII_SD_DELAY_US=N` also adds N us to each SD access, because Dolphin's SD card is faster than a real one. Make does not track it, so delete `build/wii-profile/wii/profile.o` first.

## Method

- `src/wii/profile.c` keeps one ledger. At any moment one slot is current, so the slots add up to the wall time.
- The music worker can interrupt every other part. Its time is taken out of their slots and has its own column. Its waits for the SD card do not count.
- "Frame time" is all the work of one shown picture. The vsync wait does not count.
- A `WIIPOUT3_PROFILE_SD` line shows each field in which the game or the window waited for the SD card. The music and save threads do not count.
- The rows stay in MEM2 until the finish, because logging costs time.
- A missed vsync is a vsync in the race that shows no new picture. The count starts at the third race picture, when the queue of finished pictures is full.
- Each race is a single race at Phantom speed with 12 ships and live play's settings, from the grid to the end of the player's race.

Limits:

- Dolphin does not model the Wii's caches, its memory speed or the time that GX needs to draw. `gx_wait` is therefore close to 0. Real hardware can be slower. WP3-25 checks it.
- The times repeat, whatever the load of the PC is.

## How a race is shown

The game still updates at the stock PAL rate. G records each race scene and does not draw it. The host draws that scene with Classic once per vsync, in between two updates: 60 pictures per second on a 60 Hz mode and 50 on PAL 50 Hz. Up to two finished pictures wait for their vsync, so one slow picture does not show.

## Result per track, 60 Hz

A 60 Hz field has 16.7 ms. Times are in ms per picture.

| Track | Mean | 95% | 99% | Slowest | Pictures over 16.7 ms | Missed vsyncs |
|---|---|---|---|---|---|---|
| Sagarmatha | 9.0 | 13.9 | 15.4 | 24.1 | 0.2% | 0 |
| Porto Kora | 8.8 | 14.3 | 16.2 | 25.3 | 0.7% | 0 |
| Odessa Keys | 8.7 | 13.8 | 16.0 | 24.3 | 0.5% | 0 |
| Stanza Inter | 8.6 | 13.9 | 15.7 | 26.0 | 0.4% | 0 |
| Gare d'Europa | 8.6 | 14.1 | 16.5 | 27.9 | 0.8% | 0 |
| Arridos IV | 8.5 | 12.8 | 14.1 | 23.4 | 0.0% | 0 |
| Terramax | 8.4 | 12.4 | 13.6 | 23.8 | 0.0% | 0 |
| Hi-Fumii | 8.4 | 13.1 | 14.6 | 27.0 | 0.0% | 0 |
| Prototype 6 | 8.4 | 12.3 | 13.5 | 21.4 | 0.0% | 0 |
| Manor Top | 8.3 | 13.1 | 15.1 | 24.4 | 0.1% | 0 |
| Altima VII | 8.3 | 12.7 | 14.1 | 22.8 | 0.0% | 0 |
| Phenitia Park | 8.3 | 12.3 | 13.6 | 25.4 | 0.0% | 0 |
| Talons Reach | 8.2 | 12.2 | 13.4 | 21.4 | 0.0% | 0 |
| Terminal | 8.1 | 13.2 | 14.8 | 24.5 | 0.1% | 0 |
| Prototype 3 | 8.0 | 13.9 | 15.7 | 24.0 | 0.4% | 0 |
| Mega Mall | 7.9 | 12.4 | 14.0 | 24.6 | 0.0% | 0 |
| Sampa Run | 7.9 | 13.0 | 14.5 | 24.1 | 0.0% | 0 |
| P-Mar Project | 7.8 | 12.0 | 13.8 | 23.5 | 0.0% | 0 |
| Prototype 5 | 7.5 | 11.2 | 12.5 | 22.3 | 0.0% | 0 |
| Prototype 1 | 6.6 | 10.2 | 11.6 | 21.2 | 0.0% | 0 |
| Prototype 4 | 6.4 | 9.9 | 11.0 | 20.9 | 0.0% | 0 |
| Prototype 2 | 6.3 | 9.7 | 10.8 | 19.3 | 0.0% | 0 |

## Gare d'Europa, 60 Hz and 50 Hz

It was the heaviest track before WP3-30. On PAL 50 Hz: Mean 9.6 ms, 95% 14.6 ms, 99% 16.8 ms, slowest 27.9 ms, 0 missed vsyncs in 10516 pictures. Before WP3-30, the PAL mean was 22.1 ms and the 95% was 32.8 ms.

Times are in ms per picture.

| Subsystem | 60 Hz, mean | 60 Hz, slowest 5% | 50 Hz, mean | 50 Hz, slowest 5% |
|---|---|---|---|---|
| Game update | 0.09 | 0.22 | 0.11 | 0.22 |
| Classic draw | 1.17 | 3.92 | 1.41 | 4.05 |
| Scene copy and view | 4.21 | 7.41 | 4.27 | 7.68 |
| GX | 0.01 | 0.02 | 0.01 | 0.02 |
| Picture and link copies | 0.02 | 0.02 | 0.02 | 0.02 |
| SPU | 2.69 | 3.32 | 3.24 | 3.29 |
| Music | 0.34 | 0.57 | 0.41 | 0.53 |
| Other | 0.11 | 0.27 | 0.13 | 0.28 |
| **Total** | **8.64** | **15.75** | **9.61** | **16.09** |

## What WP3-30 changed

| Part | Change |
|---|---|
| Picture and link copies | The window shows the drawn page straight from its GX texture. The link copies from the writer to the reader, with no ring between. |
| GX | No copy back to VRAM per picture. CLUTs stay in TMEM. A primitive with the last texture and style skips the checks. |
| GTE | An exact 32-bit path for projection, used where no overflow is possible. 20 million random cases give the same result as before. |
| SPU | Voices are mixed in blocks of 64 samples, with a fast path for a steady envelope. The output is the same bit for bit. |

## What WP3-31 changed

The tables above are from WP3-30. These results are from WP3-31, with 0 missed vsyncs in each race:

| Race | Mean | 95% | 99% | Slowest |
|---|---|---|---|---|
| Gare d'Europa, 60 Hz | 8.5 | 13.8 | 16.1 | 26.3 |
| Sagarmatha, 60 Hz | 8.8 | 13.6 | 15.1 | 25.0 |
| Gare d'Europa, PAL 50 Hz | 9.5 | 14.3 | 16.4 | 26.3 |

- **Music track change:** the worker decoded half a second of music without a pause. It now pauses after each block. On Gare d'Europa its time in the picture where the next track starts went from 13.3 to 3.7 ms, and that picture from 27.9 to 18.0 ms or less.
- **Saves:** `src/wii/file_writer.c` writes the cards, the trial files and the settings on a thread below the game. The card images stay in MEM2, so the game also reads them from there.

A scripted live session in Dolphin, with 20 ms added to each SD access, gave these waits:

| Part | Fields that waited for the SD card |
|---|---|
| Settings, card and trial file saves | None |
| Menus and a race, after their loading | None |
| Boot, race loading | Expected: the game loads its data there |
| Logo and intro movies | 1 to 5 accesses in some fields, because the movie is read from the card as it plays |
| The Load Ghost list, and the start of a ghost | 5 accesses each with one ghost. More ghosts need more. |

## Two players (WP3-33)

A two-player race has 4 ships, and the autopilot drives both players. The four tracks are the heaviest of the single-player table, less Odessa Keys. Every race has 0 missed vsyncs. Times are in ms per picture.

| Track | Mode | Split | Mean | 95% | 99% | Slowest | Pictures over 16.7 ms |
|---|---|---|---|---|---|---|---|
| Porto Kora | 60 Hz | Horizontal | 11.3 | 14.6 | 15.8 | 33.6 | 0.2% |
| Porto Kora | 60 Hz | Vertical | 10.0 | 13.2 | 14.3 | 31.9 | 0.0% |
| Stanza Inter | 60 Hz | Horizontal | 10.6 | 14.2 | 15.5 | 32.7 | 0.1% |
| Stanza Inter | 60 Hz | Vertical | 9.4 | 13.1 | 14.3 | 31.4 | 0.0% |
| Sagarmatha | 60 Hz | Horizontal | 10.2 | 13.5 | 14.7 | 30.3 | 0.0% |
| Sagarmatha | 60 Hz | Vertical | 9.2 | 12.5 | 13.6 | 28.7 | 0.0% |
| Gare d'Europa | 60 Hz | Horizontal | 8.7 | 12.1 | 13.6 | 29.0 | 0.0% |
| Gare d'Europa | 60 Hz | Vertical | 7.9 | 11.2 | 12.6 | 27.8 | 0.0% |
| Porto Kora | PAL 50 Hz | Horizontal | 12.4 | 14.8 | 16.0 | 34.0 | 0.3% |
| Porto Kora | PAL 50 Hz | Vertical | 11.1 | 13.4 | 14.4 | 32.3 | 0.0% |
| Stanza Inter | PAL 50 Hz | Horizontal | 11.6 | 14.5 | 15.6 | 32.7 | 0.2% |
| Stanza Inter | PAL 50 Hz | Vertical | 10.4 | 13.3 | 14.5 | 31.4 | 0.1% |

- The mean is higher than with one player, because each picture draws two views. The 99% is a little lower, because fewer ships race.
- The same build gives Sagarmatha 9.0 ms and Gare d'Europa 8.6 ms with one player at 60 Hz, with 0 missed vsyncs.
- These numbers are from Dolphin. Two players are not measured on hardware.

## What is left

The slowest picture of a race is now one near its start (26.3 ms on Gare d'Europa, 34.0 ms with two players). The queue of finished pictures covers it.
