# Smoke tests in Dolphin

Both scripts need Docker and run headless. Their output goes to `build/`.

## Boot and shot smoke

`sh tools/dolphin_smoke.sh` builds the DOL, boots it in Dolphin from a FAT32 SD image and checks the log. These environment variables change the run:

| Variable | Use |
|---|---|
| `SMOKE_ASSETS`, `SMOKE_DEMO` | The data folder and a `.dmo` recording to play, as paths in the repo. |
| `SMOKE_MARKER`, `TIMEOUT` | The log text that ends the run, and the limit in seconds. |
| `SMOKE_SHOTS=1` | Takes screenshots from Dolphin's frame dumps. |
| `SMOKE_SHOT_LIST` | `NAME@FRAME` items at G frames. The default is `menu@429 race@1085`. |
| `SMOKE_SHOT_RAW=1` | Dumps the XFB at its own size, with no aspect scaling. |
| `SMOKE_VIDEO` | `ntsc`, `ntsc-p`, `pal` or `eurgb60`. |
| `SMOKE_ASPECT` | `4:3` or `16:9`. |
| `SMOKE_GX=0` | Builds the software rasteriser instead of the GX path. |
| `DOLPHIN_IMAGE` | Another Docker image tag. |

## Renderer check

`sh tools/renderer_check.sh` plays `tests/demos/race1.dmo` in Dolphin and on the host with `wiipout3-replay`, which draws the desktop Classic picture. It compares both at the same G frames. It needs the data from `sh tools/data_tool.sh`.

A pixel is off when a channel differs by more than 24 after RGB565 rounding. A shot fails when more than 2% of its pixels are off. `build/render/diff/NAME.png` shows the reference, the Wii picture and the difference side by side.

Result for WP3-17, with the GX path:

| Shot | G frame | Pixels off |
|---|---|---|
| SCEE screen | 100 | 0.00% |
| Psygnosis logo | 375 | 0.00% |
| Main menu | 420 | 0.13% |
| Ship select | 460 | 0.05% |
| Race, grid | 600 | 1.75% |
| Race, first lap | 1100, 1700, 2100, 2500, 3000 | 1.06%, 1.31%, 0.70%, 0.52%, 0.73% |
| Race, final lap banner | 3600 | 1.40% |

The race differences are the edge, texel and dither differences listed in [GX_GPU.md](GX_GPU.md). No polygon is missing or misplaced.

## Mesa version

The Dolphin image pins `mesa-vulkan-drivers` to 24.0.5. With Mesa 25.2.8, lavapipe reached about 260,000 memory maps of 4 KB at race1's G frame 1263. That is the kernel's `vm.max_map_count`, so the next `mmap` failed and Dolphin crashed. With 24.0.5 the replay stays near 1,600 maps.
