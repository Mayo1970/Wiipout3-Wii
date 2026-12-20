# Smoke tests in Dolphin

The scripts need Docker and run headless. Their output goes to `build/`.

## Boot and shot smoke

`sh tools/dolphin_smoke.sh` builds the DOL, boots it in Dolphin from a FAT32 SD image and checks the log. These environment variables change the run:

| Variable | Use |
|---|---|
| `SMOKE_ASSETS`, `SMOKE_DEMO` | The data folder and a `.dmo` recording to play, as paths in the repo. |
| `SMOKE_MARKER`, `TIMEOUT` | The log text that ends the run, and the limit in seconds. |
| `SMOKE_SHOTS=1` | Takes screenshots from Dolphin's frame dumps. |
| `SMOKE_SHOT_LIST` | `NAME@FRAME` items at G frames. The default is `menu@429 race@1085`. |
| `SMOKE_SHOT_RAW=1` | Dumps the XFB at its own size, with no aspect scaling. Builds with `WII_SAFE_AREA=0`, so the picture has no border or filter. |
| `SMOKE_VIDEO` | `ntsc`, `ntsc-p`, `pal` or `eurgb60`. |
| `SMOKE_ASPECT` | `4:3` or `16:9`. |
| `SMOKE_GX=0` | Builds the software rasteriser instead of the GX path. |
| `DOLPHIN_IMAGE` | Another Docker image tag. |

## Renderer check

`sh tools/renderer_check.sh` plays `tests/demos/race1.dmo` in Dolphin and on the host with `wiipout3-replay`, which draws the desktop Classic picture. It compares both at the same G frames. It needs the data from `sh tools/data_tool.sh`.

A pixel is off when a channel differs by more than 24 after RGB565 rounding. A shot fails when more than 2% of its pixels are off. `build/render/diff/NAME.png` shows the reference, the Wii picture and the difference side by side.

Result for WP3-30, with the GX path:

| Shot | G frame | Pixels off |
|---|---|---|
| SCEE screen | 100 | 0.00% |
| Psygnosis logo | 375 | 0.00% |
| Main menu | 420 | 0.32% |
| Ship select | 460 | 0.25% |
| Race, grid | 600 | 1.75% |
| Race, first lap | 1100, 1700, 2100, 2500, 3000 | 1.08%, 1.33%, 0.75%, 0.66%, 0.82% |
| Race, final lap banner | 3600 | 1.42% |

`RENDER_DEMO` and `RENDER_SHOTS` select another recording and its shots. Two-player races (WP3-33), `tests/demos/wii-split-*.dmo`:

| Split | Frame 2000 | Frame 2400 |
|---|---|---|
| Horizontal | 0.69% | 1.28% |
| Vertical | 0.61% | 1.11% |

Use shots from frame 2000. The music title banner before it runs on the real clock, so it does not match.

The race differences are the edge, texel and dither differences listed in [GX_GPU.md](GX_GPU.md). No polygon is missing or misplaced.

From WP3-20 to WP3-29, the last shot (frame 3600) showed the picture before it, 14.77% off. It passes since WP3-30, which replaced the way a picture reaches the screen. Which part of the old way caused it was not isolated.

The shots build draws each scene as G recorded it. The pictures in between two updates, which the normal build shows, have no reference and were checked by eye.

Dolphin with Mesa's software Vulkan leaks 4 to 8 MB per race picture, also with older DOLs. Long runs then fill Docker's memory. The shots build therefore draws race pictures only in the 60 frames before each shot.

## Input check

`sh tools/input_smoke.sh` builds with `WII_INPUT_LOG=1`, which logs each pad word and analog value that G gets. It drives Dolphin's pipe controllers through the menus and into a race. It has three runs, one after the other: the Wii Remote as Player 1 and the GameCube pad as Player 2, the other way around, and a two-player race (`split`). `INPUT_RUNS` selects runs. `SMOKE_ASSETS` and `DOLPHIN_IMAGE` work as above.

The checks cover each button, stick and tilt of the four layouts, the pause menu, and an extension swap with a button held. The logs are in `build/input-smoke/`.

## Sound (WP3-20)

