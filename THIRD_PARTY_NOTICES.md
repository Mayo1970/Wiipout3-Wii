# Third-Party Notices

This file lists the third-party components that this repository holds, fetches or links, and their licences.

## Project licence

Wiipout3 is a port of [Ship3out](https://codeberg.org/hueponik/ship3out) by hueponik. The port uses the [ship3out License](LICENSE), unchanged. Its main terms:

1. No commercial use.
2. If you share a modified version, in source or binary form, you must make its complete source code public under the same licence when you share it.
3. Every source or binary redistribution must include the full text of the licence. The Wii release folder includes `LICENSE` for this reason.
4. Assets may be distributed with the software only if they use the same licence.
5. No donations, sponsorships or other fundraising.

The licence grants no rights to the original game code or assets. WipEout 3 and its data belong to their rights holders. This repository contains no disc data.

Repository status: private (Matt, 2026-12-16). Term 2 applies as soon as a `boot.dol` is shared with anyone: the source must then be public.

## Components in this repository

### PSY-Z

- Path: `third_party/psyz/`
- Upstream: https://github.com/Xeeynamo/psyz (revision in `third_party/psyz/UPSTREAM`)
- Licences, per folder (see `third_party/psyz/LICENSE`):
  - `psyz/src/psyz/`, `psyz/src/platform/`: Mozilla Public License 2.0. Full text in the `LICENSE` file of each folder.
  - `psyz/include/`, `psyz/src/psyq/`: no licence (unlicensed).
  - `decomp/`: MIT. Full text in `third_party/psyz/decomp/LICENSE`.

```
Copyright (c) 2024 github.com/psyqz members
Copyright (c) 2025 github.com/xeeynamo/sotn-decomp contributors
```

MPL 2.0 is file-level copyleft. If you share a binary that contains MPL files, the source of those files must stay available under MPL 2.0.

### stb_image_write (inside PSY-Z)

- Path: `third_party/psyz/psyz/src/dbgserver/stb_image_write.h`
- Licence: MIT or Public Domain (Unlicense), choose either. Text at the end of the file.
- Copyright (c) 2017 Sean Barrett (MIT alternative).

### dr_flac

- Path: `third_party/dr_flac.h`
- Upstream: https://github.com/mackron/dr_libs
- Licence: Public Domain (Unlicense) or MIT No Attribution, choose either. Text at the end of the file.
- Author: David Reid.

## Linked into the Wii build (not in this repository)

### libogc (devkitPro)

- Source: https://github.com/devkitPro/libogc
- Licence: zlib-style licence. Parts of the threading code derive from RTEMS and use a BSD-style licence. Both texts are in the libogc `LICENSE` file.
- Copyright (C) 2004-2025 Michael Wiedenbauer (shagkur), Dave Murphy (WinterMute).

### libfat (devkitPro)

- Source: https://github.com/devkitPro/libfat
- Licence: BSD-style. See the libfat `LICENSE` file.

### devkitPPC toolchain (devkitPro)

- Source: https://devkitpro.org
- Use: build tool only. Not distributed with this repository.
- The GCC runtime (libgcc) and newlib parts linked into `boot.dol` use the GCC Runtime Library Exception and the newlib licences.

## Inside the data converter page (not in this repository)

### libflac.js

- Source: https://github.com/mmig/libflac.js (`libflacjs` 5.6.0 on npm)
- Licence: MIT. `tools/make_converter.mjs` puts the full text in the page.
- Copyright (c) 2014-2020 DFKI GmbH. Based on the FLAC encoder, copyright (C) 2000-2009 Josh Coalson and (C) 2011-2014 Xiph.Org Foundation.

## Fetched by the desktop builds only

The upstream desktop, Android, Switch and web builds download these at build time. The Wii build does not use them.

| Component | Licence | Used by |
|---|---|---|
| SDL 3 | zlib | desktop, Switch, Android, web |
| libchdr | BSD-3-Clause | CHD disc images |
| FLAC | BSD-3-Clause | CD audio extraction |
| libsndfile (optional) | LGPL-2.1 | extra music formats |
| SDL_shadercross, SPIRV-Cross, DXC | zlib, Apache-2.0, NCSA | Windows and macOS shaders |
| sdl3-nx | zlib | Switch |
| uam | see its repository | Switch shaders |
| OpenSSL | Apache-2.0 | desktop updater |
| Emscripten SDK | MIT / NCSA | web |
| linuxdeploy, AppImage runtime | MIT | Linux AppImage |
