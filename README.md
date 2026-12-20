# Wiipout3

A native Wii port of **WipEout 3: Special Edition**, built on [Ship3out](https://codeberg.org/hueponik/ship3out) by hueponik.

The port brings over Ship3out's **Classic** renderer (the original PlayStation look). The Remastered renderer stays desktop-only. The target is 60 FPS on a real Wii.

You must supply your own legally obtained copy of the game. Wiipout3 includes no disc data, game assets or game executables.

**Status: in development. It does not run on the Wii yet.**

### Planned

- [ ] Native libogc platform layer: video, input, audio, SD/USB files, timer, exit to the Homebrew Channel.
- [ ] Classic renderer on GX/TEV.
- [ ] NTSC 480i/480p, PAL 576i and EuRGB60. 16:9 and 4:3.
- [ ] Wii Remote (sideways), Wii Remote + Nunchuk, Classic Controller and GameCube controller.
- [ ] Rumble on the Wii Remote and the GameCube controller.
- [ ] Sound effects (PlayStation SPU) and the CD soundtrack. Code in place (WP3-20); not yet checked on hardware.
- [ ] Intro and ending movies at full speed. Code in place (WP3-21); not yet checked on hardware.
- [ ] Memory card saves and settings on SD or USB. Code in place (WP3-22); not yet checked on hardware.
- [ ] 60 FPS on hardware.

## Game requirements

Wiipout3 needs the **European (PAL) PlayStation release of WipEout 3: Special Edition** (`SCES-02845`), as a CUE with its BIN files or as a CHD. Other releases are not supported.

## Install and build

See [INSTALLATION.md](INSTALLATION.md).

Short version:

1. Build with `tools/docker-make.sh wii-dist` (or `tools/docker-make.ps1` on Windows). The build runs in the devkitPPC Docker image.
2. Copy `dist/apps/wiipout3/` to `apps/wiipout3/` on the SD card or USB drive.
3. Make `wiipout3.evil` from your disc image with the data converter page, and put it next to `boot.dol`. An `assets` folder also works. See [INSTALLATION.md](INSTALLATION.md#add-the-game-data).

The build output is always `boot.dol`.

The upstream desktop, Android, Switch and web builds are described in [BUILDING.md](BUILDING.md).

## Wii controls

The layout follows [Wiipout](https://github.com/Mayo1970/Wiipout). WipEout 3 has three actions that Wiipout does not have: Drop, Hyperthrust and Rear view. Their buttons are in the table below.

| Action | Wiimote sideways | Wiimote + Nunchuk | Classic Controller | GameCube pad |
| --- | --- | --- | --- | --- |
| Steer | D-pad left/right | Stick or D-pad left/right | Left stick or D-pad left/right | Main stick or D-pad left/right |
| Pitch | D-pad up/down | Stick or D-pad up/down | Left stick or D-pad up/down | Main stick or D-pad up/down |
| Accelerate | 2 | A | B (bottom) | A |
| Left airbrake | Tilt left | Z | L or ZL | L |
| Right airbrake | Tilt right | C | R or ZR | R |
| Fire | 1 | B | Y (left) | B |
| Change view | Minus (tap) | Minus (tap) | X (top) | Y |
| Drop | A | 2 | A | X |
| Hyperthrust | B | 1 | Minus | Z |
| Rear view | Hold Minus | Hold Minus | Right stick down | C-stick down |
| Menu select | 2 | A | B (bottom) | A |
| Menu back | 1 | B | Y (left) or A (right) | B or X |
| Pause/start | Plus | Plus | Plus | Start |
| Exit to Homebrew Channel | HOME or menu Exit | HOME or menu Exit | HOME or menu Exit | Menu Exit |

Player 2 uses Wii Remote 2 and GameCube port 2, with the same controls as Player 1.

## Two players

1. Connect two controllers.
2. In the main menu, select the two-player entry.
3. Select the race, then a team for each player.

Up to 4 ships race. The screen is split side by side or top and bottom: see **Split Screen** in the Video options.

## Credits

- hueponik: [Ship3out](https://codeberg.org/hueponik/ship3out).
- Xeeynamo and the psyqz and sotn-decomp contributors: [PSY-Z](https://github.com/Xeeynamo/psyz).
- David Reid: dr_flac.
- devkitPro: devkitPPC, libogc and libfat.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the licences.

## Legal

Wiipout3 is an independent, unofficial project. It is not affiliated with or endorsed by the original game's developers, publishers or rights holders.

## AI Disclosure

This project has been made with the assistance of AI.

## License

The [ship3out License](LICENSE), unchanged from upstream. It permits noncommercial use only and prohibits fundraising. It grants no rights to third-party game code or assets.
