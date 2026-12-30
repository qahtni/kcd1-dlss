DLSS FOR KINGDOM COME: DELIVERANCE @VERSION@
Kingdom Come: Deliverance (Steam, 1.9.8)
Author: mrtaxerman
@OPTI@
@OPTI@THIS IS THE DOWNLOAD WITH OPTISCALER @OPTI_VERSION@ INCLUDED: AMD FSR 2.2 / 3.1 / 4 or
@OPTI@Intel XeSS instead of NVIDIA DLSS, for AMD and Intel cards and for GeForce
@OPTI@GTX. On a GeForce RTX card take the standard download, it has DLSS.

The game renders the 3D picture at a lower resolution and
@STD@NVIDIA DLSS builds the full-resolution picture from it: more frames per second,
@OPTI@FSR or XeSS builds the full-resolution picture from it: more frames per second,
clean edges, menus and HUD at full sharpness. Frame generation is included (off by
default), and so is the 30 FPS Grass & Water Fix. No game file is changed.

WHICH DOWNLOAD
- GeForce RTX (20 series or newer), or a Mac: the standard download.
- AMD, Intel, GeForce GTX, Steam Deck: the OptiScaler download.
You need game version 1.9.8 from Steam. GOG and Epic are experimental. On any
other version (Xbox app too) the mod changes nothing and says so in its log.

INSTALL
Windows
  1. Extract the archive, for example to Downloads.
  2. Double-click Install-Windows.bat in the extracted folder.
  Not found? Drag the game folder onto Install-Windows.bat.
Steam Deck / Linux (Proton 9 or newer)
  1. Desktop Mode: extract the archive and exit Steam (right-click its icon).
  2. Right-click in the extracted folder > Open Terminal Here, and type
       bash Install-Linux-SteamDeck.sh
  Game somewhere else: add its path in quotes at the end of that line.
@STD@Mac with Apple silicon (CrossOver 26, the game already runs in a bottle)
@STD@  1. Extract the archive, quit Steam in the bottle and quit CrossOver.
@STD@  2. In the Terminal app type "bash " (with the space), drag Install-Mac.sh
@STD@     into the window and press Return. See ON A MAC below.
Do not install it with Vortex: its files belong in Bin\Win64, not in Mods.
On Epic that folder is Bin\Win64MasterMasterEpicPGO: read it wherever this file
says Bin\Win64. The installers find the right one themselves.

UPDATE: run the installer of the new version. It replaces the mod's own
files and keeps your KCDDLSS.ini.
UNINSTALL: KCDDLSS-Uninstall.bat in the game folder. Linux, with Steam closed:
bash KCDDLSS-Uninstall.sh
@STD@Mac: Uninstall-Mac.sh from the archive, the same way as the installer.
It removes only what the mod installed.

SETTINGS IN THE GAME: Options > Advanced Graphics
- DLSS / Upscaling: Off, DLAA, Ultra Quality, Quality, Balanced, Performance,
  Ultra Perf. At the first start the mod picks one for your screen:
    1080p, 1440p, 3440x1440, Steam Deck   Quality
    4K, 5120x1440                         Performance
    above 5K                              Ultra Performance
  More frames: one step down. Sharper: one step up. DLAA is your full
  resolution with DLSS as the anti-aliasing: the best picture, slower than Off.
- Sharpening: Off, Low, Medium, High.
@STD@- DLSS Model: Transformer (sharper, steadier) or CNN (older, a little faster).
- Frame Generation: see below.
All take effect at once, except switching frame generation on. Leave the
game's own resolution at your screen's; the mod does the rest. Its
anti-aliasing row does nothing while DLSS is on.
"Unsupported" in the first row: no upscaler works on this PC. The reason shows
on the screen for 20 seconds at every start and is in the log. Set
Mode = Native in KCDDLSS.ini to silence it.

FRAME GENERATION
Shows extra pictures between two frames of the game. Motion looks smoother;
the game itself does not run faster, and input feels a little slower.
1. Needs a DLSS mode or DLAA: it does nothing while DLSS / Upscaling is Off.
2. Set it to 2x, press Confirm and restart the game.
3. Turn VSync off (use G-Sync / FreeSync). With VSync on, a 60 Hz screen shows
   30 game frames and 30 generated ones.
