# Wii port map

The Wii port is a homebrew program, `boot.dol`, built with devkitPPC and libogc. It runs the same game code as Ship3out, the desktop build. The code in [`src/wii/`](../../src/wii/) takes the place of the desktop's window: it handles the picture, sound, controllers and saves.

## Terms

| Term | Meaning |
|---|---|
| G | The game, as the source calls it. |
| Host | The code around G. It asks G for each field and presents the result. |
| Field | One step of the game: 20 ms, as on a PAL PlayStation. |
| Ask, reply | What the host sends G for a field, and what G sends back. |
| PSY-Z | The library in `third_party/psyz` that stands in for the PlayStation's own libraries. |
| Classic | The Ship3out renderer that draws races on the Wii. |

## How it fits together

### Threads

| Thread | What it does | Code |
|---|---|---|
| Main | Runs the host: input, video, sound output, HOME, reset and power. | `main.c`, `host.c` |
| G | Runs the game, from `machine_g_main()`. | `spawn()` in `main.c` starts it |
| Music worker | Decodes music into a ring that G reads. | `music_stream.c` |
| Save thread | Writes memory cards, Time Trial files and settings. | `file_writer.c` |

The main thread and G take turns. Each blocks in `handoff.c` while the other runs. Data is copied straight from one side's buffer to the other's, except a race scene: the host reads that in G's own buffer, and must finish with it before it sends the next ask. They also share GX, the Wii's graphics hardware, in turn: G draws only between reading an ask and sending its reply.

G has a thread of its own so that `machine_g_main()` and the link protocol stay as they are on the desktop. With one thread, G would have to call the host from inside a transfer.

G's own code runs on a second stack inside its thread: 4 MB, from `src/game/game_stack.c`, which swaps between the two.

There are no raster worker threads, because the Wii's CPU has one core.

### One field

1. `exchange()` in `host.c` fills an ask with the controller state and settings, and sends it. Around a race, it also asks for the scene.
2. G runs one field. Outside a race, its PlayStation drawing commands go through `src/gpu.c` to `gpu_gx.c`, which draws them with GX. In a race, G records the scene instead.
3. `receive_reply()` in `host.c` reads the reply. Sound goes to `audio_out.c`, and a race scene goes to `scene_view.c`.
4. Outside a race, `host_present()` in `main.c` shows G's picture. In a race, `host_frame_wait()` calls `draw_between_fields()`, which draws the scene with Classic, once per vsync, at points in time between two fields.
5. Outside a race, `host_frame_wait()` waits for vsyncs until the next field is due. In a race, the drawing in step 4 sets the pace. G itself never waits on real time.

This is the default build. A `WII_GX=0` build draws everything with the software rasteriser in `src/gpu.c`, and shows G's own picture in races too.

## Where to make a change

These files are in `src/wii/`, unless a path is given.

| To change | Start at |
|---|---|
| Startup, exit, or where the game data is found | `main.c` |
| When pictures are drawn, or how the game keeps time | `host_frame_wait()` and `draw_between_fields()` in `main.c` |
| What the host asks G for, or how it reads the reply | `exchange()` and `receive_reply()` in `host.c` |
| Which settings G's menus offer | `live_settings()` and `take_options()` in `host.c` |
| Controllers | `input.c` |
| Picture size, border or filtering on the TV | `video.c` |
| Text in the menus | `menu_text.c` |
| How PlayStation drawing becomes GX drawing | `gpu_gx.c`: see [GX_GPU.md](GX_GPU.md) |
| How a race is drawn | `scene_view.c`, then `src/scene/` and `src/classic/` |
| Sound output | `audio_out.c` |
| Movie sound | `movie_sound.c` |
| Music decoding | `music_stream.c`. It plays only 16-bit stereo FLAC at 44.1 kHz. |
| How music files are found | `music_files.c`. Its functions for linked folders and for copying files are stubs. |
| Memory cards, Time Trial files or settings | `saves.c`, and `file_writer.c` for the thread that writes them |
| Reading `wiipout3.evil` | `evil.c` |
| What goes in which memory | `wiipout3.ld` and `mem2.c`: see [MEMORY.md](MEMORY.md) |
| Timing or memory measurements | `profile.c` and `mem_report.c`: see [PROFILE.md](PROFILE.md) and [MEMORY.md](MEMORY.md) |
| The SDL helpers that shared code uses | `shim/` |
| Build options or the list of files | `build.mk` |
| The game itself | `src/game/` |

