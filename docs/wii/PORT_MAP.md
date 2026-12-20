# Wii port map (WP3-8)

This map lists every unit that the Wii build links, its dependencies on SDL, POSIX, threads and byte order, and the thread model. It fixes the source list for the Wii target. Later tasks (WP3-9, WP3-11, WP3-12, WP3-14, WP3-20, WP3-22) work from it.

Survey date: 2026-12-16, on `master` at 13f00e8. Toolchain: `devkitpro/devkitppc:20261102`.

## 1. How the map was made

1. `make` expanded the Switch link set (`WINDOW_OBJS`, `WINDOW_G_OBJS`, `GAME_MAIN_LIBS`) with `CC=powerpc-eabi-gcc`.
2. A probe build compiled the G side (`GAME_MAIN_LIBS` and `WINDOW_G_OBJS`) for Broadway (`-mrvl -mcpu=750 -meabi -mhard-float`, `-O0`) in Docker with `make -k`.
3. Result: 656 of the 661 G-side sources compile for PowerPC as they are. Five fail (section 4.1).
4. `nm` compared the undefined symbols of all objects with the symbols in `libc.a`, `libsysbase.a`, `libm.a` and `libogc.a` (section 4.2).

Compiler facts for the Wii target (`powerpc-eabi-gcc -mrvl`):

| Macro / size | Value | Effect |
|---|---|---|
| `__wii__`, `HW_RVL` | 1 | Use `__wii__` for Wii blocks in shared code. |
| `__BYTE_ORDER__` | big-endian | PSY-Z `platform.h` selects `PLATFORM_BE`. |
| pointer, `long` | 4 bytes | Same as the wasm32 web build, which already works. |
| 64-bit atomics | no `libatomic` | `_Atomic uint64_t` does not link (see `raster_worker.c`). |

## 2. Thread model (AC2)

**Decision: two libogc threads, the Switch shape.**

1. The main thread runs the Wii window loop (`src/wii/`): video, GX present, input, audio output, HOME and power handling.
2. G runs `machine_g_main()` on a second thread, with a `MachineLink` over `src/wii/handoff.c`, which copies straight from the writer to the reader. G's game code runs on its own stack inside that thread (`game_stack.c`).
3. Both threads have the same priority. They hand over at blocking `handoff` calls, so no thread spins.
4. There are no raster workers. Broadway has one core; `gpu.c` rasterises serially. Since WP3-16, G's `gpu.c` draws with GX (`src/wii/gpu_gx.c`, see [GX_GPU.md](GX_GPU.md)); G and the window share the GX FIFO in turn, because G only draws between reading an ask and sending its reply.

Reasons:

1. `machine_g_main()`, the link protocol, demos and capture hashes stay as they are. Only the transport and the window change.
2. G is paced by the window's field requests (a virtual clock, `ship_psyz_advance_to`). It never waits on wall time, so two threads on one core do not lose frames to sleeps.
3. The one-thread option needs G turned inside out (the window called from inside `transfer`). That is a large change to upstream code for a small gain: one context switch per handover.

Costs to watch in WP3-11 and WP3-29: the copy of the scene stream and PCM through the ring buffers, and two stacks (G thread stack and the 4 MB game stack).

## 3. Source list for the Wii target (AC3)

The Wii build links three groups. Make variables are named so that the list follows upstream changes.

### 3.1 G (game machine)

All of `GAME_MAIN_LIBS`, built with `GAME_GRAPHICS_CFLAGS` and the Makefile's forced `-ffp-contract=off -fno-math-errno`:

| Archive | Units | Contents |
|---|---|---|
| `game.a` | 352 | game runtime: racers, weapons, HUD, effects, AI, recordings |
| `resources.a` | 81 | file loaders, circuits, textures, models, text resources |
| `sound-game.a`, `sound-state.a`, `sound-reverb.a`, `sound-init.a` | 61 | game sound on the PSY-Z SPU |
| `game-main.a` | 24 | game entry, frontend, race loop, music, movies |
| `loading-screen.a` | 21 | loading screens |
| `psyz.a` | 20 | PSY-Z: libgpu, libgte, kernel, pad, card, CD mix, GPU queue, `src/gpu.c` |
| `camera.a`, `effect-construction.a` | 38 | cameras, effect setup |
| `model-instances.a`, `graphics.a`, `renderer.a`, `math.a`, `heap.a` | 46 | scene submit, renderer, GTE math, game heap |
| `backdrop.a`, `billboards.a`, `event-*.a`, `events.a` | 26 | backdrops, billboards, scripted events |
| `spu-common.a`, `spu-voice.a`, `cd-stream.a` | 10 | SPU voices and transfer, CD stream |
| `game-movie-core.a`, `vlc.a` | 3 | MDEC, STR, VLC (FMV) |

Plus the window-G objects (`WINDOW_G_SRCS`): `machine_main.c`, `game_stack.c`, `semantic_native.c`, `dr_flac_impl.c`. **Not** `raster_worker.c` (section 2, item 4).

Plus the shared host objects that G calls: `src/spu.c`, `src/log.c`, `src/semantic_registry.c`, `src/demo.c`, and `video_preset()` from `src/config.c`.

