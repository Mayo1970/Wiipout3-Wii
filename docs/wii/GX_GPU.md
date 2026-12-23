# How the Wii build draws with GX

The game draws by sending commands to a PlayStation GPU. On the Wii, `src/gpu.c` decodes those commands, and `src/wii/gpu_gx.c` draws them with GX, the Wii's graphics hardware. A software rasteriser in `gpu.c` draws what the GX path can't. The GX path is compiled only when `WIIPOUT3_GX` is defined, which `make wii` does by default.

## Terms

The source calls the game "G".

| Term | Meaning |
|---|---|
| VRAM | The PS1's video memory: 1024x512 pixels of 16 bits. It holds pictures, textures and palettes. The Wii build keeps it as an array in RAM. |
| GP0 | The PS1 GPU port that takes drawing commands. |
| Drawing area | The VRAM rectangle that PS1 drawing is clipped to. |
| CLUT | A PS1 palette, stored in VRAM. Its GX form is a TLUT. |
| Mask bit, STP bit | Bit 15 of a VRAM pixel. In a texel it is called STP, and selects the texels that blend in a semi-transparent primitive. |
| EFB | The Wii GPU's own framebuffer, which GX draws into. |
| XFB | A framebuffer in main memory, which the video output shows. |
| TMEM | The Wii GPU's texture memory. |
| TEV | The GX stages that combine texture and vertex colours. |
| RGB5A3 | A 16-bit GX texture format. A texel is either opaque with 5 bits per channel, or has 4 bits per channel and 3 bits of alpha. |

## The path of a frame

1. `gpu.c` decodes each GP0 word. It hands polygons, sprites, lines and fills to `gpu_gx.c`.
2. `gpu_gx.c` draws them into the EFB, which stands in for one rectangle of VRAM.
3. The GPU copies the finished rectangle to a texture, called a held copy.
4. `video_present()` in `src/wii/video.c` gets that texture from `gpu_gx_picture()`. It draws the texture, scaled for the TV, into the EFB and copies the result to an XFB.

Movies and loading screens are not drawn by GX. `video.c` converts them from VRAM in RAM, and only when they change.

### Races

In a race, the game records its scene instead of drawing it. `src/wii/scene_view.c` draws that scene with Ship3out's Classic renderer, once per vsync, at a point in time between two game updates. A `WII_SHOTS=1` build draws each scene as recorded instead.

Classic uses the same `gpu.c`, built as `classic_raster.o`, with a VRAM of its own. `gpu_gx.c` therefore keeps two contexts, one per VRAM, each with its own held copies and page textures. `gpu_gx_select()` changes between them.

## How it works

### VRAM, the EFB and held copies

The EFB caches one VRAM rectangle, called `win` in the code. It is normally the drawing area, aligned to 4 pixels and at most 640x528.

`win` is dirty when it has pixels that no held copy has. A held copy is an RGB5A3 texture, which keeps 15 bits of colour as VRAM does. The GPU copies a dirty `win` to one before `win` moves, before the EFB goes to the window or the other context, and before anything reads those pixels or changes them in RAM. The copy alone does not make the CPU wait; writing its pixels to RAM does. Each context has two held copies, enough for the two pages that the game swaps between.

VRAM in RAM does not have the new pixels yet. They are written there when the CPU reads them, or before the held copy that has them is lost. A write or fill that replaces all of them skips this.

In a two-player race, each view has its own drawing area. `gpu_gx_page()` names the displayed page, and a drawing area inside that page makes `win` the whole page. Both views then share one held copy.

