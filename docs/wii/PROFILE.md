# Frame time on the Wii

In Dolphin, no measured race missed a vsync, although a few pictures took longer than the time between two vsyncs.

| Race | Time available per picture | Mean, by track | Pictures that took longer |
|---|---|---|---|
| One player, 60 Hz, 22 tracks | 16.7 ms | 6.3 to 9.0 ms | 0.8% at most |
| Two players, 60 Hz, 4 tracks | 16.7 ms | 7.9 to 11.3 ms | 0.2% at most |
| One player, PAL 50 Hz, Gare d'Europa | 20 ms | 9.5 ms | 2 of 10516, in an earlier build |
| Two players, PAL 50 Hz, 2 tracks | 20 ms | 10.4 to 12.4 ms | 1 in each race |

A late picture causes no visible delay while a finished picture is still queued ahead of it. The queue holds up to two, so several late pictures in a row can empty it and miss a vsync. In the latest builds, the slowest picture is one of the first in the race: 26.3 ms on Gare d'Europa with one player, and 34.0 ms on Porto Kora with two.

**Every time on this page is from Dolphin.** The port runs on a real Wii with a good framerate, but its times there are not measured. Dolphin doesn't model the Wii's caches, its memory speed or the time that GX needs to draw, so real hardware can be slower.