### 3.2 Window (Wii)

| Unit | Use on Wii |
|---|---|
| `src/wii/*.c` (new) | window loop, video, GX present, input, audio out (`audio_out.c`, WP3-20), movie sound (`movie_sound.c`, WP3-21), files, lifecycle (WP3-12, WP3-14, WP3-18, WP3-20, WP3-21) |
| `src/wii/handoff.c` | in-memory link to G, without the 4 MB ring of `src/link_pipe.c` (WP3-30) |
| `src/wii/file_writer.c` | save thread: card images, trial files and settings (WP3-31) |
| `src/scene/scene.c` | decodes G's scene stream for Classic |
| `src/classic/classic_{present,models,circuit,sky}.c` | Classic present |
| `src/gpu.c` as `classic_raster.o` (`-DSHIP_CLASSIC_RASTER`) | draws G's recorded race scenes with GX, once per vsync (WP3-30) |
| `src/config.c` | settings file, `video_preset()` |
| `src/spu.c`, `src/log.c`, `src/semantic_registry.c`, `src/demo.c` | shared with G (one copy) |

### 3.3 Excluded

| Excluded | Why |
|---|---|
| `src/main.c`, `src/cli.c` | SDL desktop window; the Wii has its own main loop |
| `src/r/*` (Remastered, SDL_GPU, Vulkan profile) | Classic only |
| `src/emulator/*` (E machine), `src/semantic.c`, `src/semantic_guest.c` | E and the E/G comparator are desktop tools |
| `src/update/*`, `release-update`, `release-http` | no updater on the Wii |
| `src/disc_import.c`, `disc_zip.c`, `disc_setup.c`, `disc_source.c`, `music_setup.c`, `flac_encode.c`, `deps/chdr` | disc import runs in the PC data tool (WP3-10) |
| `src/host_input.c`, `src/touch_pad.c`, `src/menu_touch.c` | SDL input; Wii input is WP3-18 |
| `src/osd.c`, `src/menu_ink.c`, `src/shot_png.c` | SDL_Renderer overlays and screenshots |
| `src/dev.c`, `src/game/machine_process.c` | POSIX dev channel and machine processes |
| `src/game/raster_worker.c` | thread pool for multi-core hosts |
| `src/video.c` | offline video tool |

## 4. Dependencies per unit (AC1)

### 4.1 G units that do not compile for the Wii

| Unit | Dependency | Fix | Task |
|---|---|---|---|
| `machine_main.c` | `disc_import.h` (SDL atomics, mutex) for `disc_image_open()` | Skip the disc-image path under `__wii__`, as under `__EMSCRIPTEN__`. Data comes only from extracted files. | WP3-12 |
| `machine_main.c` | `platform.h` defines `SHIP_PROCESSES` for PowerPC, which pulls in `sys/socket.h`, `sys/wait.h`, `fork` snapshots, signals | Add `__wii__` to the hosts without machine processes in `include/wipe/platform.h`. | WP3-12 |
| `game_stack.c` | `ucontext.h` (newlib has none) | Add a PowerPC EABI stack swap, as for AArch64: save r1, r14–r31, f14–f31, CR and LR. | WP3-12 |
| `music_decode.c` | `SDL_IOStream`, `SDL_AudioStream` (resample and remix) | Use the `FILE` path, as on the web. Read only 44.1 kHz stereo FLAC, which the data tool writes, so no resampler is needed. | Done (WP3-20): `src/wii/music_stream.c` replaces it on the Wii with a dr_flac worker and a ring. No SDL stream. |
| `music_source.c`, `music_playlist.c` | `SDL.h` (paths, folder walk, `SDL_malloc`, `SDL_asprintf`) | `dirent` and `stat` over libfat, and the Wii SDL shim header for the small helpers. | Done (WP3-20): `src/wii/music_files.c` walks the folders with `dirent` and `stat`. `music_playlist.c` is built unchanged. Linked folders and copies stay stubs. |

### 4.2 G symbols the Wii libraries must supply

| Symbol group | Source on Wii | Note |
|---|---|---|
| `pthread_*` | `libsysbase.a` (newlib over libogc LWP) | available for the G thread |
| `opendir`, `readdir`, `closedir`, `stat`, `remove`, `rename` | `libsysbase.a` + libfat devoptab | `card.c`, `time_trial.c`, `recording_browser.c` |
| `clock_gettime` | `libsysbase.a` | `scene_record.c` timing |
| `getenv` | newlib | returns NULL on the Wii; every `SHIP3OUT_*` dev switch is off |
| `__divdi3`, `__fixdfdi` and other 64-bit helpers | `libgcc` | available for the G thread |
| `sysconf(_SC_NPROCESSORS_ONLN)` | none | only `raster_worker.c`, which is excluded |
| `__atomic_*_8` | none | only `raster_worker.c`, which is excluded |

### 4.3 Unit table

S = SDL, P = POSIX beyond newlib, T = threads or atomics, E = byte-order risk (H high, M medium, L low). "—" means none.

