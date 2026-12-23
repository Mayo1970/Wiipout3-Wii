# Wiipout3

A native Wii port of **WipEout 3: Special Edition**, built on [Ship3out](https://codeberg.org/hueponik/ship3out) by hueponik. It uses Ship3out's **Classic** renderer, which keeps the original PlayStation look, and draws with the Wii's GPU (GX). The Wii build does not include the Remastered renderer. The target is 60 FPS on a real Wii.

You must supply your own legally obtained copy of the game. Wiipout3 includes no disc data, game assets or game executables.

**Status: 1.0.** The game is playable from start to finish on a real Wii, with a good framerate. Sound, movies, saves and two-player races are confirmed to work there. Rumble is not done yet. Download the app from the [Releases page](https://github.com/Mayo1970/Wiipout3-Wii/releases), or build it yourself.

## Quick start

You need:

- A Wii, or a Wii U in vWii mode, with the Homebrew Channel.
- An SD card or a USB drive, formatted as FAT32.
- The **European (PAL) PlayStation release of WipEout 3: Special Edition** (`SCES-02845`), as a CUE with all its BIN files. Other releases are not supported. For a CHD, see [CHD images](INSTALLATION.md#chd-images).
- Docker, running, to build the app.
- Node.js with npm, and `tar`, to make the data converter page.

Run the commands from the root of this repository.

1. Build the app. The first build downloads the devkitPPC Docker image.

   Linux, macOS or Git Bash:

   ```
   tools/docker-make.sh wii-dist
   ```

   Windows PowerShell:

   ```
   tools/docker-make.ps1 wii-dist
   ```

2. Copy the folder `dist/apps/wiipout3/` into the `apps/` folder at the root of the SD card or USB drive. Create `apps/` if it is missing. The file `apps/wiipout3/boot.dol` must then exist on the card or drive.
3. Make the data converter page:

   ```
   node tools/make_converter.mjs
   ```

4. Open `build/converter/index.html` in a browser. Select the CUE file together with all its BIN files, then select **Convert**. This can take some minutes. No file leaves your computer.
5. If the page shows `CHECKSUM OK`, download `wiipout3.evil`. If it shows `CHECKSUM FAIL`, check your disc image.
6. Put `wiipout3.evil` next to `boot.dol` in `apps/wiipout3/` on the card or drive. Keep the file name.
7. Put the card or drive in the console. Open the Homebrew Channel and start **Wiipout3 Special**, the name the app has there.

If the game says `game data not found`, check that `wiipout3.evil` is in `apps/wiipout3/` and has that exact name. If it says that the file `is damaged or incomplete`, copy it again.

[INSTALLATION.md](INSTALLATION.md) covers the build options and the save files. You can also use an `assets` folder instead of `wiipout3.evil`: see [Add the game data](INSTALLATION.md#add-the-game-data).

## Wii controls

| Action | Wiimote sideways | Wiimote + Nunchuk | Classic Controller | GameCube pad |
| --- | --- | --- | --- | --- |
| Steer | D-pad left/right | Stick left/right | Left stick or D-pad left/right | Main stick or D-pad left/right |
| Pitch | D-pad up/down | Stick up/down | Left stick or D-pad up/down | Main stick or D-pad up/down |
| Accelerate | 2 | A | B (bottom) | A |
| Left airbrake | Tilt left | Z | L or ZL | L |
| Right airbrake | Tilt right | C | R or ZR | R |
| Fire | 1 | B | Y (left) | B |
| Change view | Minus (tap) | Minus (tap) | X (top) | Y |
| Drop | A | 2 | A | X |
| Hyperthrust | B | 1 | Minus | Z |
| Turn the camera | - | D-pad left/right/up | Right stick left/right/up | C-stick left/right/up |
| Rear view | Hold Minus | Hold Minus or D-pad down | Right stick down | C-stick down |
| Menu select | 2 | A | B (bottom) | A |
| Menu back | 1 | B | Y (left) or A (right) | B or X |
| Pause/start | Plus | Plus | Plus | Start |
| Exit to Homebrew Channel | HOME or menu Exit | HOME or menu Exit | HOME or menu Exit | Menu Exit |

The layout follows [Wiipout](https://github.com/Mayo1970/Wiipout), which has no Drop, Hyperthrust or Rear view.

`Options > Control setup` has one page for each player. You can also open it from the pause menu. Each page sets that player's stick deadzone and turns their camera control on or off. When the camera control is off, the Nunchuk layout's D-pad steers and pitches, as the stick does, and only Minus gives the rear view.

`Options > Cheats` turns each cheat on or off. The unlock cheats do not change your real progress.

## Two players

1. Connect two controllers. Player 2 uses Wiimote 2 or GameCube port 2, with the same controls as Player 1.
2. In the main menu, select the two-player entry.
3. Select the race, then a team for each player.

Up to 4 ships race. The screen is split side by side or top and bottom: see **Split Screen** in the Video options.

## Other platforms

[BUILDING.md](BUILDING.md) describes Ship3out's own desktop, Android, Switch and web builds.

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