Each 500 fields, the log has one line: `WIIPOUT3: audio queue MIN-MAX frames, U underruns, C clipped, P Hz, music M starved`. An underrun is a gap in the sound. Dolphin writes the sound to a WAV file with `-C Dolphin.DSP.DumpAudio=True`.

Results in Dolphin:

| Run | Underruns in the race | Music |
|---|---|---|
| race1.dmo, PAL 576i and NTSC 480i | 0 | Disc track 8, at the right speed from start to end |
| Live race with a GameCube pad | 1, in its first seconds | The same track, in stereo |

Loading stalls still give gaps. A recording plays in mono, because the game starts in mono and a replay keeps that. Live play starts in stereo.

Since WP3-30 a race has time for every picture, see [PROFILE.md](PROFILE.md). Only the `WII_GX=0` build still drops the picture of a late field, to keep its sound.

## Movies (WP3-21)

All five STR movies play at full speed, so none is skipped by default. START or Cross still skips one, as in the original game.

Results in Dolphin, with a temporary build that also plays the two ending movies at boot and logs the Wii's clock. PAL 576i and NTSC 480i give the same picture counts:

| Movie | Length | Time on the Wii, PAL / NTSC | Pictures shown |
|---|---|---|---|
| PSYG (logo) | 14.07 s | 14.06 / 14.07 s | 349 of 350 |
| PSYGLEED (logo) | 13.29 s | 13.24 / 13.28 s | 330 of 331 |
| WO3 (intro) | 85.09 s | 84.92 / 85.09 s | 2123 of 2124 |
| CURLY44 (ending) | 9.89 s | 9.88 / 9.89 s | 245 of 246 |
| CURLY44B (ending) | 9.89 s | 9.88 / 9.89 s | 245 of 246 |

- A picture has 40 ms. Reading, decoding and upload take 10.5 to 12.5 ms of it; before WP3-21 they took 41 to 50 ms.
- The decoder gives the same pixels as before on every picture of the five movies, on little-endian and big-endian.
- The sound has no underrun in the movies. It matches the XA sound on the disc and stays in step with the picture. PSYGLEED is silent by design: the game plays it at volume 0.
- Dolphin does not model the speed of a real SD card or memory. The movies are not tested on hardware.

## Saves (WP3-22)

Two temporary tests checked the saves. No race, renderer or sound check was run in Dolphin.

| Test | Result |
|---|---|
| Three boots on one SD image in Dolphin, with a GameCube pad | The game makes both cards and the settings file. The language, the music volume and a new player name are there at the next boot. Menu Exit ends the app. |
| A card with only its `.bak` copy at boot | The game takes the copy back. |
| A Time Trial on a little-endian and a big-endian host | The game save, the ghost on the card and the `.trial` file are identical, byte for byte. |
| The start of a race against that ghost, on both hosts | The pictures are identical, with the ghost from the card and from the `.trial` file. |
| `sh tools/endian_check.sh` | race1.dmo: 62 of 62 checks match on both hosts. |

- Since WP3-31 a thread writes the saves. A scripted session in Dolphin changed the music volume, finished a Time Trial and left the game. All files were on the SD image, and a second boot raced against the ghost. With SD writes that fail, the log says `cannot save`, the race goes on and the exit does not hang.
- A replay (`autoplay.dmo`) gets no card and no settings, because a recording starts from its own state.
- Live play now uses Ship3out's Options pages. G cannot draw the retail Audio Setup page and stopped there. The rows that do nothing on the Wii are hidden.
- G sends the rows of the setup pages in the pause menu as `LinkMenu` glyphs. `src/wii/menu_text.c` draws them since WP3-26; before that they were invisible.
- USB is not tested, because the smoke has only an SD card. Nothing is tested on hardware.

## Mesa version

The Dolphin image pins `mesa-vulkan-drivers` to 24.0.5. With Mesa 25.2.8, lavapipe reached about 260,000 memory maps of 4 KB at race1's G frame 1263. That is the kernel's `vm.max_map_count`, so the next `mmap` failed and Dolphin crashed. With 24.0.5 the replay stays near 1,600 maps.
