# Wii memory budget

The Wii has two main memory areas. MEM1 is 24 MB and holds the program. MEM2 is 64 MB and holds bulk data. In Dolphin, the lowest free space measured is **1134 KB in MEM1**, at 60 Hz, and **2655 KB in MEM2**. PAL 576i leaves 360 KB less in MEM1. This page says where to put new data and how to measure what it costs.

KB here is 1024 bytes, as in the log, and MB is 1024 KB.

## How much is free

MEM1 free falls during a race and is lowest at or near the finish. These are full one-player races in Dolphin with 12 ships, at 60 Hz, with the profile build:

| Track | Lowest MEM1 free |
|---|---|
| Altima VII | 1134 KB |
| Arridos IV | 1262 KB |
| Porto Kora | 1291 KB |
| Terminal | 1317 KB |
| Gare d'Europa | 1815 KB |

The first four are the tightest tracks, measured on builds of 2026-12-20. Gare d'Europa's figure comes from a later build of that day, which left 30 KB less MEM1 free there than the earlier ones. A longer race could leave less, and was not measured.

PAL 576i leaves less. Each track measured in both modes on one build had 360 KB less than at 60 Hz. Only Gare d'Europa was measured to the finish with 12 ships on PAL: 1485 KB, on a build that left 1845 KB at 60 Hz. If Altima VII also loses 360 KB, it has about 774 KB on PAL. That is an estimate, not a measurement.

Two players race with 4 ships, and leave more:

| Track | MEM1 free at the finish, 60 Hz | MEM1 free at the finish, PAL 576i |
|---|---|---|
| Gare d'Europa | 2896 KB | not measured |
| Sagarmatha | 2777 KB | not measured |
| Porto Kora | 2599 KB | 2239 KB |
| Stanza Inter | 2378 KB | 2018 KB |

The horizontal and the vertical split give the same numbers.

MEM2 free is 2655 KB in the profile build and 3711 KB in the normal build, for one or two players. The difference is `profile_rows`, which only the profile build has.

## Where to put new data

- **A small static** needs nothing: it goes to MEM1.
- **A large static** goes to MEM2. Add its section, `.bss.NAME`, to `.mem2` in [`wiipout3.ld`](../../src/wii/wiipout3.ld). For a static inside a function, use `.bss.NAME.*`, as `packets` does. The pattern takes every static of that name, in any file. The static must start as zero: the DOL doesn't load MEM2, and `main()` zeroes this range.
- **`malloc`** takes MEM1.
- **The host thread's large buffers**, such as the race scene, go to a fixed 14 MB heap in MEM2, through [`mem2.h`](../../src/wii/mem2.h). Only the host thread may use it. It returns `NULL` when it is full. To send a whole file's `malloc` calls there, build it with the flags that `scene.o` has in [`build.mk`](../../src/wii/build.mk).

## Measure a change

Measure before and after the change, with the same video mode and track. `tools/profile.sh` builds the profile build and plays the same autopilot race each time. It needs Docker, Python and the game data: see [PROFILE.md](PROFILE.md).

1. Run a tight track, in a POSIX shell such as Git Bash:

   ```sh
   PROFILE_VIDEO=eurgb60 sh tools/profile.sh altima-vii
   ```

2. Read the memory lines in the log. The next run with the same track and video mode replaces it, so keep a copy.

   ```sh
   grep -a 'WIIPOUT3: mem' build/profile-60/altima-vii.log
   ```

   For PAL 576i, leave out `PROFILE_VIDEO`. The log is then in `build/profile/`.

3. Compare the `peak low` values in the `finish` line with those from before the change.

Each phase prints one line:

```
WIIPOUT3: mem PHASE MEM1 free N KB (peak low N KB) MEM2 free N KB (peak low N KB) heap N KB G stack used N KB
```

- The phases are `start`, `menu` (the first menu), `race` (each race start), `race+1200` (1200 game frames after the first race starts), `finish` (the race ends) and `end` (the game stops). Only the profile build prints `finish`.
- `peak low` is the lowest free space sampled so far.
- `MEM1 free` adds the space that the heap hasn't reached to the free bytes inside it, so one allocation of that size can still fail.
- `MEM2 free` is what no static, pool or heap has taken. At `start` it still includes the 12 MB that the GX pool takes later, so use the lines from `race` on. It doesn't show how full the 14 MB heap is.
- `heap` is the `malloc` memory in use, all in MEM1.
- `G stack used` is the most that the G thread's 256 KB stack has used so far.

On a Wii, use a build with `WII_DEBUG=1`. It writes the same lines to `apps/wiipout3/wiipout3.log`, on the drive that has the game data. It prints no `finish` line. After the race, press HOME to leave the game, then read `peak low` in the `end` line.