Best from about 60 fps without it.
@STD@GeForce RTX 40 and 50 use DLSS Frame Generation (Windows 10 2004 or newer, with
@STD@"Hardware-accelerated GPU scheduling" on), everything else uses AMD FSR 3.
@STD@3x and 4x (RTX 50) are not tested: the author has no such card.
@OPTI@This download uses AMD FSR 3 for it on every card, always 2x.
"Fullscreen" becomes a borderless window: a game resolution with another shape
than the screen is stretched, so use the screen's own. Leave other frame
generation off (OptiScaler's, AMD Fluid Motion Frames, NVIDIA Smooth Motion).
@STD@
@STD@ON A MAC
@STD@- The game picks "Low" at its first start. Set Overall image quality yourself.
@STD@- "High Resolution Mode" of the bottle gives the full Retina resolution.
@STD@  MacBook Air M5, 2940x1912, High, in a village: 19 fps native, 39 with
@STD@  Performance; 32 after ten minutes, when it is hot.
@STD@- DLSS runs on Apple's MetalFX. No frame generation, and DLSS Model changes
@STD@  nothing. OptiScaler is not needed.
@STD@- The installer sets the bottle to D3DMetal with DLSS on (a bottle on DXMT
@STD@  stays on it). Game somewhere else:
@STD@    bash Install-Mac.sh "BOTTLE NAME" "/path/to/KingdomComeDeliverance"

IS IT ON?
Open the console (key left of 1) and type  r_DLSSInfo 1 : the corner of the
picture shows mode, resolutions and frame rate, or why it is not running.
r_DLSSInfo 0 hides it.

PROBLEMS
- No new rows in the menu: the mod was not loaded. Windows: run
  KCDDLSS-Report.bat in the game folder, it says why (often the antivirus).
  Linux: check the launch options (below).
- Black picture after the first start: tab out and back in once.
- Off, but jagged edges: pick the game's own anti-aliasing in the menu. (If
  you play without any on purpose: set it to off again after the first start.)
- Texture shimmer: MipBiasOffset = -0.5 in the ini.
- Reporting: post the text of KCDDLSS-Report.bat (Linux: Bin/Win64/
  KCDDLSS.log). For a crash or a picture fault: replace Bin\Win64\KCDDLSS.asi
  with debug\KCDDLSS.asi from the archive, repeat it, and send KCDDLSS.log and
  KCDDLSS.prev.log. They contain no personal data beyond the game's path.

KCDDLSS.ini (in Bin\Win64, read at every start; the menu writes its rows here)
Mode = Auto, DLAA, UltraQuality, Quality, Balanced, Performance,
  UltraPerformance, or Native (= Off). Auto picks from the table above.
Sharpness = 0 to 1. The menu's steps are 0, 0.3, 0.6, 0.9.
@STD@Preset = Transformer or CNN: the DLSS Model row.
@STD@FrameGeneration = 0 (off) or 2; GeForce RTX 50 also 3 or 4.
@OPTI@FrameGeneration = 0 (off) or 2.
StableBlur = 1: calms sparkling highlights in blurred backgrounds
  (conversations, menus) and flickering hair in front of them. 0 = off.
MipBiasOffset = -1.0: texture detail. Closer to 0 = softer, less shimmer.
GIFullRes = 1: finer global illumination, which looks blocky at DLSS render
  sizes otherwise. 0 = the game's own, faster. (Steam Deck: 0 from the first
  start; change it if you like.)
CleanMotionBlur = 1: draws the game's motion blur after the upscaler, so moving
  things keep smooth edges. 0 = the game's own. Needs Motion Blur on in the
  game's settings.
CleanScreenEffects = 1: draws the game's screen effects (drunk, hit on the
  head, poison, water, frost) after the upscaler, so they leave no hard copies
  behind moving things. 0 = the game's own.
InventoryFix = 1: smooth outline of the character in the inventory.
SmoothRipples = 1: water ripples move at the full frame rate. 0 = the game's own.
@STD@  Not on a Mac.
ShowInfo = 0: 1 always shows the status line.
For special cases, add the line yourself:
NgxDll = OptiScaler.dll: use this file in Bin\Win64 as the upscaler.
FrameGenerationType = FSR: always FSR 3. DLSS: try DLSS also on Linux.
FrameGenerationModel = 1: AMD's newest frame generation model (RX 9000).
VelocityDilate = 0 to 4: motion repair for hair and beards in pixels, 0 = off.
SaveOutputRes = 0: let the game save the low resolution.
Prereq = 0: do not set the game settings below. MenuRows = 0: no menu rows.
Exec = name value; name value: console commands to run at the start.

WHAT IT CHANGES IN THE GAME, in memory only, while DLSS is on:
r_FullscreenNativeRes 1, r_AntialiasingMode 0, r_MotionVectors 1,
r_MotionBlurGBufferVelocity 1; with GIFullRes also e_svoTI_LowSpecMode 3,
e_svoTI_ResScaleBase 0, e_svoTI_ConeMaxLength 16, e_svoTI_DiffuseConeWidth 32.
It works next to other mods; the menu rows are added to whichever menu page is
loaded.

