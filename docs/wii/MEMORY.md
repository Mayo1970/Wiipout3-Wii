# Wii memory budget (WP3-11)

The Wii has two main memory areas. MEM1 is 24 MB and holds the program. MEM2 is 64 MB and holds bulk data. The linker script `src/wii/wiipout3.ld` moves the largest statics into MEM2 at 0x90002000. `main()` zeroes that range.

## Method

`src/wii/mem_report.c` prints one line per phase. Free MEM1 is `Arena1Hi - Arena1Lo` plus malloc's free bytes. The sbrk heap grows MEM1 only, because `MALLOC_MEM2` stays 0. Heap in use is the sbrk bump (`Arena1Lo - __Arena1Lo`) minus `fordblks`. `mallinfo()` `arena` and `uordblks` grew past MEM1 on device, so they are not used. The G stack is painted with 0xA5 in `spawn()`. Its used part counts from the low end.

## Items

| Item | Source | Size | Where | Hot or bulk | Why |
| --- | --- | --- | --- | --- | --- |
| G game state | `game` (`ShipGame`), `src/game/machine_main.c` | 6.79 MiB (7118256 B) | MEM2 | Hot, kept in MEM2 | Moving it to MEM1 left 52 KB free at the menu. Below the 4 MB rule. |
| VRAM target | `vram`, `src/gpu.c` | 1.00 MiB (1048576 B) | MEM1 | Hot | The software rasteriser writes here every frame. |
| VRAM colour shadow | `vram_hi`, `src/gpu.c` | 1.50 MiB (1572864 B) | MEM2 | Bulk by size | RGB copy of VRAM. Written on every VRAM store and read by the pixel path. Kept in MEM2 to save MEM1. |
| VRAM fifo | `fifo`, `src/gpu.c` | 128 B | MEM2 | Hot, tiny | Too small to matter. Left with the other GPU statics. |
| SPU RAM | `ram`, `src/spu.c` | 0.50 MiB (524288 B) | MEM2 | Bulk | Sound RAM image. |
| SPU ring | `ring`, `src/spu.c` | 64 KiB (65536 B) | MEM1 | Hot | Per-frame audio ring. Small. |
| SPU write log | `spu_writes`, `src/game/machine_main.c` | 0.50 MiB (524288 B) | MEM2 | Bulk | Per-frame SPU writes for the host. |
| Scene mesh cache | `sent_meshes`, `src/game/scene_record.c` | 6.79 MiB (7114752 B) | MEM2 | Bulk | Asset cache of meshes already sent. |
| Scene VRAM mirror | `mirror`, `src/game/scene_record.c` | 1.00 MiB (1048576 B) | MEM2 | Bulk | Scene cache: VRAM copy kept for the scene protocol. |
| Scene point revisions | `ship_scene_point_revision`, `src/game/scene_record.c` | 256 KiB (262144 B) | MEM2 | Bulk | Asset cache. |
| Semantic write buffer | `sn`, `src/game/semantic_native.c` | 1.00 MiB (1048620 B) | MEM2 | Bulk | Semantic output buffer. |
| Semantic owner rows | `owners`, `src/game/semantic_native.c` | 360 KiB (368640 B) | MEM2 | Bulk | Per-owner table rows. |
| MDEC fifo | `fifo`, `src/game/mdec.c` | 1.00 MiB (1048576 B) | MEM2 | Bulk | Movie decode input. |
| Sector fifo | `fifo`, `src/game/str.c` | 128 KiB (131328 B) | MEM2 | Bulk | Stream sector queue. |
| Stream audio ring | `audio`, `src/game/str.c` | 512 KiB (524288 B) | MEM2 | Bulk | CD-XA audio ring for movies. |
| Race packets | `packets` (8), `src/game/game_race_loop.c` | 256 KiB (262144 B) | MEM2 | Bulk | Draw packet buffer. |
| Output list packets | `packets` (1), `src/game/output_list_render.c` | 32 KiB (33020 B) | MEM2 | Bulk | Draw packet buffer. |
| GX GPU pool | taken from the MEM2 arena at G's first GX draw, `src/wii/gpu_gx.c` | 12.00 MiB (12582912 B) | MEM2 | Bulk | EFB write-back copy and staging buffer (1.29 MiB each), TLUT ring, texture pages (WP3-16). |
| Scene heap | `heap`, `src/wii/mem2.c` | 14.00 MiB (14680064 B) | MEM2 | Bulk | The host's copy of the race scene that Classic draws (WP3-30). |
| Classic VRAM and its shadow | `vram`, `vram_hi`, `src/gpu.c` built as `classic_raster.o` | 1.00 MiB + 1.50 MiB | MEM1, MEM2 | Hot, bulk | Classic has its own PS1 VRAM (WP3-30). |
| Music ring | `music_ring`, `src/wii/music_stream.c` | 512 KiB (524288 B) | MEM2 | Bulk | FLAC frames that the decoder worker fills and G reads (WP3-20). The 4 KiB decode block is in MEM1. |
| Music worker stack | `worker_stack`, `src/wii/music_stream.c` | 128 KiB (131072 B) | MEM2 | Bulk | LWP decoder thread at priority 72; dr_flac's open keeps a 66 KB struct on it (WP3-20). |
| Memory card images | `card_images`, `card_copy`, `src/wii/file_writer.c` | 384 KiB (393216 B) | MEM2 | Bulk | Both cards, and the copy that the save thread writes (WP3-31). |
| Trial file | `trial_file`, `src/wii/file_writer.c` | 1.00 MiB (1048576 B) | MEM2 | Bulk | A finished Time Trial until the save thread has written it. Holds about 11 minutes of race (WP3-31). |
| Save thread stack | `writer_stack`, `src/wii/file_writer.c` | 32 KiB (32768 B) | MEM2 | Bulk | LWP thread at priority 48, below the game (WP3-31). |
| Sound output ring | `ring`, `src/wii/audio_out.c` | 32 KiB (32768 B) | MEM1 | Hot | 8192 stereo frames, read by ASND in 1024-frame blocks (WP3-20). |
| G thread stack | `memalign` in `spawn()`, `src/wii/main.c` | 256 KiB (262144 B) | MEM1 heap | Hot | Stack for G. Measured use: 26 KB. |
| libogc main stack | `s_mainStack`, libogc | 128 KiB (131072 B) | MEM1 | Hot | Main thread stack. |
| libogc exception stack | `s_excptStack`, libogc | 16 KiB (16384 B) | MEM1 | Hot | Exception handler stack. |

