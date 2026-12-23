# Installation

These are the full steps to build Wiipout3, add the data from your own disc and start the game on a Wii. To skip the build, download the app from the [Releases page](https://github.com/Mayo1970/Wiipout3-Wii/releases). For the short version, see the [quick start](README.md#quick-start).

## Requirements

- A Wii, or a Wii U in vWii mode, with the Homebrew Channel.
- An SD card or a USB drive, formatted as FAT32.
- Your own disc image of WipEout 3: Special Edition, European (PAL) release, `SCES-02845`: a CUE with all its BIN files, or a CHD.
- Docker, running, to build the app.
- Node.js with npm, and `tar`, to make the page that converts the disc image.

Run the commands from the root of this repository.

## Build

Linux, macOS or Git Bash:

```
tools/docker-make.sh wii-dist
```

Windows PowerShell:

```
tools/docker-make.ps1 wii-dist
```

The first build downloads the devkitPPC Docker image. The output is in `dist/apps/wiipout3/`. To change the black border around the picture or use the software rasteriser, see [Build options](#build-options).

## Install

1. Copy the folder `dist/apps/wiipout3/` into the `apps/` folder at the root of the SD card or USB drive. Create `apps/` if it is missing.
2. Check that the file `apps/wiipout3/boot.dol` exists on the card or drive.

## Add the game data

The game data is copyrighted and is not included. The Wii does not read the disc image. You convert it once, with a page that you build and open in your browser. No file leaves your computer.

If your disc image is a CHD, read [CHD images](#chd-images) first.

1. Make the page:

   ```
   node tools/make_converter.mjs
   ```

2. Open `build/converter/index.html` in a browser.
3. Select the CUE file together with all its BIN files, then select **Convert**. This can take some minutes.
4. Look at the checksum result. The page compares your disc data with a copy that matches [Redump](http://redump.org/). It shows `CHECKSUM OK` or `CHECKSUM FAIL`. If it fails, check your disc image. The page offers the downloads even after a failure.
5. Download one of the two files:
   - **`wiipout3.evil` (recommended):** all the game data in one file. Put it next to `boot.dol`. Keep the file name.
   - **`wiipout3-assets.zip`:** the same data as separate files. Unzip it and put the `assets` folder next to `boot.dol`.

The final tree on the card or drive looks like this:

```
apps/wiipout3/
  boot.dol
  meta.xml
  icon.png
  LICENSE
  wiipout3.evil      (recommended)
  assets/            (only without wiipout3.evil)
    manifest.txt
    files/
    music/original/
```

### CHD images

The page does not read CHD files. Change the CHD to CUE and BIN with `chdman extractcd`, then follow the steps above.

You can use the PC data tool instead of the page. It reads the CHD and makes the `assets` folder, not `wiipout3.evil`. It needs `make`, and Docker must be running:

```
make data-tool IMAGE=/path/to/disc.chd
```

The output goes to `build/datatool/assets/`. Copy that folder to `apps/wiipout3/assets/` on the card or drive. To use another output folder, add `OUT=dir`.

## Launch the game

1. Put the SD card or USB drive in the console.
2. Open the Homebrew Channel and start **Wiipout3 Special**, the name the app has there.
3. To return to the Homebrew Channel, press HOME. With a GameCube pad, select Exit in the main menu.

For the buttons on each controller, see [Wii controls](README.md#wii-controls).

If the game shows an error about its data:

- `is damaged or incomplete`: copy `wiipout3.evil` again. The game also shows `game data not found` if it finds no other data.
- `game data not found` alone: check that `apps/wiipout3/` contains `wiipout3.evil`, with that exact name, or `assets/manifest.txt`.

The game looks for `wiipout3.evil` on the SD card, then on the USB drive. If it finds no usable `.evil` file, it looks for the `assets` folder in the same order.

## Save files

The game writes these files in `apps/wiipout3/`, on the drive that has the game data. It does not write to the Wii NAND.

| File | Content |
|---|---|
| `memcard/card1.mcd`, `memcard/card2.mcd` | The memory cards, in the raw 128 KiB PlayStation format. Desktop Ship3out and most emulators use the same format. |
| `timetrials/*.trial` | Your Time Trial runs, for the ghost. Desktop Ship3out reads them too. |
| `wiipout3.cfg` | The settings: language, sound, screen, movie skipping, game setup, player names, button setup, stick deadzones, camera control and cheats. |

The game makes missing memory cards at the start, and `wiipout3.cfg` after you first change a setting. If it cannot read a card file, it keeps the file and does not use it.

The game saves by itself. It saves progress and records when they change, and the settings about one second after the last change. Saves run in the background. If you exit the game or press the power button, the console waits for them to finish. If you cut the power, a save that is still running can be lost, so turn the console off with the power button.

A `.bak` file is the old copy of a file that the game is replacing. If the power goes off at that moment, the game restores the old card or settings at the next start.

## Build options

Add an option to the end of the build command, as in `tools/docker-make.sh wii-dist WII_GX=0`. Each build replaces the app in `dist/apps/wiipout3/`, so copy `boot.dol` to the card or drive again.

- `WII_SAFE_AREA=N` sets the black border on each side of the picture to N percent. The default is 7, because a TV can hide the edges. Make does not track this option, so delete `build/wii/wii/video.o` before each build that changes it. With `WII_GX=0`, the file is `build/wii-soft/wii/video.o`.
- `WII_GX=0` draws with a software rasteriser instead of the Wii's GPU (GX). It is slower.