For the size of each static, read the linker map next to the DOL, such as `build/wii/wiipout3.elf.map`. In the build of 2026-12-21, the program and its statics take 4.8 MB of MEM1, and the MEM2 statics take 24.1 MB.

## What is in MEM1

These are the larger statics and the known heap items. Most of the MEM1 heap is not listed: `heap` in the log gives its total.

| Item | Source | Size | Notes |
|---|---|---|---|
| G game stack | `src/game/game_stack.c` | 4 MB | From the heap. G's game code runs on it. How much it uses is not measured. |
| G's VRAM | `vram`, `src/gpu.c` | 1 MB | With GX, it gets drawn pixels only when the CPU needs them: see [GX_GPU.md](GX_GPU.md). |
| G thread stack | `spawn()`, `src/wii/main.c` | 256 KB | From the heap. 26 KB used in every race measured. |
| Bluetooth packet pool | `memb_mem_pool_pbufs`, libogc's `libbte` | 201 KB | |
| Decoded scene | `scene`, `src/wii/scene_view.c` | 150 KB | Its large parts are in the 14 MB heap. |
| libogc main stack | `s_mainStack`, libogc | 128 KB | |
| FLAC decoder | dr_flac, `src/wii/music_stream.c` | about 100 KB | From the heap. |
| Draw queues | `draws`, `src/gpu.c` | 2 x 70 KB | One for G and one for Classic. |
| SPU ring | `ring`, `src/spu.c` | 64 KB | Audio for each frame. |
| Sound output ring | `ring`, `src/wii/audio_out.c` | 32 KB | 8192 stereo frames. |
| libogc exception stack | `s_excptStack`, libogc | 16 KB | |

## What is in MEM2

| Item | Source | Size | Notes |
|---|---|---|---|
| Host heap | `heap`, `src/wii/mem2.c` | 14 MB | The host's copy of the race scene, with Classic's 1 MB VRAM. Also the window's two 1 MB picture textures and the menu text. |
| GX GPU pool | `src/wii/gpu_gx.c` | 12 MB | Taken at the first GX draw. Four held copies and a staging buffer (660 KB each), a 128 KB TLUT ring, and texture pages. |
| G game state | `game`, `src/game/machine_main.c` | 6.79 MB | When it was in MEM1, only 52 KB of MEM1 was free at the menu. |
| Scene mesh cache | `sent_meshes`, `src/game/scene_record.c` | 6.79 MB | |
| G's VRAM colour shadow | `vram_hi`, `src/gpu.c` | 1.5 MB | 24-bit copy of VRAM, used only with the `COLOUR_TRUE` setting. |
| Classic's VRAM colour shadow | `vram_hi`, `src/gpu.c` built as `classic_raster.o` | 1.5 MB | As above, for Classic. |
| Scene VRAM mirror | `mirror`, `src/game/scene_record.c` | 1 MB | VRAM copy for the scene protocol. |
| Semantic write buffer | `sn`, `src/game/semantic_native.c` | 1 MB | |
| MDEC fifo | `fifo`, `src/game/mdec.c` | 1 MB | Movie decoder input. |
| Trial file | `trial_file`, `src/wii/file_writer.c` | 1 MB | A finished Time Trial until the save thread has written it. Holds about 11 minutes of race. |
| SPU RAM | `ram`, `src/spu.c` | 512 KB | |
| SPU write log | `spu_writes`, `src/game/machine_main.c` | 512 KB | Each frame's SPU writes, for the host. |
| Stream audio ring | `audio`, `src/game/str.c` | 512 KB | CD-XA audio for movies. |
| Music ring | `music_ring`, `src/wii/music_stream.c` | 512 KB | Decoded music that the worker writes and G reads. |
| Memory card images | `card_images`, `card_copy`, `src/wii/file_writer.c` | 384 KB | Both cards, and the copy that the save thread writes. |
| Semantic owner rows | `owners`, `src/game/semantic_native.c` | 360 KB | |
| Scene point revisions | `ship_scene_point_revision`, `src/game/scene_record.c` | 256 KB | |
| Race packets | `packets`, `src/game/game_race_loop.c` | 256 KB | Draw packets. |
| Sector fifo | `fifo`, `src/game/str.c` | 128 KB | |
| Music worker stack | `worker_stack`, `src/wii/music_stream.c` | 128 KB | dr_flac's open keeps a 66 KB struct on it. |
| Output list packets | `packets`, `src/game/output_list_render.c` | 32 KB | Draw packets. |
| Movie sound fifo | `fifo`, `src/wii/movie_sound.c` | 32 KB | |
| Save thread stack | `writer_stack`, `src/wii/file_writer.c` | 32 KB | |
| GPU command fifo | `fifo`, `src/gpu.c` | 2 x 128 bytes | Here only because the `.bss.fifo` pattern takes it. |
| Profile rows | `profile_rows`, `src/wii/profile.c` | 1056 KB | Profile build only. |