A new file for the host needs a rule in `build.mk` and an entry in `WII_WINDOW_OBJS`. If `host.c` calls it, add it to `REPLAY_HOST_OBJS` too: the endian check below links `host.c` without the Wii-only files.

## Build, run and check

1. Build from the root of the repository, in a POSIX shell such as Git Bash. This needs Docker.

   ```sh
   tools/docker-make.sh wii
   ```

   The result is `build/wii/boot.dol`. With devkitPro installed, `make wii` builds it without Docker.

2. Put `boot.dol` in `apps/wiipout3/` on an SD card or USB drive. Put `wiipout3.evil`, or the `assets` folder, next to it.

3. If something fails, build with `WII_DEBUG=1` and copy `build/wii-debug/boot.dol` instead. When the game finds its data, it writes `wiipout3.log` next to that data.

The `wii-dist` make target collects `boot.dol`, its icon, metadata and licence in `dist/apps/wiipout3/`.

To test without a Wii:

| To check | Use |
|---|---|
| That it boots and draws in Dolphin | `sh tools/dolphin_smoke.sh`: see [SMOKE.md](SMOKE.md) |
| That the picture agrees with the desktop's Classic picture | `sh tools/renderer_check.sh`: see [SMOKE.md](SMOKE.md) |
| Controllers, from the menus into a race | `sh tools/input_smoke.sh`: see [SMOKE.md](SMOKE.md) |
| Speed | `sh tools/profile.sh`: see [PROFILE.md](PROFILE.md) |
| That G's pictures match a recording at its checkpoints, on a little-endian and a big-endian CPU | `sh tools/endian_check.sh` |

The endian check builds `wiipout3-replay`, which runs `host.c` and G on POSIX threads. It replays `tests/demos/race1.dmo` and compares the hash of the picture at each checkpoint.

A Wii build plays `autoplay.dmo` if it is next to the game data. The replay starts without memory cards or saved settings. A GX build doesn't check the recording's pictures, because their hashes are of the software rasteriser's exact pixels.

## Rules for shared code

Code outside `src/wii/` is also built for other systems.

- **Mark Wii code with `__wii__`**, which the compiler defines. Keep each block small and apart from the code around it. `grep -rn __wii__ src include third_party` finds the existing ones.
- **Change the reply in both hosts.** `host.c` reads it in the same order as the desktop's `src/main.c`.
- **Keep `-ffp-contract=off`.** The physics must match the x86-64 build bit for bit. Without this flag, the compiler can use the Wii CPU's fused multiply-add, which rounds differently. The Makefile sets it for every build.
- **Expect 4-byte pointers and `long`**, as in the web build.
- **Don't use `_Atomic uint64_t`.** The toolchain has no `libatomic`, so it doesn't link.
- **Use `stat` and `dirent` for files.** They work on the SD card and USB drive through libfat. `file_replace.h` and `temp_file.h` have Wii branches for replacing a file.
- **Don't rely on environment variables.** Nothing sets them on the Wii except the port itself: `host_run()` sets `SHIP3OUT_PADS`. `saves_open()` sets the paths of the cards and Time Trial files, and `SHIP3OUT_CARD_AUTO`, which makes G load and save the card by itself. The other `SHIP3OUT_*` developer switches are off.

## Byte order

The Wii is big-endian. The PlayStation's data and the desktop are little-endian, so code that reads a word from bytes, or bytes from a word, can work on the desktop and fail here. PSY-Z's `platform.h` selects `PLATFORM_BE` for the Wii.

Take care in these places:

