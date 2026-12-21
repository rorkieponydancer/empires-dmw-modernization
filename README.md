# Empires: Dawn of the Modern World modernization

A Direct3D 9 proxy (`DX8HRTnLDisplay.dll`) for the stock GOG v1.3 game. It does not include the game, the HD textures, or a patched executable.

## Features

- 4K and widescreen rendering, including the in-game options list.
- 4x HD texture loader (`hd=1`, `hd_set=4`) through `edmw_hd.idx` and a `textures_hd` folder.
- In-game zoom slider on the video page.
- WASD camera panning, alongside the arrow keys.
- Snow climate on random maps, including the choice the host sends in multiplayer.
- Minimap flare bitmap for a live flare request.
- Vicar ability numbers applied to the other priests when the database loads.

Copy `edmw_d3d.ini.example` to `edmw_d3d.ini` and edit that copy. Every `*_diag` flag in the example is 0.

The 4x texture pack and a ready-to-copy mod folder are at <https://drive.google.com/file/d/1hqTuJkAb1Ip1kcUy6EA51uZlSharoeLt/view?usp=sharing>.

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

1. In the game folder, rename the stock `DX8HRTnLDisplay.dll` to `DX8HRTnLDisplay.orig`.
2. Copy the compiled `DX8HRTnLDisplay.dll` and your `edmw_d3d.ini` next to that file.
3. For HD art, also add `edmw_hd.idx` and `textures_hd\` from the pack linked above.

The proxy loads `DX8HRTnLDisplay.orig`. Keep your own legally obtained game files. This repository does not distribute them.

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
