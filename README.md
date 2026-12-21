# Empires: Dawn of the Modern World modernization

A Direct3D 9 proxy (`DX8HRTnLDisplay.dll`) for the stock GOG v1.3 game. It does not include the game, the HD textures, or a patched executable.

## Features

- 4K and widescreen rendering, including the in-game options list.
- 4x HD texture loader (`hd=1`, `hd_set=4`) through `edmw_hd.idx` and a `textures_hd` folder.
- In-game zoom slider on the video page.
- WASD camera panning, alongside the arrow keys.
- Climate selector
- Snow climate on random maps, including the choice the host sends in multiplayer.

Copy `edmw_d3d.ini.example` to `edmw_d3d.ini` and edit that copy. Every `*_diag` flag in the example is 0.

A ready-to-copy mod folder is at <https://drive.google.com/file/d/1hqTuJkAb1Ip1kcUy6EA51uZlSharoeLt/view?usp=sharing>.

## Build

Install a 32-bit LLVM MinGW toolchain. `build.bat` looks for `i686-w64-mingw32-clang.exe` in `%LLVM_MINGW%`, then in `C:\Tools\llvm-mingw\bin`, then on `PATH`.

```
set LLVM_MINGW=C:\Tools\llvm-mingw\bin
build.bat
```

The DLL is written to `DX8HRTnLDisplay.dll` in this folder.

`exports.def`, `fwd.S`, `stubs.S`, and `names.inc` are already checked in, so the build does not need the original display DLL. To regenerate those stubs from a stock DLL, set `ORIG_DLL` to its path before running `build.bat`.

`gen_climate_ui.py` is not part of the DLL build. It rewrites `climate_ui_records.inc` from a `dbuicontrols.dat` you pass on the command line.

## Install

### Option 1: Ready-to-use mod pack (easiest)
1. Start with a clean **GOG v1.3** install (back up your folder first).
2. Download and extract the `.rar` from [Google Drive](https://drive.google.com/file/d/1hqTuJkAb1Ip1kcUy6EA51uZlSharoeLt/view?usp=sharing).
3. Copy all files and folders *inside* the extracted mod folder directly into your main `Empires: DMW` folder and overwrite when prompted.
4. Launch `Empires_DMW.exe` as normal.

### Option 2: Building `DX8HRTnLDisplay.dll` from source
1. In your stock GOG v1.3 game folder, rename `DX8HRTnLDisplay.dll` to `DX8HRTnLDisplay.orig`.
2. Copy your compiled `DX8HRTnLDisplay.dll` and `edmw_d3d.ini` (copied from `edmw_d3d.ini.example`) next to it.
3. For 4x HD textures, also copy `edmw_hd.idx` and `textures_hd\` from the Google Drive pack.

## Widescreen floats in the stock exe

Stock GOG v1.3 `Empires_DMW.exe` stores two camera and widescreen float groups in the file. This proxy does not write them. A 16-byte window at each file offset is enough to retarget a stock exe. Image base is `0x400000`, and these file offsets match the addresses minus that base.

File offset `0x3EE8A2` (floats aligned at `0x3EE8A0`):

| Float | Stock | Widescreen |
|---|---:|---:|
| near-side inset | -26 | -28 |
| far clip | 70 | 100 |

File offset `0x3FA36C`:

| Float | Stock | Widescreen |
|---|---:|---:|
| horizontal scale | 54 | 77.14286 |
| matching far value | 70 | 100 |
| width factor | 0.0625 | 0.04375 |

The fourth float in that 16-byte window, about 1.31, stays unchanged. Do not write the live camera slots at `0x7EE8A0` or `0x7EE8A4`. Those move while you play.

## License

The Direct3D 8 to 9 translation layer is crosire's d3d8to9, BSD 2-Clause. See `d3d8to9/LICENSE.md`. Copyright 2015 Patrick Mours.