## Totals

- MEM1 static image (text, rodata, eh_frame, data, sdata, sbss, bss): 3.98 MiB (4175304 B). Built from the map.
- MEM1 arena after the statics: 19.98 MiB (20951872 B). The heap and the free space share it.
- MEM2 statics (`.mem2`): 20.58 MiB (21581920 B).

## Measured (Dolphin, `tests/demos/race1.dmo`)

```
WIIPOUT3: G stack at 0x80aa1160, 256 KB
WIIPOUT3: G started
WIIPOUT3: mem start MEM1 free 7869 KB (peak low 7869 KB) MEM2 free 33983 KB (peak low 33983 KB) heap 12591 KB G stack used 16 KB
WIIPOUT3: menu at frame 389
WIIPOUT3: mem menu MEM1 free 6595 KB (peak low 6097 KB) MEM2 free 33983 KB (peak low 33983 KB) heap 13865 KB G stack used 26 KB
WIIPOUT3: race started at frame 485
WIIPOUT3: mem race MEM1 free 5904 KB (peak low 5904 KB) MEM2 free 33983 KB (peak low 33983 KB) heap 14555 KB G stack used 26 KB
WIIPOUT3: mem race+1200 MEM1 free 5904 KB (peak low 5904 KB) MEM2 free 33983 KB (peak low 33983 KB) heap 14555 KB G stack used 26 KB
```

MEM1 free stays above 4 MB at every phase. The lowest point was 5904 KB, in the race.

WP3-16 run (same demo, GX path): MEM1 peak low 3973 KB at the race (3998 KB with `WII_GX=0`), MEM2 free 21695 KB. MEM1 is now under the 4 MB rule in both builds, so the drop came before this task. The WP3-14 present buffers (1 MB picture texture, 256 KB FIFO) are most of it. The GX pool is in MEM2.

The loader's lowmem MEM2 bounds override the linker's `__Arena2Lo`. Without a fix, the MEM2 arena starts under the MEM2 statics and reads 55 MB free. `main()` moves `Arena2Lo` to `__wii_mem2_end` at boot. MEM2 free is then 33983 KB: from the statics' end to the arena top, less the IOS buffers.

## WP3-30 run

Gare d'Europa, a full race with the profile build. The link's 4 MB ring is gone, and the scene heap is new.

| Phase | MEM1 free, 60 Hz | MEM1 free, PAL 576i | MEM2 free |
|---|---|---|---|
| start | 9791 KB | 9431 KB | 16735 KB |
| race | 8122 KB | 7762 KB | 4447 KB |
| race+1200 | 2796 KB | 2436 KB | 4447 KB |
| finish | 1845 KB | 1485 KB | 4447 KB |

MEM1 free goes down to 1485 KB on PAL 576i, below the old 4 MB rule. A race longer than these was not measured. The MEM2 numbers include the profile rows, which the normal build does not have.

## WP3-31 run

Same race as WP3-30, 60 Hz, profile build. The save buffers take 1.4 MB of MEM2. At the finish, MEM1 free is 1836 KB and MEM2 free is 2655 KB.

## WP3-33 run, two players

Full races with the profile build, 4 ships. The horizontal and the vertical split give the same numbers.

| Track | MEM1 free at the finish, 60 Hz | MEM1 free at the finish, PAL 576i |
|---|---|---|
| Gare d'Europa | 2896 KB | not measured |
| Sagarmatha | 2777 KB | not measured |
| Porto Kora | 2599 KB | 2239 KB |
| Stanza Inter | 2378 KB | 2018 KB |

MEM2 free is 2655 KB. One player with 12 ships leaves less at 60 Hz: 1815 KB on Gare d'Europa and 2053 KB on Sagarmatha.

## Earlier run with `game` in MEM1 (rejected)

With `game` in MEM1, MEM1 free fell to 52 KB at the menu. The rule kept `game` in MEM2.

## WP3-20 run

With sound and music, race1.dmo has a MEM1 peak low of 3424 KB on PAL 576i and 3664 KB on NTSC 480i. MEM2 free is 21055 KB. The FLAC decoder takes about 100 KB of the MEM1 heap.