[All results](#all-results) has the times for each track.

## Measure it

You need Docker, Python on the PC, and the game data from `sh tools/data_tool.sh`. To profile one track at 60 Hz:

```sh
PROFILE_VIDEO=eurgb60 sh tools/profile.sh gare-d-europa
```

The script builds the game with `WII_PROFILE=1`, plays one autopilot race per track in headless Dolphin and prints two tables, in microseconds:

- The first has a row for each track, the highest mean first. `fields` is the number of pictures. `>16.7ms` is the share that is late at 60 Hz, and `>20.0ms` the share that is late at 50 Hz. `missed` is the number of missed vsyncs.
- The second splits the time of one track, the first in that table, by subsystem. To see the split of a track, name only that track.

To test a change, run the same track before and after it. The times repeat, whatever the load of the PC is. Keep the first run's output: the next run of that track replaces its log.

Without a track, it runs `porto-kora`, `sampa-run`, `hi-fumii`, `p-mar-project`, `stanza-inter`, `mega-mall`, `manor-top` and `terminal`. The others are `talons-reach`, `altima-vii`, `sagarmatha`, `phenitia-park`, `terramax`, `gare-d-europa`, `odessa-keys`, `arridos-iv`, and `prototype-1` to `prototype-6`.

| Variable | Use |
|---|---|
| `PROFILE_VIDEO` | `pal` (576i 50 Hz, default) or `eurgb60` (480i 60 Hz). |
| `PROFILE_SPLIT` | `horizontal` or `vertical` profiles a two-player race with 4 ships. |
| `PROFILE_SPEED` | `vector`, `venom`, `rapier` or `phantom` (default). |
| `PROFILE_JOBS` | Races at the same time. The default is 4. |
| `TIMEOUT` | The limit per race in seconds. The default is 1500. |
| `SMOKE_ASSETS`, `DOLPHIN_IMAGE` | As in [SMOKE.md](SMOKE.md). |

The logs and recordings go to `build/profile`, or `build/profile-60` at 60 Hz, with `-horizontal` or `-vertical` added for two players. If the build fails, read `build.log` there. If a track has "no finished race", read its `TRACK.log`; a race that reached the limit needs a higher `TIMEOUT`.

## Where a picture's time goes

G, the game's own code, runs in 20 ms PAL fields and updates the race in every second one, 25 times per second. It records each scene and doesn't draw it. The host, the code around G, draws the scene with the Classic renderer once per vsync, in between two updates: 60 pictures per second at 60 Hz, and 50 on PAL 50 Hz. A picture that also carries an update takes longer than the one after it.

This is Gare d'Europa with one player, from the same build as the 22-track table. Times are in ms per picture. "Slowest 5%" is the mean over the slowest 5% of pictures.

| Subsystem | Slots | 60 Hz, mean | 60 Hz, slowest 5% | 50 Hz, mean | 50 Hz, slowest 5% |
|---|---|---|---|---|---|
| Game update | `game` | 0.09 | 0.22 | 0.11 | 0.22 |
| Classic draw | `draw` | 1.17 | 3.92 | 1.41 | 4.05 |
| Scene copy and view | `scene`, `view` | 4.21 | 7.41 | 4.27 | 7.68 |
| GX | `gp0`, `gx_texture`, `gx_copy`, `gx_wait`, `present` | 0.01 | 0.02 | 0.01 | 0.02 |
| Picture and link copies | `picture`, `link` | 0.02 | 0.02 | 0.02 | 0.02 |
| SPU | `spu`, `sound_out` | 2.69 | 3.32 | 3.24 | 3.29 |
| Music | `music_read`, `worker` | 0.34 | 0.57 | 0.41 | 0.53 |
| Other | `reply`, `host` | 0.11 | 0.27 | 0.13 | 0.28 |
| **Total** | | **8.64** | **15.75** | **9.61** | **16.09** |

The row names are those that the script prints. **"Classic draw" is not the Classic renderer:** it is G's own drawing code, which records the scene. Classic runs in `view`, the largest slot. `gx_wait` can't show how long a real Wii waits for GX, because Dolphin doesn't model the time that GX needs to draw.

To find the code behind a slot, search `src/` for its `PROFILE_` name: `view` is `PROFILE_VIEW`. For `game`, `draw`, `gp0`, `spu` and `reply`, search for the `SHIP_CPU_` phases instead: `ship_cpu_slot()` in `src/game/cpu_profile.h` shows which phases go to each slot. `worker` is the music worker's time between `profile_worker_begin()` and `profile_worker_end()`.

### What keeps it fast

Keep these when you change the code:

- **Picture and link copies:** the window shows the drawn page straight from its GX texture. The link copies from the writer straight to the reader.
- **GX:** no picture is copied back to VRAM, and CLUTs stay in TMEM. A primitive with the same texture and style as the one before it skips the checks.
- **GTE:** projection takes an exact 32-bit path where no overflow is possible. It gave the same result as the older path in 20 million random cases.
- **SPU:** voices are mixed in blocks of 64 samples, with a fast path for a steady envelope. The output is the same bit for bit as before.
- **Music:** the worker pauses after each block it decodes, instead of decoding half a second at once. On Gare d'Europa, this cut its time in the picture where the next track starts from 13.3 to 3.7 ms, and that picture from 27.9 to 18.0 ms or less.
- **Saves:** `src/wii/file_writer.c` writes the cards, the trial files and the settings on a thread with a lower priority than the game's. The card images stay in MEM2, and the game reads them from there.

Before the first four changes, Gare d'Europa on PAL 50 Hz had a mean of 22.1 ms, and 95% of its pictures took 32.8 ms or less. After them, the mean was 9.6 ms, and 95% took 14.6 ms or less.

## SD card waits

Dolphin's SD card is faster than a real one. `WII_SD_DELAY_US` adds a delay in microseconds to each SD access:

```sh
rm -f build/wii-profile/wii/profile.o
sh tools/docker-make.sh wii WII_PROFILE=1 WII_SD_DELAY_US=20000
```

The result is `build/wii-profile/boot.dol`. **Delete `profile.o` again when you change or remove the delay.** Make doesn't track the delay, so the next profile build keeps the old one, even when `tools/profile.sh` starts that build.

A `WIIPOUT3_PROFILE_SD` line in Dolphin's log shows each field in which the game or the host waited for the SD card, with the number of waits and their total time. Waits of the music and save threads don't count. A scripted live session in Dolphin, with 20 ms added to each access, gave these waits:

| Part | Waits for the SD card |
|---|---|
| Settings, card and trial file saves | None |
| Menus and a race, after their loading | None |
| Boot, race loading | Expected: the game loads its data there |
| Logo and intro movies | 1 to 5 accesses in some fields, because the movie is read from the card as it plays |
| The Load Ghost list, and the start of a ghost | 5 accesses each with one ghost. More ghosts need more. |

## How the times are taken

- **The race:** by default, a single race at Phantom speed with 12 ships and live play's settings, from the grid to the end of the player's race.
- **A picture's time:** all the work of one shown picture, without the vsync wait. `src/wii/profile.c` charges it to one slot at a time. The music worker can interrupt every other part, so its time is taken out of their slots and counted in `worker`, without its waits for the SD card.
- **A missed vsync:** a vsync in the race that shows no new picture. The count starts after the third race picture is drawn, because the first pictures fill the queue.
- **Logging:** it costs time, so the rows stay in memory until the finish.
- **Repeat runs:** Dolphin emulates the CPU and GPU on one PC core, so that the times repeat.

## All results

### One player

These races ran at 60 Hz. Times are in ms per picture. 95% of the pictures take the time under "95%" or less; "99%" works the same way. Shares are rounded, so 0.0% can still include a few late pictures.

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

The build of that table came before the music and save changes in [What keeps it fast](#what-keeps-it-fast). These races have them:

| Race | Mean | 95% | 99% | Slowest |
|---|---|---|---|---|
| Gare d'Europa, 60 Hz | 8.5 | 13.8 | 16.1 | 26.3 |
| Sagarmatha, 60 Hz | 8.8 | 13.6 | 15.1 | 25.0 |
| Gare d'Europa, PAL 50 Hz | 9.5 | 14.3 | 16.4 | 26.3 |

The two-player table below is from a later build. That build's one-player mean at 60 Hz is 9.0 ms on Sagarmatha and 8.6 ms on Gare d'Europa.

### Two players

A two-player race has 4 ships, and the autopilot drives both players. The tracks have four of the five highest one-player means. Odessa Keys, the third highest, is not measured with two players. Times are in ms per picture.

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

At 60 Hz the mean is higher than in the one-player table, except on Gare d'Europa with a vertical split, and the 99% is lower on all four tracks. Each picture draws two views, but 4 ships race instead of 12.

On PAL 50 Hz, a picture is late only after 20 ms. That happened to one picture in each of the four PAL races.
