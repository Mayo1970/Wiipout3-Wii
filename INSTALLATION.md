# Installation

**The Wii build is in development. The steps below describe the planned release. Some commands do not exist yet.**

## Requirements

1. A Wii, or a Wii U in vWii mode.
2. The Homebrew Channel installed on the console.
3. An SD card or a USB drive, formatted as FAT32.
4. Your own disc image of WipEout 3: Special Edition, European (PAL) release, `SCES-02845`. A CUE with all its BIN files, or a CHD.

## Build

Build the app with one of these commands:

```
tools/docker-make.sh wii-dist
tools/docker-make.ps1 wii-dist
```

The `docker-make` scripts build in the devkitPPC Docker image (`devkitpro/devkitppc:20261102`).

The output is in `dist/apps/wiipout3/`.

The game draws with the Wii's GPU (GX). `tools/docker-make.sh wii-dist WII_GX=0` builds the software rasteriser instead. It is slower and stays as a fallback.

The picture has a black border of 7% on each side, because a TV hides the edges. `wii-dist WII_SAFE_AREA=N` changes it to N percent. Make does not track this flag, so delete `build/wii/wii/video.o` first.

## Install

1. Copy the `apps/wiipout3/` folder to the root of the SD card or USB drive.
2. Check the result. The file `sd:/apps/wiipout3/boot.dol` (or `usb:/apps/wiipout3/boot.dol`) must exist.

## Add the game data

The game data is not included. It is copyrighted. You must supply it.

The Wii does not read the disc image. A PC tool extracts the data once. It runs in Docker:

```
make data-tool IMAGE=/path/to/disc.cue
```

1. Run the command with the path to your CUE or CHD file. Docker must be running.
2. The output goes to `build/datatool/assets/`. To use another folder, add `OUT=dir`.
3. Copy `build/datatool/assets/` to `apps/wiipout3/assets/` on the SD card or USB drive.

The final tree looks like this:

```
apps/wiipout3/
  boot.dol
  meta.xml
  icon.png
  LICENSE
  assets/
    manifest.txt
    files/
    music/original/
```

## Save files

The game writes these files in `apps/wiipout3/`, on the drive that has the game data. It makes the missing ones at the start. It does not write to the Wii NAND.

| File | Content |
|---|---|
| `memcard/card1.mcd`, `memcard/card2.mcd` | The memory cards, in the raw 128 KiB PlayStation format. Desktop Ship3out and most emulators use the same format. |
| `timetrials/*.trial` | Your Time Trial runs, for the ghost. Desktop Ship3out reads them too. |
| `wiipout3.cfg` | The settings: language, sound, game setup, player names and button setup. |

The game saves by itself. It saves progress and records when they change, and the settings about one second after the last change. Saves run in the background. An exit or the power button waits for them, so do not cut the power during a save.

A `.bak` file is the old copy of a file that the game is replacing. If the power goes off at that moment, the game takes the old card or settings back at the next start.

## Launch the game

1. Insert the SD card or USB drive.
2. Start the Homebrew Channel.
3. Select Wiipout3.
4. Press HOME to return to the Homebrew Channel.

## Controls

See the "Wii controls" section in [README.md](README.md#wii-controls).