| Event | What happens |
|---|---|
| Primitive in an area inside `win` | It is drawn into the EFB, and `win` becomes dirty. The EFB is loaded again first if the window has drawn, the context has changed or RAM under `win` has been written since the last primitive. |
| Primitive in another area | `win` goes to a held copy if it is dirty, then moves. The EFB is loaded from the new area's held copy if that is current, or from RAM. |
| Fill over the whole drawing area | `win` moves there without a load, because the fill sets every pixel. |
| Fill over one view of the page | It is drawn as a rectangle in `win`, which holds the whole page. |
| Any other fill | RAM takes it. |
| VRAM read, or the source of a VRAM copy | The rectangle goes from the held copy to RAM. A pixel whose colour did not change keeps its mask bit. |
| Upload or copy to VRAM | A held copy under it goes to RAM first, unless the write replaces all of it. |
| VRAM copy onto itself | It is skipped, because it changes only mask bits. |
| The window asks for the picture | `gpu_gx_picture()` returns the held copy that contains it. |
| The window draws | `gpu_gx_yield()` saves `win` to its held copy if it is dirty, then gives the EFB to the window. |

### Textures

`gpu_gx.c` converts each PS1 texture page to a GX texture and keeps it. Every 64x256 block of VRAM has a version number, and a texture is rebuilt when a block under it changes.

| PS1 texture | GX texture |
|---|---|
| 4-bit page | `CI4`, with a TLUT. |
| 8-bit page | `CI8`, with a TLUT. |
| 15-bit page | RGB5A3. |
| 15-bit page inside a current held copy, with no texture window | The held copy itself. A TEV colour compare drops its black texels. |
| Page with a texture window | A copy of the page with the window's coordinate mapping applied. Each context keeps eight, replaced in turn. |

CLUTs become RGB5A3 TLUTs that stay in TMEM: 192 slots for 16 entries and 4 for 256.

A table of recent styles lets a primitive skip the version checks. Any change to VRAM, move of `win` or change of context makes its entries stale. Texture and copy buffers come from a 12 MB pool in MEM2, the larger of the Wii's two memories.

### Colour

`set_pipe()` sets the TEV, alpha test and blend for each pass of a primitive.

| PS1 rule | GX setting |
|---|---|
| Texel x colour / 128 | `TEXC x RASC`, scale 2. |
| Raw texture | `TEXC`. |
| Texel 0x0000 is transparent | Alpha 0 in the TLUT or 15-bit texture, and an alpha test. |
| In a semi-transparent primitive, only STP texels blend | Two passes, described below. |
| Mode 0, B/2 + F/2 | `SRCALPHA`, `INVSRCALPHA` at alpha 0.5. |
| Mode 1, B + F | `ONE`, `ONE`. |
| Mode 2, B - F | `GX_BM_SUBTRACT`. |
| Mode 3, B + F/4 | A TEV stage times 64/255, then `ONE`, `ONE`. |
| Ordered dither | Two TEV stages, described below. |
| Pixels are sampled at whole coordinates | Vertices move by half a pixel. |
| The texel is floor(u + 0.5) of the interpolated coordinate | Texture coordinates move by half a texel. |

In the blend modes, B is the colour already in VRAM and F is the new one.

**Semi-transparent textures.** STP texels get alpha 146 (RGB444 with A3 = 4) and other visible texels get 255. The opaque pass keeps alpha above 200. The blend pass scales alpha by 224/255, which brings STP texels to about 0.5, and keeps alpha between 0 and 200. A pass is skipped if the texture or CLUT has no texels for it.

**Dither.** It applies to shaded or modulated primitives when the dither bit is set and the colour setting is `COLOUR_DITHER`. `COLOUR_TRUNCATE` turns it off. Recorded races always use `COLOUR_DITHER`. The PS1's 4x4 pattern has negative values, which an I8 texture can't hold. It is therefore stored with 4 added to each value, in an 8x8 texture that repeats across `win`. One TEV stage adds it, and the next subtracts the 4. The copy to the held texture then cuts the colour to 15 bits.

### When software draws instead

The drawing functions in `gpu_gx.h` return false when GX can't draw a primitive. `gpu.c` then rasterises it in RAM between two calls. `gpu_gx_soft_begin()` brings the drawing area in RAM up to date. `gpu_gx_soft_end()` marks the EFB and the textures that overlap it as out of date. This happens when:

- the primitive tests the mask bit;
- the drawing area is empty, or is larger than 640x528 once aligned to 4 pixels;
- there is no memory for the pool or for a texture;
- `gpu_gx_colour()` was given `COLOUR_TRUE`, which needs a 24-bit copy of the display, before the GX path first drew. The GX path then stays off, even if the setting changes later.

## Where to make a change

These are in `src/wii/gpu_gx.c`, unless another file is named.

| To change | Start at |
|---|---|
| Colour, blending or dither | `set_pipe()`, and `draw()` for the passes |
| Texture or palette conversion | `build_page()`, `load_tlut()`, `to_rgb5a3()` |
| Which texture a primitive uses | `bind()` |
| When pixels move between the EFB, held copies and RAM | `use_area()`, `flush_efb()`, `sync_rect()`, `before_write()` |
| GX state shared by all PS1 drawing | `claim()` |
| Picture size, border or filtering on the TV | `picture_area()` and `draw_picture()` in `src/wii/video.c` |
| How a recorded race is drawn | `src/wii/scene_view.c` |

Three rules apply to any change:

- Code that writes to VRAM in RAM must call `gpu_gx_before_write()` before the write and `gpu_gx_written()` after it. Code that reads it must call `gpu_gx_sync()` first.
- A thread must call `gpu_gx_take()` before it writes GX commands, if another thread wrote them last.
- Window code must call `gpu_gx_yield()` before it draws, and must set all the GX state it needs. The PS1 path sets its own state again at its next draw.

## Build and check

Run these from the root of the repository, in a POSIX shell such as Git Bash. They need Docker.

| To do | Command |
|---|---|
| Build the GX path | `tools/docker-make.sh wii` |
| Build the software rasteriser instead, in `build/wii-soft` | `tools/docker-make.sh wii WII_GX=0` |
| Boot the GX build in Dolphin | `sh tools/dolphin_smoke.sh` |
| Boot the software build in Dolphin | `SMOKE_GX=0 sh tools/dolphin_smoke.sh` |
| Compare the Wii picture with the desktop Classic picture | `sh tools/renderer_check.sh` |

[SMOKE.md](SMOKE.md) describes the smoke test and the renderer check, with the data that they need.

A replay's picture checkpoints are hashes of the software rasteriser's exact pixels, so a GX build does not check them. The `WII_GX=0` build and the endian check do.

### Dolphin settings

When the game reads VRAM, the CPU reads a held copy that the GPU made from the EFB. Dolphin must therefore write those copies to emulated RAM. The scripts set:

| Setting | Reason |
|---|---|
| `EFBToTextureEnable=False`, `DeferEFBCopies=False` | EFB copies reach RAM. |
| `SafeTextureCacheColorSamples=0` | Dolphin hashes the whole of each texture, so it notices when a buffer is rewritten. |

## Differences from the software rasteriser

- GX blends against the EFB's 8-bit channels; the PS1 blends 15-bit colours.
- GX does not cut a dithered semi-transparent colour to 15 bits before the blend. A dark additive box, such as the race HUD's, shows a different dither pattern.
- GX widens a 5-bit channel to `v << 3 | v >> 2`; the PS1 uses `v << 3`. After modulation or dither, a channel can land one 5-bit step higher.
- STP texels in a semi-transparent primitive lose one bit per channel (RGB444).
- Line ends and edge pixels can differ by one pixel.
- GX drawing never sets the mask bit in VRAM, and a pixel whose colour changes loses the bit it had. The replay below never tests it.
- A held copy used as a texture has no STP bits. None of its texels blend, and black drawn with the mask bit set (0x8000) is dropped along with 0x0000.

## What the game uses

These counts show which PS1 features one replay uses. Other tracks can use more. They come from `tests/demos/race1.dmo` (boot, menus and a race), replayed on the host with GP0 counters.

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
