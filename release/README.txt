DLSS FOR KINGDOM COME: DELIVERANCE @VERSION@
Kingdom Come: Deliverance (Steam, 1.9.8)
Author: mrtaxerman
@OPTI@
@OPTI@THIS IS THE DOWNLOAD WITH OPTISCALER @OPTI_VERSION@ INCLUDED, for AMD and Intel
@OPTI@cards (and NVIDIA cards that prefer FSR or XeSS): it upscales with AMD FSR
@OPTI@2.2 / 3.1 / 4 or Intel XeSS instead of NVIDIA DLSS, and the installers set
@OPTI@it up. On a GeForce RTX card take the standard download, it has DLSS.

The game has no modern upscaler. Its only way to run cheaper is the
"native resolution" option, which renders the scene at 720p or 900p and
stretches it to the screen with a plain filter, which looks terrible. This
mod puts NVIDIA DLSS (Super Resolution) in that place: the scene is
rendered at a lower resolution and DLSS builds the full-resolution picture
from it, with the game's own camera motion vectors, its moving-object
motion vectors, a camera jitter added by the mod, and texture detail kept
sharp (mip bias). On AMD and Intel cards the same hook drives FSR 3.1,
FSR 4 or XeSS through OptiScaler, see OPTISCALER.txt.

Frame generation is in it too (off by default): NVIDIA DLSS Frame
Generation on GeForce RTX 40 and 50, AMD FSR 3 on every other card.

The mod also contains the 30 FPS Grass Fix (grass animates at the real
frame rate) and removes the forced sharpening in conversations.

REQUIREMENTS
@STD@- NVIDIA GeForce RTX 20 series or newer with a current driver (the shipped
@STD@  DLSS is version @DLSS_VERSION@). Other cards: OPTISCALER.txt.
@OPTI@- Any DirectX 11 graphics card. FSR 4 needs a Radeon RX 7000 / 9000;
@OPTI@  XeSS runs best on Intel Arc. Details: OPTISCALER.txt.
- Frame generation (optional): any of these cards. DLSS Frame Generation
  needs a GeForce RTX 40 or 50, Windows 10 2004 or newer and "Hardware-
  accelerated GPU scheduling" on (Windows Settings > Display > Graphics).
- Windows, or Steam Deck / Linux with Proton (installer included).
@STD@- Or a Mac with Apple silicon and CrossOver 26 (installer included): DLSS runs
@STD@  on Apple's MetalFX there. See INSTALL ON A MAC.
- Game version 1.9.8 (Steam). On any other version the plugin finds nothing
  it knows, changes nothing and says so in KCDDLSS.log.

FILES IN THIS ARCHIVE
- install\KCDDLSS.asi: the mod, a plugin. When the game starts it hooks the
  renderer in memory. No game file is changed.
- install\KCDDLSS.ini: the settings (DLSS mode, preset, sharpness, ...).
  Read at every game start. Kept on reinstall.
@STD@- install\nvngx_dlss.dll: NVIDIA DLSS @DLSS_VERSION@ (NVIDIA RTX SDKs
@STD@  licence, install\NVIDIA-DLSS-LICENSE.txt). Kept if one is already there.
@OPTI@- install\OptiScaler\: OptiScaler @OPTI_VERSION@ (OptiScaler.dll, OptiScaler.ini and the
@OPTI@  AMD FSR and Intel XeSS files it uses), their licences in
@OPTI@  install\OptiScaler\Licenses. OPTISCALER.txt says where the source code is.
- install\FrameGeneration\: AMD FSR 3 Frame Generation
@STD@  (amd_fidelityfx_framegeneration_dx12.dll), NVIDIA DLSS Frame Generation
@STD@  (nvngx_dlssg.dll) and NVIDIA Streamline 2.14.16, which runs it (sl.*.dll),
@OPTI@  (amd_fidelityfx_framegeneration_dx12.dll)
  with their licences.