INSTALL BY HAND
Copy into Bin\Win64, on Epic Bin\Win64MasterMasterEpicPGO (always the folder
with KingdomCome.exe, not Win64Shared), from install\:
@STD@KCDDLSS.asi, KCDDLSS.ini, nvngx_dlss.dll, version.dll, a second copy of
@STD@version.dll named dinput8.dll, and the .dll files of FrameGeneration.
@OPTI@KCDDLSS.asi, KCDDLSS.ini, version.dll, a second copy of version.dll named
@OPTI@dinput8.dll, the .dll files of FrameGeneration and the contents of OptiScaler.
@OPTI@Set NgxDll = OptiScaler.dll in KCDDLSS.ini.
Linux: launch options  WINEDLLOVERRIDES="version=n,b" %command%
Anything that was there: variables (NAME=value) go in front, and a wrapper such
as gamemoderun stays directly before %command%.
@STD@Mac: in CrossOver set the bottle to D3DMetal with DLSS on; in Wine
@STD@Configuration > Libraries add "version" (native, then builtin).

IN THE ARCHIVE
KCDDLSS.asi (the mod), debug\KCDDLSS.asi (the same with a long log),
version.dll (Ultimate ASI Loader 10.0.2 by ThirteenAG, MIT; it loads the mod),
@STD@nvngx_dlss.dll (NVIDIA DLSS @DLSS_VERSION@), FrameGeneration (AMD FSR 3; NVIDIA DLSS
@STD@Frame Generation with Streamline 2.14.16).
@OPTI@OptiScaler @OPTI_VERSION@ with AMD's and Intel's files, FrameGeneration (AMD FSR 3).
The licences are beside the files. The scripts are plain text.
@STD@AMD or Intel card with this download: OPTISCALER.txt.
@OPTI@About OptiScaler, FSR 4 and XeSS: OPTISCALER.txt.
Tested on Windows 11 (RTX 4070), Bazzite Linux (RX 9070 XT), a Steam Deck and a
MacBook Air M5 (macOS 27.2, CrossOver 26.3).

CHANGES
@VERSION@
- Fixed: with Frame Generation on, blood and other effects over the whole screen
  ran at the game's own frame rate, with speckles inside the blood drops.
- Fixed: grass and bushes in the blurred background sparkled when a conversation
  started.
- Fixed: the motion blur fix of 2.0.4 did not work in conversations.
- Fixed: the installer sets the old water plugin of the 30 FPS Grass & Water Fix
  (KCDWater.asi) aside now. It kept the built-in water fix off.
- Fixed (Windows): with letters outside English in the path of the game, the
  uninstaller could empty the load order of other mods (Mods\mod_order.txt).
2.0.4
- Fixed: with Motion Blur on, everything that moved had jagged edges behind the
  blur, in every mode (KCDDLSS.ini: CleanMotionBlur = 0 turns this off).
- Fixed: with Frame Generation on, strips above and below the picture could flash
  up at the start of a conversation.
2.0.3
- Fixed: hair flickered at its edges in front of a blurred background, most of
  all in conversations. It also keeps its thin strands there now.
- Fixed: water ripples moved unevenly below 40 fps.
2.0.2
- Fixed: things close to the camera turned blurry while the picture stood still,
  most of all the table of the dice game.
- Fixed: with AMD FSR 3 frame generation the frame rate took 10 to 20 seconds to
  come back after saving the game. Now about 1 to 2.
- New: smooth water ripples, from the 30 FPS Grass & Water Fix.
@OPTI@2.0.1
@OPTI@- Fixed: on Linux and Steam Deck with Frame Generation on, the game froze for good
@OPTI@  after a change of the DLSS mode.
2.0
- The finished version.
- Sparkling highlights in the blurred background of conversations and menus
  are calmer (KCDDLSS.ini: StableBlur = 0 turns this off).
@OPTI@- OptiScaler 0.9.5 with FSR 4.1.2 (was 0.9.4): FSR 4 also on Radeon RX 6000.
1.2.1
- Fixed: changing the mode in the pause menu turned the picture white until the
  game went on.
1.2.0
- New: Macs with Apple silicon through CrossOver 26 (Install-Mac.sh).
- New: Sharpening row in the menu.
- New: the first start picks the mode for your screen (Mode = Auto).
- New: status line (r_DLSSInfo 1), and a message when nothing can upscale.
- Off brings back the game's own anti-aliasing and your own resolution.
- Less work for the processor in every frame.
- Frame generation: no frozen picture after a driver failure, and off frees its
  memory.
- Updating replaces old DLSS and frame generation files.
1.1.0
- New: frame generation, off by default.
Older versions: https://github.com/qahtni/kcd1-dlss (CHANGELOG.md)