| Code | What depends on byte order |
|---|---|
| Loaders in `resources.a`, such as `model_loader`, `texture_unpack` and `circuit_*` | Little-endian records from the disc files. |
| `mdec.c`, `str.c` in `src/game/`; `src/psyz/vlc_decode.c` | Movie sectors and the VLC bitstream, read as little-endian words. |
| PSY-Z's libgpu | Packet tags are bitfields (`addr:24`, `len:8`), and colour bytes are read as words. |
| PSY-Z's libgte | `SVECTOR` and `CVECTOR` cast to words. |
| `gpu_queue.c`, `gpu_backend.c`, `display_env.c` in `src/psyz/`; `src/gpu.c` | GP0 drawing packets, and VRAM as 16-bit pixels. |
| `scene_submit.c`, `grid_primitives.c`, `game_movie.c`, `circuit_laps.c` in `src/game/` | Byte buffers cast to words. |
| `winding_swap_*`, `object_recolour` in `src/game/` | Colour and UV bytes swapped inside words. |
| `byte_swap16.c`, `byte_swap32.c`, `byte_reverse4.c` in `src/game/` | The game's own helpers, written for a little-endian CPU. |
| `src/psyz/card.c`, `src/game/time_trial.c` | Save files, which stay little-endian so that desktop Ship3out can read them. `save_order.h` has the helpers. |
| `src/psyz/pad.c` | Controller reply bytes. |
| `spu_*.c`, `cd_stream*.c`, `cd_mix.c` in `src/psyz/`; `src/spu.c` | `spu_state_*` data and XA sectors. |
| `src/demo.c` | `.dmo` recordings. |

After a change here, run `sh tools/endian_check.sh`. It compares only pictures, so it can miss a fault in the sound or in the save files.

## What the build links

### Game code

G comes from these archives, which the Makefile lists in `GAME_MAIN_LIBS`:

| Archive | Contents |
|---|---|
| `game.a` | Racers, weapons, HUD, effects, AI, recordings |
| `game-main.a` | Game entry, frontend, race loop, music, movies |
| `resources.a` | File loaders, circuits, textures, models, text |
| `loading-screen.a` | Loading screens |
| `model-instances.a`, `graphics.a`, `renderer.a`, `math.a`, `heap.a` | Scene submission, renderer, GTE maths, game heap |
| `camera.a`, `effect-construction.a` | Cameras, effect setup |
| `backdrop.a`, `billboards.a`, `event-*.a`, `events.a` | Backdrops, billboards, scripted events |
| `sound-game.a`, `sound-state.a`, `sound-reverb.a`, `sound-init.a` | Game sound |
| `spu-common.a`, `spu-voice.a`, `cd-stream.a` | SPU voices and transfers, CD stream |
| `game-movie-core.a`, `vlc.a` | Movie decoding |
| `psyz.a` | PSY-Z, and `src/gpu.c` |

`WINDOW_G_OBJS` adds the objects that G needs from outside those archives: `machine_main.c`, `game_stack.c`, `semantic_native.c` and `dr_flac_impl.c`. The host and G share one copy of `src/spu.c`, `src/log.c`, `src/semantic_registry.c` and `src/demo.c`.

Classic uses a second build of `src/gpu.c`, `classic_raster.o`, with a VRAM of its own.

### What is left out

| Not in the Wii build | Why |
|---|---|
| `src/main.c`, `src/cli.c` | The desktop's window and command line. The Wii has `main.c` and `host.c`. |
| `src/config.c` | `saves.c` keeps the settings. |
| `src/link_pipe.c` | `handoff.c` replaces it, without its 4 MB ring. |
| `src/game/music_decode.c`, `music_source.c` | `music_stream.c` and `music_files.c` replace them. |
| `src/host_input.c`, `src/touch_pad.c`, `src/menu_touch.c` | SDL input. The Wii has `input.c`. |
| `src/osd.c`, `src/menu_ink.c`, `src/shot_png.c` | SDL overlays and screenshots. |
| `src/r/` | The Remastered renderer. The Wii has only Classic. |
| `src/emulator/`, `src/semantic.c`, `src/semantic_guest.c` | The emulated machine, E, and its comparison with G are desktop tools. |
| `src/disc_import.c`, `disc_zip.c`, `disc_setup.c`, `disc_source.c`, `music_setup.c`, `flac_encode.c`, `deps/chdr` | Disc import runs in the PC data tool. |
| `src/dev.c`, `src/game/machine_process.c` | The POSIX developer channel and machine processes. |
| `src/game/raster_worker.c` | A thread pool for CPUs with more than one core. `raster_worker_stub.c` replaces it. |
| `src/update/` | The Wii build has no updater. |
| `src/video.c` | An offline video tool. |

The Wii build can't play race recordings from inside the game: when G asks for one, `host.c` discards its name.