- install\version.dll: Ultimate ASI Loader 10.0.2 by ThirteenAG (MIT
  licence, install\Ultimate-ASI-Loader-LICENSE.txt). It loads .asi plugins.
  The installer also puts a second copy next to it as dinput8.dll, for PCs
  where another program makes the game skip version.dll.
- debug\KCDDLSS.asi: the same mod with full diagnostics in KCDDLSS.log.
  Only for bug reports, see REPORTING A PROBLEM.
- Install-Windows.bat, Uninstall-Windows.bat
- Install-Linux-SteamDeck.sh, Uninstall-Linux-SteamDeck.sh
@STD@- Install-Mac.sh, Uninstall-Mac.sh
  Plain text: open them in a text editor to see exactly what they do.
- OPTISCALER.txt: FSR / XeSS on AMD, Intel (and NVIDIA) through OptiScaler.

INSTALL (WINDOWS)
1. Extract the archive anywhere, for example to Downloads.
2. Double-click Install-Windows.bat in the extracted folder.
It finds the game in your Steam libraries (else GOG / Epic default folders)
@STD@and copies the mod, its settings, DLSS, the loader and the frame generation
@STD@files to Bin\Win64.
@OPTI@and copies the files to Bin\Win64 (the mod, its settings, the loader, the
@OPTI@frame generation file and OptiScaler), then sets NgxDll = OptiScaler.dll in KCDDLSS.ini.
If it can't find the game, drag the game folder onto Install-Windows.bat.
Windows needs no launch options.
If you have the standalone 30 FPS Grass Fix, the installer sets it aside
(KCDGrassFix.asi.off) because this mod contains the same fix.

INSTALL ON STEAM DECK / LINUX
1. Switch to Desktop Mode and extract the archive anywhere, for example to
   Downloads.
2. Exit Steam: right-click the Steam icon in the taskbar > Exit Steam.
3. Right-click an empty spot in the extracted folder > Open Terminal Here,
   type
     bash Install-Linux-SteamDeck.sh
   and press Enter.
It finds the game in every Steam library (SD card included, also Flatpak
Steam) and in ~/Games (Heroic, Lutris), copies the files to Bin/Win64
and tells Proton to load version.dll from the game folder (Proton prefers its
own built-in version.dll otherwise, and the mod would not load). It does
that in two places: the game's launch options in Steam get
WINEDLLOVERRIDES="version=n,b" in front of what is already there (Steam
must be closed for this, it rewrites its settings when it exits), and the
game's Proton prefix gets the same setting (works with Steam running, but
only after the game has been started once). If neither was possible, the
installer shows the exact launch options to type in: right-click the game >
Properties > General > Launch Options. For a game somewhere else:
  bash Install-Linux-SteamDeck.sh "/path/to/KingdomComeDeliverance"
@STD@Proton 9 or newer. DLSS on Linux needs the NVIDIA driver; AMD and Intel
@STD@cards use OptiScaler, see OPTISCALER.txt (on Linux that is one Proton
@STD@switch, no files to copy).
@OPTI@Proton 9 or newer. OptiScaler is loaded from the game folder, so no
@OPTI@OptiScaler Proton build is needed; see OPTISCALER.txt.

