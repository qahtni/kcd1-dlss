# Native DLSS Support - True Upscaling

A plugin for **Kingdom Come: Deliverance** (the first game) that replaces the game's plain "native resolution" stretch with NVIDIA DLSS Super Resolution. AMD and Intel cards get FSR 3.1, FSR 4 or XeSS through OptiScaler.

Problems: open an issue or reply on Nexus with the text from `Report-Windows.bat` (Linux: `Bin\Win64\KCDDLSS.log`).

How it works: [HOW-IT-WORKS.md](HOW-IT-WORKS.md). Changes: [CHANGELOG.md](CHANGELOG.md).

## What you get

- New rows in Options > Advanced Graphics: **DLSS / Upscaling** (Off, DLAA, Ultra Quality, Quality, Balanced, Performance, Ultra Perf), **Sharpening** and **DLSS Model** (Transformer, CNN). They switch live. The first start picks the mode for your screen.
- A status line (`r_DLSSInfo 1` in the console): mode, resolutions, frame rate, or the reason why nothing is upscaled.
- **Frame Generation** (off by default): 2x with DLSS Frame Generation on GeForce RTX 40 / 50, FSR 3 on every other card and on Linux. RTX 50 also gets 3x and 4x, which are untested. Turn VSync off, and restart the game after switching it on.
- HDR: works together with the KCD HDR plugin (KCDHDR), frame generation included.
- Less blocky global illumination at DLSS render sizes, a smooth character outline in the inventory, the [30 FPS Grass & Water Fix](https://github.com/qahtni/kcd1-30fps-grass-fix) built in.
- No game file is changed. Everything is set in memory at start.

## Download

From the [Releases page](https://github.com/qahtni/kcd1-dlss/releases/latest) or Nexus Mods:

- `KCDDLSS-<version>.7z`: NVIDIA GeForce RTX 20 series or newer, and Macs. DLSS included.
- `KCDDLSS-<version>-OptiScaler.7z`: AMD, Intel, GeForce GTX, Steam Deck. OptiScaler included and set up.

Needs game version 1.9.8 (Steam; GOG and Epic are experimental) and Windows, Linux / Steam Deck with Proton 9 or newer, or a Mac with Apple silicon and CrossOver 26.

## Install

- **Windows:** extract, double-click `Install-Windows.bat`.
- **Steam Deck / Linux:** Desktop Mode, exit Steam, run `bash Install-Linux-SteamDeck.sh` in the extracted folder.
- **Mac (Apple silicon, CrossOver 26):** quit Steam in the bottle and CrossOver, then run `bash Install-Mac.sh` in the extracted folder. The game starts at Low on a Mac, set the quality yourself.
- **By hand:** copy the files in `install\` (and the .dll files in `install\FrameGeneration`) into the folder with `KingdomCome.exe`: `Bin\Win64`, on Epic `Bin\Win64MasterMasterEpicPGO`. On Linux add the launch option `WINEDLLOVERRIDES="version=n,b" %command%`.

It works when `Bin\Win64\KCDDLSS.log` has a line like `dlss: CreateFeature 1920x1080 -> 3840x2160 Performance ... result 0x1`.

Uninstall: `KCDDLSS-Uninstall.bat` or `bash KCDDLSS-Uninstall.sh` in the game folder.

## Settings

`Bin\Win64\KCDDLSS.ini`: `Mode`, `Preset`, `FrameGeneration`, `Sharpness`, `MipBiasOffset`, `GIFullRes`, `InventoryFix`, `ShowInfo`. The rest is in the archive's `README.txt`.

## Building from source

Needs mingw-w64, python3 and 7z.

```sh
tools/asi/build.sh                                     # -> tools/asi/out/KCDDLSS.asi and KCDDLSS-debug.asi
WHGAME_DLL=/path/to/WHGame.dll tools/asi/test.sh       # offline test, needs wine and your own stock Steam 1.9.8 WHGame.dll
release/build_release.sh <version> dinput8.dll UAL-LICENSE nvngx_dlss.dll DLSS-LICENSE.txt   # -> dist/KCDDLSS-<version>.7z
```

The third-party files are not stored here: see [THIRD_PARTY.md](THIRD_PARTY.md) and the header of `release/build_release.sh`.

## Credits and licence

By mrtaxerman. NVIDIA DLSS and DLSS Frame Generation (NVIDIA RTX SDKs licence), [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline) (MIT), AMD FidelityFX frame generation (AMD licence), [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG (MIT), [OptiScaler](https://github.com/optiscaler/OptiScaler) (GPL-3.0, only in the OptiScaler download). The code here is public domain under [The Unlicense](LICENSE), except the MIT-licensed SDK headers in `tools/asi/ffx` (AMD) and `tools/asi/sl` (NVIDIA); game files are not included.
