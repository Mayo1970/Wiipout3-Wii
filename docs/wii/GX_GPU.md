# GX path for G's GPU (WP3-16, WP3-30)

On the Wii, G's PS1 GPU (`src/gpu.c`) draws with GX instead of the software rasteriser. `gpu.c` still decodes every GP0 word. With `WIIPOUT3_GX` defined, it hands polygons, sprites, lines and fills to `src/wii/gpu_gx.c`. The window shows the drawn page straight from its GX texture, so no picture crosses the link.

In a race, G does not draw. It records its scene, and the host draws that scene with Ship3out's Classic renderer (`src/wii/scene_view.c`), once per vsync and in between two game updates. Classic's rasteriser is the same `gpu.c`, built as `classic_raster.o`, with its own VRAM. `gpu_gx.c` therefore keeps two contexts, one per VRAM, and `gpu_gx_select()` changes between them.

`make wii WII_GX=0` builds the software rasteriser instead. Its objects go to `build/wii-soft`. The Dolphin smoke takes `SMOKE_GX=0`.

## What the game uses

A replay of `tests/demos/race1.dmo` (boot, menus, a race) on the host with GP0 counters gave this profile:

| Feature | Use |
|---|---|
| Drawing areas | Two 512x256 pages at (0,0) and (0,256), swapped every frame. A full-VRAM area draws 8 flat rectangles during boot. |
| Per-frame clear | GP0(0x02) over the whole page. |
| Textures | 4-bit pages with CLUTs only. No 8-bit or 15-bit pages, no texture windows. |
| Semi-transparency | Modes 0, 1 and 2. |
| Mask bits | Set (GP0(0xE6) = 1) on almost every primitive; never tested. |
| Render to texture | None in this replay. The big screens of Gare d'Europa use the other 512x256 page as 15-bit texture pages. |
| VRAM reads | A 3x3 or 4x3 box in the drawn page per frame, for the sun glow. |
| VRAM copies | A 2x1 copy of (0,0) onto itself per frame. |
| Uploads into the drawing area | Movie strips only (24-bit display). |
| Peak | 1769 primitives in one frame. |

## How it works

The EFB caches one VRAM rectangle, `win`: the drawing area, aligned to 4 pixels and at most 640x528. A finished `win` goes to a "held" copy: an RGB5A3 texture, which has the 15 bits of VRAM. The GPU makes it, so nothing waits. In a two-player race each view has its own drawing area. The host names the displayed page with `gpu_gx_page()`, and an area inside it makes `win` the whole page, so both views share one held copy (WP3-33). Each context keeps two held copies, one per page. RAM VRAM gets the pixels only when something reads them.

| Event | GX path |
|---|---|
| Primitive in an area inside `win` | Drawn into the EFB. `win` is dirty. |
| Primitive in another area | `win` goes to its held copy if dirty, moves to the new area, and is loaded from that area's held copy, or from RAM. |
| Fill over the whole drawing area | `win` moves there with no load: the fill defines every pixel. |
| Fill over one view of the page | Drawn as a rectangle in `win`, which holds the whole page. |
| VRAM read, copy source | The rectangle goes from the held copy to RAM. A pixel whose colour did not change keeps its mask bit. |
| Upload or copy to VRAM | The held copy under it goes to RAM first, unless the upload replaces all of it. |
| Copy onto itself | Skipped: it changes only mask bits. |
| Scanout | `gpu_gx_picture()` gives the window the held copy. Movies and loading screens come from RAM and are converted only when they change. |
| Texture page inside a held copy | The held copy is the texture. A TEV colour compare drops its black texels, which the PS1 does not draw. |
| Window draws | `gpu_gx_yield()` gives the EFB to the window. |
| Mask test, area larger than the EFB, no memory | The primitive falls back to the software rasteriser. RAM is brought up to date before it. |

Textures: each texture page becomes a GX texture once and is rebuilt only when a 64x256 VRAM block under it changes (a version per block). 4-bit and 8-bit pages are `CI4` and `CI8` textures. CLUTs become RGB5A3 TLUTs that stay in TMEM: 192 slots for 16 entries and 4 for 256. 15-bit pages are RGB5A3 textures. Texture windows get a remapped copy of the page. A table of the last styles skips the version checks for a primitive whose texture did not change. Buffers come from a 12 MB pool in MEM2.

Colour, per primitive:

| PS1 rule | TEV and blend |
|---|---|
| Texel x colour / 128 | `TEXC x RASC`, scale 2. |
| Raw texture | `TEXC`. |
| Texel 0x0000 is transparent | TLUT alpha 0, alpha test. |
| STP texels blend in a semi-transparent primitive, others do not | Two passes: STP texels have alpha 146 (A3 = 4, RGB444), others 255. The opaque pass tests alpha > 200; the blend pass scales alpha by 224/255 to 0.5 and tests 0 < alpha < 200. |
| Mode 0, B/2 + F/2 | `SRCALPHA`, `INVSRCALPHA` at alpha 0.5. |
| Mode 1, B + F | `ONE`, `ONE`. |
| Mode 2, B - F | `GX_BM_SUBTRACT`. |
| Mode 3, B + F/4 | A TEV stage times 64/255, then `ONE`, `ONE`. |
| Ordered dither (dither bit, shaded or modulated, `COLOUR_DITHER`) | An 8x8 I8 map of the 4x4 pattern + 4, with the position / 8 as its texture coordinate, added; then 4 subtracted. The 15-bit truncation happens in the copy to the held texture. |
| Integer sample points | Vertices move by half a pixel. |
| Texel floor(u + 0.5) of the interpolated coordinate | Texture coordinates + 0.5. |

The colour setting chooses the dither as before: `COLOUR_DITHER` dithers, `COLOUR_TRUNCATE` does not. `COLOUR_TRUE` needs the display shadow, so it uses the software rasteriser.

## Differences from the software rasteriser

- GX blends against the EFB's 8-bit colour; the PS1 blends 15-bit colours.
- GX does not truncate a dithered semi-transparent colour to 15 bits before the blend. A dark additive box (the race HUD) shows a different dither texture.
- GX widens a 5-bit texel to `v << 3 | v >> 2`; the PS1 uses `v << 3`. With dither, a pixel can land one 15-bit step higher.
- STP texels in a semi-transparent primitive lose one bit per channel (RGB444).
- Line ends and edge pixels can differ by one pixel.
- The mask bit is not kept for drawn pixels. The game never tests it.

The picture checkpoints of a replay hash the software rasteriser's exact pixels, so a GX build does not check them. `WII_GX=0` and the endian check do.

## Dolphin settings

A VRAM read takes EFB copies with the CPU. The smoke runs Dolphin with `EFBToTextureEnable=False` and `DeferEFBCopies=False`, so copies reach RAM, and `SafeTextureCacheColorSamples=0`, so a rewritten buffer is hashed whole.