@STD@INSTALL ON A MAC (CROSSOVER)
@STD@The game has to run in CrossOver already (Windows Steam in a bottle).
@STD@1. Extract the archive, for example to Downloads.
@STD@2. Quit the game, quit Steam in the bottle (menu Steam > Exit) and quit the
@STD@   CrossOver app.
@STD@3. Open the Terminal app, type "bash " (with the space), drag Install-Mac.sh
@STD@   into the Terminal window and press Return.
@STD@It finds the game in your bottles, copies the mod, its settings and the
@STD@loader to Bin/Win64, sets the bottle to D3DMetal (DXMT stays if you had
@STD@chosen it) with CrossOver's DLSS switch on, and makes this one game load
@STD@version.dll from its folder. For a game somewhere else:
@STD@  bash Install-Mac.sh "BOTTLE NAME" "/path/to/KingdomComeDeliverance"
@STD@By hand: copy install/KCDDLSS.asi, KCDDLSS.ini and version.dll to Bin/Win64;
@STD@in CrossOver set the bottle's graphics to D3DMetal and switch DLSS
@STD@on; in Wine Configuration > Libraries add "version" (native, then builtin).
@STD@Good to know on a Mac:
@STD@- The game picks "Low" by itself at its first start, because it misreads the
@STD@  Mac's video memory. Set Settings > Graphics Settings > Overall image
@STD@  quality yourself.
@STD@- For the full Retina resolution switch on "High Resolution Mode" for the
@STD@  bottle in CrossOver. MacBook Air M5, 2940x1912, High, in a village: 19 fps
@STD@  native, 39 Performance.
@STD@- A Mac without a fan gets slower when it is hot. The same MacBook Air after
@STD@  10 minutes and more, flying over the whole map: 28 fps Quality, 32
@STD@  Performance, 38 Ultra Performance.
@STD@- Frame generation is not available, and the DLSS Model row changes nothing
@STD@  (MetalFX has one model).
@STD@- OptiScaler is not needed.
@STD@- DXMT works too, and as fast. DXMT before 0.81 lacks a function the Steam
@STD@  overlay needs, so the game closes at its start; the mod adds it.
@STD@
INSTALL BY HAND (NO SCRIPT)
To open the game folder: in Steam, right-click Kingdom Come: Deliverance >
Manage > Browse local files.
@STD@1. Copy install\KCDDLSS.asi, install\KCDDLSS.ini, install\nvngx_dlss.dll
@STD@   and install\version.dll into Bin\Win64 (the folder with KingdomCome.exe).
@STD@   Copy version.dll a second time and name the copy dinput8.dll.
@OPTI@1. Copy install\KCDDLSS.asi, install\KCDDLSS.ini, install\version.dll and
@OPTI@   the contents of install\OptiScaler (not its Licenses folder) into Bin\Win64
@OPTI@   (the folder with KingdomCome.exe). In Bin\Win64\KCDDLSS.ini set the line
@OPTI@   NgxDll = OptiScaler.dll. Copy version.dll a second time and name the
@OPTI@   copy dinput8.dll.
   For frame generation also copy the .dll files of install\FrameGeneration
   into Bin\Win64.
   Coming from BETA 1 or 2: delete the folder Mods\KCDDLSS (and its line in
   Mods\mod_order.txt); the plugin draws the menu rows itself now.
2. Steam Deck / Linux only: set the game's launch options to
     WINEDLLOVERRIDES="version=n,b" %command%
   If there was something in the box already, keep it after %command%.

WHAT THE MOD DOES AT EVERY START
No user.cfg or profile edits are needed. At start, and again whenever the
game's settings menu puts its own values back, the plugin sets:
- r_FullscreenNativeRes 1: the scene renders at the DLSS render size, the
  UI at your screen size. Leave the game's "native resolution" option
  alone, the mod owns it.
- r_AntialiasingMode 0: the game's SMAA/TAA is off, DLSS does the
  anti-aliasing.
- r_MotionVectors 1 and r_MotionBlurGBufferVelocity 1: the motion data
  DLSS needs (motion blur itself stays whatever you set).
- e_svoTI_LowSpecMode 3 and e_svoTI_ResScaleBase 0: the global illumination
  (SVOGI) buffer is a third of the render size on every graphics preset. The
  game's own size is 1/3 (Ultra) down to 1/8 (Low) of it, which at a DLSS
  render size shows as blocks in shaded areas. With it: e_svoTI_ConeMaxLength 16
  and e_svoTI_DiffuseConeWidth 32. Costs some GPU time on the lower presets; GIFullRes = 0 in the ini, or r_DLSSGI 0 in the console,
  keeps the game's own values.
  On a Steam Deck (the device itself; a PC running SteamOS or Bazzite is
  not one) the mod sets GIFullRes = 0 in the ini at its first start, once.
  After that the value is yours: GIFullRes = 1 turns it on.
