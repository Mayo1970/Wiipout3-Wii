# Check the Wii build in Dolphin

These scripts build the Wii port and run it in the Dolphin emulator, with no window and no Wii. Choose one by what you changed:

| You changed | Run | Game data | Time |
|---|---|---|---|
| Anything | [Boot check](#boot-check) | No | 1 minute |
| Loading or the race | [Race check](#race-check) | Yes | A few minutes |
| Drawing | [Renderer check](#renderer-check) | Yes | 8 minutes |
| Controls | [Input check](#input-check) | Yes | 5 minutes |
| Code that depends on byte order | `sh tools/endian_check.sh`: see [PORT_MAP.md](PORT_MAP.md#byte-order). It doesn't use Dolphin. | Yes | 10 minutes |

The times are approximate, from one PC with the Docker images already built.

No script checks [sound, movies or saves](#sound-movies-and-saves). Dolphin doesn't model the speed of a real SD card or memory, so a pass doesn't show that the port is fast enough on a Wii. For the port's speed, see [PROFILE.md](PROFILE.md).

## Before the first run

- Install Docker. Run every command from the root of the repository. On Windows, use Git Bash.
- Expect a long first run: it builds a Docker image, and compiles Dolphin from source for it.
- For every check except the boot check, first make the game data from your disc image, the PAL WipEout 3 Special Edition (SCES-02845), as CUE/BIN or CHD. The checks look for the result in `build/datatool/assets`:

  ```sh
  sh tools/data_tool.sh IMAGE
  ```

## Boot check

```sh
sh tools/dolphin_smoke.sh
```

`SMOKE PASS` means that the Wii program, `boot.dol`, builds, boots, sets a video mode and logs `WIIPOUT3: data missing`, and that the script found no error in the log. The SD image has no game data, so the game itself never starts.

A `SMOKE FAIL` line gives the reason:

- `Wii build failed`: read `build/wii-smoke/build.log`.
- `TIMEOUT` or `Dolphin stopped before marker`: the log text that ends the run never came. Read the end of `build/wii-smoke/dolphin.log`.
- `log:` and a line of text: that line is the first error in `build/wii-smoke/dolphin.log`.

## Race check

This plays a recording of a race and stops 1200 frames after the race starts:

```sh
SMOKE_ASSETS=build/datatool/assets SMOKE_DEMO=tests/demos/race1.dmo \
SMOKE_MARKER='WIIPOUT3: mem race+1200' TIMEOUT=600 sh tools/dolphin_smoke.sh
```

`SMOKE PASS` means that the race got that far with no error found in the log. It says nothing about the picture. Failures read as in the boot check.

Unless you take [screenshots](#screenshots), set `SMOKE_MARKER` whenever you set `SMOKE_ASSETS`. Without it the script waits for `data missing`, which never comes when there is data, and the run times out.

To play the recording to its end, use `SMOKE_MARKER='WIIPOUT3: replay done'` and a higher `TIMEOUT`. A GX build doesn't check the recording's pictures, so a pass doesn't mean that they matched.

### Screenshots

```sh
SMOKE_SHOTS=1 SMOKE_ASSETS=build/datatool/assets SMOKE_DEMO=tests/demos/race1.dmo \
TIMEOUT=1200 sh tools/dolphin_smoke.sh
```

This saves the menu and the race as PNG files in `build/wii-smoke/shots/`. It needs no `SMOKE_MARKER`: the run ends after the last shot. `SMOKE_SHOT_LIST` chooses other frames.

## Renderer check

```sh
sh tools/renderer_check.sh
```

This plays `tests/demos/race1.dmo` twice: in Dolphin, and in a container with `wiipout3-replay`, which draws the desktop Classic picture. It compares 11 shots at the same G frames. G is the game's own code, and G frames are its own frame count.

A pixel is off when a channel differs by more than 24 after RGB565 rounding. A shot fails when more than 2% of its pixels are off. A pass ends with `RESULT: every shot matches the desktop Classic picture`.

If it fails:

- A shot is over the limit: open `build/render/diff/NAME.png`. It shows the reference, the Wii picture and the difference side by side. [GX_GPU.md](GX_GPU.md) lists the edge, texel and dither differences to expect.
- `the Wii shot other G frames or sizes`: compare `build/render/ref-shots.txt` with `build/render/wii-shots.txt`.
- The reference fails: read `build/render/ref-build.log`, then `build/render/ref-replay.log`.
- `SMOKE FAIL`: read it as in the boot check. `TIMEOUT` defaults to 3600 seconds here.

A pass doesn't cover every picture of a race:

- Every screenshot build, here and with `SMOKE_SHOTS=1`, draws only the scenes that G makes. The normal build also draws pictures in between two of G's updates. No script shows those, so check them by eye.
- With GX, race pictures are drawn only in the 60 frames before each shot, because Dolphin's software Vulkan driver leaks memory with each one. To check another part of the race, choose shots there with `RENDER_SHOTS`.

Compare your result with these, from the last full run with GX. The differences were at edges, in texels and in dither. No polygon was missing or misplaced.

| Shot of `race1.dmo` | G frame | Pixels off |
|---|---|---|
| SCEE screen | 100 | 0.00% |
| Psygnosis logo | 375 | 0.00% |
| Main menu | 420 | 0.32% |
| Ship select | 460 | 0.25% |
| Race, grid | 600 | 1.75% |
| Race, first lap | 1100, 1700, 2100, 2500, 3000 | 1.08%, 1.33%, 0.75%, 0.66%, 0.82% |
| Race, final lap banner | 3600 | 1.42% |

| Two-player split | Pixels off, G frame 2000 | Pixels off, G frame 2400 |
|---|---|---|
| Horizontal | 0.69% | 1.28% |
| Vertical | 0.61% | 1.11% |

To check something else:

- `SMOKE_GX=0` checks the software rasteriser instead of GX.
- `RENDER_DEMO` and `RENDER_SHOTS` choose another recording and its `NAME@FRAME` shots. For the two-player recordings, `tests/demos/wii-split-*.dmo`, use shots from frame 2000 on. Before that, the music title banner runs on the real clock, so it doesn't match.
- `WIIPOUT3_ASSETS` names another data folder, as a path in the repository. This script ignores `SMOKE_ASSETS`.

## Input check

```sh
sh tools/input_smoke.sh
```

This presses buttons on Dolphin's emulated controllers, in the menus and in a race, and checks the input that the game gets. It covers the sideways Wii Remote and its tilt, the Nunchuk, the Classic Controller and the GameCube pad, but not every direction of every stick and D-pad. It also checks the pause menu, and swapping an extension while a button is held.

There are three runs. `INPUT_RUNS='1 2'` leaves out the last:

- `1`: the Wii Remote is player 1 and the GameCube pad is player 2.
- `2`: the other way around.
- `split`: a two-player race, with the controllers as in `1`.

A pass ends with `INPUT SMOKE PASS`. A failed check prints a `FAIL` line with the last input that the game got, and the run goes on. A run that can't go on stops with `INPUT FAIL:` and the reason. The files are in `build/input-smoke/`: `build.log`, and for each run its results in `playerRUN.txt` and Dolphin's log in `playerRUN.log`. `SMOKE_ASSETS` names another data folder, as a path in the repository.

## Sound, movies and saves

All three are confirmed to work on a real Wii. After a change to one of them, test it by hand. A run with a recording opens no memory card and no settings, so a pass in the race check or the renderer check says nothing about saves.

For sound, run the race check and look in `build/wii-smoke/dolphin.log` for this line, logged every 500 fields:

`WIIPOUT3: audio queue MIN-MAX frames, U underruns, C clipped, P Hz, music M starved`

An underrun is a gap in the sound. Loading causes some. A recording plays in mono, and live play starts in stereo. To hear the sound, add `-C Dolphin.DSP.DumpAudio=True` to the main `dolphin-emu-nogui` command in `tools/dolphin_smoke.sh`, and copy the WAV file out of `/tmp/user` before the container ends.

### Past results in Dolphin

These are from single tests, for comparison with yours:

- **Sound:** `race1.dmo` had no underrun in the race, in PAL 576i and NTSC 480i. A live race had one, in its first seconds.
- **Movies:** all five played at full speed in PAL 576i and NTSC 480i, with no underrun. This was a temporary build that also played the two ending movies at boot. Each movie showed all its pictures but one. A picture has 40 ms, and reading, decoding and upload took 10.5 to 12.5 ms of it. PSYGLEED, the second logo, is silent by design.
- **Saves:** the language, music volume, player name and Time Trial ghost were still there after a restart. When writes to the SD card failed, the log said `cannot save` and the race went on. USB was not part of these tests.

## Options of dolphin_smoke.sh

| Variable | Use |
|---|---|
| `SMOKE_ASSETS`, `SMOKE_DEMO` | The data folder, and a `.dmo` recording to play, as paths in the repository. |
| `SMOKE_MARKER` | The log text that ends the run. The default is `WIIPOUT3: data missing`, or `WIIPOUT3_SHOT done` with `SMOKE_SHOTS=1`. |
| `TIMEOUT` | How long to wait for that text once Dolphin starts, in seconds. The default is 120. |
| `SMOKE_SHOTS=1` | Takes screenshots. Needs `SMOKE_ASSETS`. |
| `SMOKE_SHOT_LIST` | `NAME@FRAME` items, at G frames. The default is `menu@429 race@1085`. |
| `SMOKE_SHOT_RAW=1` | With `SMOKE_SHOTS=1`, saves the Wii's frame buffer at its own size, with no aspect scaling, border or filter. |
| `SMOKE_VIDEO` | `ntsc` (480i), `ntsc-p` (480p), `pal` (576i) or `eurgb60` (480i). Unset, Dolphin uses EURGB60 480i. |
| `SMOKE_ASPECT` | `4:3` or `16:9`. Unset, Dolphin uses 16:9. |
| `SMOKE_GX=0` | Builds the software rasteriser instead of GX. |
| `DOLPHIN_IMAGE` | Another Docker image tag. `renderer_check.sh`, `input_smoke.sh` and `profile.sh` take it too. |

## Keep the Mesa version

[The Dolphin image](../../tools/dolphin_docker/Dockerfile) pins `mesa-vulkan-drivers` to 24.0.5. With 25.2.8, Dolphin crashed in `race1.dmo` at G frame 1263: its software Vulkan driver reached the kernel's limit on memory maps. If you raise the version, run the renderer check to its end.