| Unit | S | P | T | E | Note |
|---|---|---|---|---|---|
| `src/game` runtime (`game.a`, `camera.a`, `effect-construction.a`, events, backdrop, billboards) | — | — | — | L | in-memory game state; reads loaded data through loader structs |
| `src/game` loaders (`resources.a`: `file_loader`, `model_loader`, `archive*`, `resource_lzss`, `texture_unpack`, `circuit_*`, `droid_load`, `event_data`, `animation_assets`, `font_resources`) | — | `stat` | — | **H** | read PlayStation little-endian records straight from disc files |
| `src/game/file_backend.c` | — | `stat` | — | L | `fread` of whole sectors; no decoding |
| `src/game/scene_submit.c`, `grid_primitives.c`, `game_movie.c`, `circuit_laps.c` | — | — | — | M | raw word casts over byte buffers |
| `src/game/winding_swap_*`, `object_recolour` | — | — | — | M | swap packed colour and UV bytes inside words |
| `src/game/byte_swap16.c`, `byte_swap32.c`, `byte_reverse4.c` | — | — | — | M | game helpers that assume a little-endian host |
| `src/game/machine_main.c` | — | `fork`, signals, sockets (behind `SHIP_PROCESSES`) | link thread | L | see 4.1 |
| `src/game/game_stack.c` | — | `ucontext` | stack swap | — | see 4.1 |
| `src/game/semantic_native.c`, `src/semantic_registry.c` | — | — | — | L | in-process records, same byte order on both ends |
| `src/game/scene_record.c` | — | `clock_gettime` | — | L | builds the scene stream in memory |
| `src/game/music_*.c` | **yes** | `stat`, `dirent` | — | L | see 4.1; FLAC is decoded by dr_flac, which is endian-safe |
| `src/game/time_trial.c`, `recording_browser.c` | — | `dirent`, `stat` | — | **H** | ghost and recording files on SD. Done for ghosts (WP3-22): `save_order.h` keeps the files little-endian. Race recordings are not used on the Wii. |
| `src/game/mdec.c`, `str.c`, `src/psyz/vlc_decode.c` | — | — | — | **H** | STR sectors and the VLC bitstream are read as little-endian words |
| `third_party/psyz` libgpu (`libgpu.h`, `libgpu.c`, `decomp/libgpu/*`) | — | — | — | **H** | `P_TAG` bitfields (`addr:24`, `len:8`) and byte fields (`r0 g0 b0 code`) read as words; bit and byte order flip on big-endian |
| `third_party/psyz` libgte (`libgte.c`, `decomp/libgte/*`) | — | — | — | M | `SVECTOR`/`CVECTOR` word casts |
| `third_party/psyz/.../kernel.c` | — | — | interrupt emulation (no host threads) | — | `ship_psyz_atomic_*` is a counter, not an atomic |
| `src/psyz/gpu_queue.c`, `gpu_backend.c`, `display_env.c`, `src/gpu.c` | — | — | — | **H** | parse GP0 packets and write the 1024×512 VRAM as 16-bit pixels |
| `src/psyz/card.c` | — | `dirent`, `stat` | — | **H** | memory card images on SD. Done (WP3-22): `src/wii/saves.c` prepares them; `file_replace.h` and `temp_file.h` have Wii branches for libfat. |
| `src/psyz/pad.c` | — | — | — | M | pad reply bytes |
| `src/psyz/spu_*.c`, `cd_stream*.c`, `cd_mix.c`, `src/spu.c` | — | — | — | M | 16-bit register writes are native; ADPCM blocks are bytes; `spu_state_*` blobs and XA sectors need checks |
| `src/gte.c` | — | — | — | L | arithmetic only |
| `src/demo.c` | — | `stat` | — | **H** | `.dmo` recordings; the replay check in WP3-9 depends on it |
| `src/log.c` | — | `writev`, `fcntl` | — | — | add `__wii__` to the hosts without `LOG_WRAP`, as the Switch |
| `src/config.c` | **yes** (scancodes, gamepads, base path) | — | — | L | text settings; SDL parts go behind `__wii__` |
| `src/link_pipe.c` | **yes** (`SDL_Mutex`, `SDL_Condition`) | — | mutex, condition | — | port to pthreads from `libsysbase` or to LWP mutex and condition |
| `src/scene/scene.c` | — | — | — | L | in-process scene stream |
| `src/classic/*.c` | `SDL_round`, `SDL_min`, `SDL_max`, `SDL_pow` | — | — | L | Wii SDL shim header (WP3-12) |

High (H) units are the WP3-9 work list. The replay check (`tests/demos/race1.dmo` against `tests/captures.sha256`) covers the loaders, GP0 path, VRAM and SPU together.

## 5. Rules that follow from this map

1. Shared upstream code gets `__wii__` blocks only where section 4 names them. Each block is small and kept apart from upstream logic.
2. The Wii build keeps `-ffp-contract=off` and `-fno-math-errno`. Broadway has fused multiply-add, and physics must match the x86-64 build bit for bit.
3. The Wii make target builds its own object tree (`build/wii/`) and never reuses the desktop `CC`, `CFLAGS` or `SDL_*` values.