Your screen resolution and everything else in the options stay yours. The
values are set in memory only and are not written to your profile.

THE DLSS SETTINGS IN THE GAME'S MENU
Options > Advanced Graphics has three new rows:
- "DLSS / Upscaling": Off, DLAA, Ultra Quality, Quality, Balanced,
  Performance, Ultra Perf (= Ultra Performance; the menu field is too
  narrow for the full word). Off = no DLSS, native resolution. DLAA =
  native resolution with DLSS as the anti-aliasing: the best picture, and
  it costs more than Off. The others render at 0.83 / 0.67 / 0.58 / 0.5 /
  0.33 of your screen size.
- "DLSS Model": Transformer (the DLSS 4 model: sharper, more stable, a
  little more GPU time) or CNN (the classic DLSS 3 model).
- "Frame Generation": Off or 2x; on a GeForce RTX 50 also 3x and 4x. See
  the next section.
On a PC without an upscaler (no NVIDIA card and no OptiScaler) the DLSS rows
show "Unsupported" and cannot be changed; the game renders at native size.
The DLSS rows switch live (no Apply needed; Apply is fine too) and are saved into
Bin\Win64\KCDDLSS.ini (Mode = and Preset =), so they stick across starts.
If the rows are missing, KCDDLSS.log says why (a "menu:" line); all
can always be set in the ini instead. A few of the mod's lines (version,
mode and model changes, failures) also appear in the game's console (tilde
key) and in kcd.log, prefixed [KCDDLSS]; the full log is
Bin\Win64\KCDDLSS.log.

FRAME GENERATION (off by default)
Shows extra frames between two frames of the game, so motion looks smoother.
The game itself does not run faster, and it adds a little input delay.
1. Pick a DLSS mode or DLAA in the "DLSS / Upscaling" row.
2. Set "Frame Generation" to 2x, press Confirm and restart the game. After
   that it can be switched off and on again without a restart.
3. Turn VSync off (use G-Sync / FreeSync if you have it). With VSync on, a
   60 Hz screen shows 30 game frames + 30 generated ones.
It feels best from about 60 fps without it.
@STD@GeForce RTX 40 and 50 use DLSS Frame Generation, every other card and Linux
@STD@use AMD FSR 3. If DLSS Frame Generation cannot start, the mod takes FSR 3
@STD@and KCDDLSS.log says why ("fg:" lines).
@STD@3x and 4x are NOT TESTED: the author has no GeForce RTX 50. 2x is tested on
@STD@an RTX 4070. If more is set than the card can do, its maximum is used.
@OPTI@This download uses AMD FSR 3 for it on every card, always 2x. DLSS Frame
@OPTI@Generation (GeForce RTX 40 / 50) is in the standard download.
Leave OptiScaler's own frame generation, and driver features such as AMD
Fluid Motion Frames or NVIDIA Smooth Motion, off with it.
With it on, "Fullscreen" is a borderless window over the whole screen.
With frame generation off the mod starts exactly as before.

SETTINGS (Bin\Win64\KCDDLSS.ini, read at every start)
Mode = Performance (default), Balanced, Quality, UltraQuality (0.83 render
  scale), DLAA (your screen size, DLSS as the anti-aliasing),
  UltraPerformance, Native (DLSS off, the game renders at your screen size). An old "Mode = Auto"
  line now starts as Quality. The menu
  row above writes this line. Render sizes follow NVIDIA's values: Quality
  2560x1440, Balanced 2227x1253, Performance 1920x1080, Ultra Performance
  1280x720 at 4K; Ultra Quality is the mod's own 0.83 (3187x1793 at 4K).
Preset = Transformer (default, the DLSS 310 "Transformer" model), CNN (the
  older DLSS 3 look) or Default.
FrameGeneration = 0 (off, default) or 2 (2x); GeForce RTX 50 also 3 or 4.
  The menu row writes this line.
Sharpness = 0 .. 1 (DLSS sharpening, default 0).
MipBiasOffset = -1.0: texture detail. NVIDIA and AMD recommend -1.0, Intel 0.
GIFullRes = 1: the global illumination settings above (0 = the game's own).
InventoryFix = 1: smooth outline of the character in the inventory (0 = the
  game's own blocky cut-out).

ADVANCED SETTINGS (not in the file since BETA 6; add a line to change one,
lines from an older KCDDLSS.ini keep working)
NgxDll = : a file in Bin\Win64 to use as the upscaler instead of NVIDIA's
  driver, e.g. NgxDll = OptiScaler.dll. See OPTISCALER.txt.
FrameGenerationType = Auto: DLSS on a GeForce RTX 40 or 50, else FSR 3.
  FSR = always FSR 3. DLSS = try DLSS on Linux too (not tested).
FrameGenerationModel = 0: 1 lets AMD's library choose its newest model, on a
  Radeon RX 9000 the machine-learning one of FSR 4 (tested on Linux only).
Prereq = 1: the start-up settings above (0 = you manage them yourself).
BlackMs = 0: set to e.g. 2000 to black out the 3D view for that many ms on
  a mode switch (hides the resize and the eye-adaptation flash).
SaveOutputRes = 1: the game's saved resolution stays your screen size
  (0 brings back the low-resolution start).
VelocityDilate = -1: hair and beard motion repair, in pixels (-1 automatic,
  0 off, 1 to 4 fixed).
Exec = fxwrap WaterRipples: console commands the mod runs after the game's
  profile, "name value; name value". The default is the fix for the blue
  flash in water; your own line replaces it, so keep that part in it.
Test switches, 1 by default, 0 breaks or turns off DLSS: DLSS, Jitter,
  VelocityPatch, ObjectMV, MipBias. Probe = 0 turns off the blue-frame probe
  of the debug build.

CHECK THAT IT WORKS
After the game reaches the menu, Bin\Win64\KCDDLSS.log contains
  dlss: CreateFeature 1920x1080 -> 3840x2160 Performance ... result 0x1
(your sizes) and "frame 1:" lines. The menu scene is already upscaled: at
Performance the picture is sharper than the game's 1080p and the edges are
clean without the TAA blur. In the game, grass and foliage should not
smear; if a moving object leaves a trail, tell the author which one.

REPORTING A PROBLEM
Windows: double-click Report-Windows.bat in this archive. It changes
nothing, writes KCDDLSS-report.txt (files next to the game, loader check,
graphics cards, the mod's log) and opens it: post that text. It also says
why there is no KCDDLSS.log when the mod did not load at all.
KCDDLSS.log starts with "env:" lines (game build, files in Bin\Win64,
mods, graphics cards, loaded dlls): they are meant for reports.
If Bin\Win64 cannot be written, the log is in %TEMP%\KCDDLSS.log.
The shipped mod logs little otherwise. For a report: close the game, replace
Bin\Win64\KCDDLSS.asi with debug\KCDDLSS.asi from this archive (same name,
same place), start the game, reproduce the problem, close the game and
send Bin\Win64\KCDDLSS.log (plus KCDDLSS.prev.log after a crash: the
previous run's log is kept under that name). Then put the normal file back
(reinstall). The debug build also writes NVIDIA's DLSS messages and the
blue-frame probe into the log.

KNOWN BEHAVIOUR
- The first start after installing switches the game to native-resolution
  output. In exclusive fullscreen the picture can go black for a moment;
  the mod minimizes and restores the window itself to recover. Tabbing out
  and back in does the same.
- The game's AA option is forced off while the mod runs. Set it in the ini
  (Prereq = 0) if you really want to manage it yourself.
- The settings menu's Apply puts the game's own values back for a moment;
  the mod re-forces its render size and settings in the same frame. The
  resolution list and the quality presets work as before.
- The mod talks to one game: KingdomCome.exe, Steam 1.9.8, 64-bit DX11.
  Other versions get a one-line note in the log and no changes.

FSR / XeSS THROUGH OPTISCALER (AMD, INTEL)
@STD@Not included in this archive. OPTISCALER.txt has the download link and the
@STD@steps for Windows (copy OptiScaler's files, one ini line) and for Linux
@STD@(a Proton build with OptiScaler, nothing to copy).
@OPTI@Included and set up by the installers. In the game press Insert for
@OPTI@OptiScaler's overlay (upscaler, FSR 4, sharpening). OPTISCALER.txt has
@OPTI@the details, the licences and where the source code is.

UNINSTALL
- With the script: in the game folder, double-click KCDDLSS-Uninstall.bat
  (Windows), or run
    bash KCDDLSS-Uninstall.sh
  (Steam Deck / Linux, with Steam closed). Uninstall-Windows.bat /
  Uninstall-Linux-SteamDeck.sh in the extracted archive do the same. They
  remove KCDDLSS.asi, KCDDLSS.ini, KCDDLSS.log and the licence texts,
  remove nvngx_dlss.dll, the frame generation files, version.dll and
  dinput8.dll only if they are the shipped files,
  remove an old Mods\KCDDLSS of BETA 1/2 (and its mod_order.txt line), and rename
  KCDGrassFix.asi.off back to KCDGrassFix.asi. On Linux they
  also remove the launch option and the prefix setting (backups are kept).
@OPTI@  The OptiScaler files go too (if OptiScaler.dll is the shipped one).
@STD@- On a Mac: quit Steam in the bottle and CrossOver, then run Uninstall-Mac.sh
@STD@  the same way as the installer. It also puts CrossOver's settings back.
- By hand: delete those files from Bin\Win64 (keep version.dll and dinput8.dll if you use
  other .asi mods). On Linux also remove WINEDLLOVERRIDES="version=n,b"
  from the launch options.
Nothing else was changed: the game's own settings were only set in memory.

GOOD TO KNOW
- Works next to other mods. Everything is done in memory: the menu rows
  are added to the Advanced Graphics page (Libs/UI/UIActions/
  MM_AdvancedGraphics.xml) as the game loads it, whichever mod's copy of
  that page is active, so no pak and no mod_order.txt entry. MenuRows = 0
  in KCDDLSS.ini turns that off. If you already use another ASI loader as
  version.dll, the installer leaves it alone and the mod loads through it.
- Tested on Windows 11 (RTX 4070: DLSS, OptiScaler FSR/XeSS, DLSS and FSR 3
  frame generation at 2x), on Linux with Proton (Bazzite, RX 9070 XT:
  OptiScaler FSR 4, FSR 3 frame generation at 4K) and on a MacBook Air M5
  (macOS 27.2, CrossOver 26.3, DXMT and D3DMetal).
- The log is plain text and contains no personal data beyond the game path.

CHANGES
@VERSION@
- New: Macs with Apple silicon through CrossOver 26 (DXMT or D3DMetal). DLSS
  runs on Apple's MetalFX. Installer: Install-Mac.sh.
- Windows and Linux: nothing changed.
1.1.0
- New: frame generation, off by default, with its own row in Advanced
  Graphics. DLSS Frame Generation on GeForce RTX 40 / 50, FSR 3 elsewhere.
  3x and 4x on RTX 50 are not tested. See FRAME GENERATION.
1.0.0
- New: DLAA in the DLSS / Upscaling row (DLSS at native resolution).
- Fix: with the December 2026 Steam overlay the mod did not start: the menu
  row went back to Off after Apply and DLSS never ran.
- Switching modes is safer: the mod waits for the graphics card before it
  changes the render size.
- Fix: a dark edge on one side of the character in the inventory (BETA 6).
- Off is really off: DLSS no longer runs with the game's own "720p > 1080p"
  resolution entries.
BETA 6
- Fix: the jagged outline around the character in the inventory.
- Less blocky global illumination at DLSS render sizes (GIFullRes).
- GOG and Epic: experimental support.
- KCDDLSS.ini is down to six settings; an old ini keeps working.
Older versions: https://github.com/qahtni/kcd1-dlss (CHANGELOG.md)
