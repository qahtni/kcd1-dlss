# Changelog

## 2.0.6 (2026-12-30)

- Fix: drunk, or after a hit on the head, everything that moved left hard, separate copies behind, most visible with DLAA. The game draws its effects for the whole screen on its small picture before the upscale, and the upscaler kept them and moved them along. Ten of these effects (drunkenness, hits on the head, poison, the witch and bane potions, water on the screen, frost, the kill camera) are now drawn on the finished, full-size picture, by the game's own draws, so they look as in the original game and are sharper below native resolution. `CleanScreenEffects = 0` turns this off.
- Fix: Frame Generation did nothing next to ENB: the game ran, but no frames were generated. ENB hands the game its own versions of the graphics objects, and the mod did not find the real ones behind them. Next to ENB the depth of field step of the mod could also freeze the game, for example in the pause menu. The mod now does all its work on the real graphics device. With ENB and KCDHDR together the game crashed at the start. Tested with ENB 0.360.
- Fix: switching to a mode with a smaller picture while playing, for example from Off to Performance, could lose the graphics device: DLSS switched itself off with "DLSS could not be created". Seen on NVIDIA cards under Windows, depending on what was on the screen, in all versions of the mod. The cause is in the game: right after the switch it still copies parts of the picture at positions from the old size. The mod now holds these copies back for the first frames after a change of the size.
- Fix: on a PC that had been running for more than 24 days without a restart, the mod did nothing: no upscaling below native, and the menu rows had no effect.
- Fix: Reset on the Advanced Graphics page did not reset the mod's rows. The upscaling mode goes back to what a new installation picks for your screen.
- Fix: with DLSS off, a new window size was forgotten when DLSS was turned on again, and the window jumped back to the old one.
- Fix: with ReShade, motion blur was still drawn before the upscaler, with the jagged edges that 2.0.4 fixed.
- Fix: with the status line on (`ShowInfo`), blood, low health and similar effects ran at the game's own frame rate again under Frame Generation.
- Fix: possible crash at the start with an old or incomplete `nvngx.dll`. The game now stays at its native resolution.
- Fix: a choice in the menu was lost when `KCDDLSS.ini` was locked at that moment, for example by a virus scanner or an editor. It is now saved a little later.
- `KCDDLSS.ini` may be saved as Unicode (UTF-16), and `On` and `Off` work as values. A line without a proper value keeps the default instead of 0.
- Fix: with two copies of `KCDDLSS.asi` in the folders of the loader both worked on the game at once. The second one now does nothing and says so in its log.
- Fix: `SmoothRipples = 0` had no effect with the 30 FPS Grass & Water Fix installed: that mod then did it.
- Fix: with Frame Generation and KCDHDR, a frame that could not be converted was shown as an older picture, and when HDR could not start, the 10-bit swap chain could stay in place for an 8-bit picture.
- `KCDDLSS.ini`: a comment behind a value stays when a choice in the menu is saved, and a decimal comma works.
- Safer next to other plugin mods: memory of the game that the mod has changed is no longer locked again, which could have crashed another mod that was writing there. The menu rows also go into a page that another mod has rewritten without line breaks.
- Installers for all systems: Kingdom Come: Deliverance II is no longer taken for the game. The archive may be extracted into the game folder. The loader stays when another mod's plugin lies in a folder below `scripts`, `plugins` or `update`. A file that cannot be deleted is reported instead of "Done". The uninstallers leave files in the licence and D3D12_Optiscaler folders that did not come from this mod. The uninstaller in a game folder only works on that copy of the game.
- Windows installer: works with `%` in a folder name, a comma in an Epic path, write-protected files, and as administrator with another account.
- Linux installer: Steam's settings are only changed for the copy that Steam starts, not for one from Heroic or Lutris. Linked game folders are found, it waits until Proton has closed its registry, and existing launch options with more than one entry are handled. Launch options inside quotes are left alone, and the installer says so when they keep the mod from loading. With two copies of the game in Steam, removing the mod from one leaves the settings for the other, also when the other one is on a drive that is not connected.

## 2.0.5 (2026-12-28)

- Fix: grass and bushes behind the depth of field sparkled for a second or two when a conversation started. The game blurs its small picture before the upscale, and that picture is made of other pixels in every frame, so the blur turned bright pixels into small discs that jumped about. The blurred background is now averaged over the last frames first: 91 to 92 % less flicker in what the upscaler gets, same brightness. Part of `StableBlur`.
- Fix: the motion blur fix of 2.0.4 did not work in conversations and wherever else the background is blurred. The game copies the scene once more there, and the mod did not find the step.
- Fix: with Frame Generation on, blood, low health, low stamina and other effects over the whole screen ran at the game's own frame rate, with speckles inside the blood drops. They are part of the scene for frame generation now.
- Fix: the installers left the separate water plugin of the 30 FPS Grass & Water Fix 1.1.0 (`KCDWater.asi`) in place, and the built-in water fix then stayed off. They set it aside now, like `KCDGrassFix.asi`, and the uninstallers put it back.
- Fix (Windows): with the game in a folder with letters outside English, the uninstaller could empty the load order of other mods (`Mods\mod_order.txt`). It now changes that file only to take this mod out of it.

## 2.0.4 (2026-12-27)

- Fix: with Motion Blur on, everything that moved had jagged edges behind the blur, with every upscaler. The game blurs its small picture before the upscale, so the upscaler got pixels that were smeared already and different in every frame. It now gets the picture without blur, and the same blur is drawn on the finished, full-size picture, from the game's own velocity map: camera and object blur, strength and length as before. `CleanMotionBlur = 0` in `KCDDLSS.ini` brings the game's own back.
- Fix: with Frame Generation on, strips of the scene could flash up above and below the picture while a conversation faded in. The game draws the fade like interface, over a scene that is still bright, and in the black bars the made frame mixed in the scene of the frame before. While a fade covers the screen, frame generation now gets the finished picture.
- Two camera cuts in two frames are now both seen as cuts.

## 2.0.3 (2026-12-26)

- Fix: hair flickered at its edge in front of a blurred background, most in conversations and with thin hair (Hans Capon). The game mixes the blur in by depth, but the soft ends of hair have no depth of their own: they were painted over with the blurred background, other strands in every frame, with black specks beside them. Those pixels keep the original picture now, so hair is also fuller. `StableBlur = 0` turns this off too.
- Fix: below 40 fps the smoothed water ripples moved unevenly (at 30 fps 1.33, 1.33, then 0.33 steps per frame). They now move one even step per frame there, like the game's own. Nothing changes above 40 fps.
- Thanks to MBaltz (#2: the cause of the OptiScaler start-up hang, fixed since November) and matfax (#1: the addresses of the Epic version 1.9.8b, which matched the search patterns here as far as they could be compared).

## 2.0.2 (2026-12-26)

- New: the water part of the [30 FPS Grass & Water Fix](https://github.com/qahtni/kcd1-30fps-grass-fix) is built in too. The game simulates ripples 30 to 40 times a second and shows each step until the next one; now every frame shows a blend of the last two steps. `SmoothRipples = 0` in `KCDDLSS.ini` turns it off. With the separate plugin in the folder too, only one of the two does it. Not on a Mac, where it is untested.
- The built-in grass fix finds its code with a wider pattern (stack slots may differ), for other builds of the game.
- Fix: near surfaces lost their detail while the camera stood still, with every upscaler, most in the dice game and wherever the camera is close and zoomed in. The camera's motion vectors were computed in single precision kilometres from the map's origin, so a resting camera had up to 3 pixels of false motion in every frame. They are computed in double precision now and are exactly zero at rest.
- Fix: AMD FSR 3 frame generation: after a short hitch, such as saving the game, the frame rate stayed at less than half and took 10 to 20 seconds to come back. The frame pacing now lets the game catch up in about a second. DLSS Frame Generation never had this.

## 2.0.1 (2026-12-26)

Only the OptiScaler download is new. The NVIDIA download stays at 2.0: it does not contain OptiScaler and does not have this bug.

- Fix: on Linux with the OptiScaler download and Frame Generation on, the game froze for good after a change of the DLSS mode. OptiScaler 0.9.5 frees its old D3D12 queue inside its present hook, while vkd3d holds the lock that this needs. The plugin now keeps the queue until it can be freed safely.

## 2.0 (2026-12-26)

The finished version.

- Sparkling highlights in the blurred background of conversations and menus are calmer. The game blurs the small picture before it is upscaled and turned every one-pixel glint into a glowing dot. `StableBlur = 0` in `KCDDLSS.ini` turns this off.
- OptiScaler download: OptiScaler 0.9.5 instead of 0.9.4, with FSR 4.1.2. FSR 4 now also runs on Radeon RX 6000 cards and newer Ryzen graphics, and a memory leak in DirectX 11 games is fixed. The installers replace 0.9.4 and keep `OptiScaler.ini`; an OptiScaler of your own stays.

## 1.2.1 (2026-12-26)

- Fix: changing the DLSS mode in the pause menu made the picture white until the game went on. A new render size starts with an empty exposure texture, and the game does not move its exposure while it is paused. For a few frames after a size change the plugin now lets the game take the new exposure at once, as after a camera cut.
- The plugin is the only file that changed; settings are kept.

## 1.2.0 (2026-12-25)

- New: Macs with Apple silicon through CrossOver 26. DLSS calls run on Apple's MetalFX, with D3DMetal (the installer's choice) or DXMT, without OptiScaler. `Install-Mac.sh` / `Uninstall-Mac.sh` set up the bottle and put it back. D3DMetal keeps its Direct3D objects outside Wine's memory, so the plugin gives the context its own copy of the function table; for DXMT before 0.81 it adds `SwapDeviceContextState`, which the Steam overlay calls. No frame generation there. Tested on a MacBook Air M5, macOS 27.2.1, CrossOver 26.3.0.
- New: sharpening (menu row Off / Low / Medium / High, `Sharpness`, console `r_DLSSSharpness 0..3`). An RCAS pass on the upscaled picture, before the UI. DLSS itself has ignored its sharpness value since 2.5.1, so the old setting did nothing on NVIDIA.
- New: `Mode = Auto`, the setting of a new install: Quality up to 7 megapixels, Performance up to 20, Ultra Performance above. An existing ini keeps its mode.
- New: status line in the picture (`r_DLSSInfo 1`, `ShowInfo = 1`). When an upscaling mode is set and nothing can upscale, the reason shows for 20 seconds.
- Off, or a PC without an upscaler: the game's anti-aliasing comes back, and so does a resolution of your own that the mod had replaced with the desktop's. Values of the mod no longer end up in the profile.
- New: works together with the KCD HDR plugin (KCDHDR). Upscaling, DLAA, sharpening and frame generation (both libraries) keep the full brightness range.
- The menu rows adapt: no DLSS Model row without NVIDIA DLSS, 3x and 4x only on a card that can do them.
- Less processor work per frame: page checks are cached, diagnostics only run in the debug build, a value that never holds is not forced for ever.
- Frame generation: a lost graphics device is reported to the game instead of a frozen picture; GPU waits that run out of time no longer reuse memory; off frees AMD's memory and switches NVIDIA Reflex off; generation pauses while the window changes; off and on tries again after a failure.
- DLSS works in a plain window. Until now the window shrank to the render size and DLSS never ran.
- OptiScaler on AMD cards: the game's NVIDIA library was loaded and started again at every call, because OptiScaler provides it under another file name. The plugin now tells the game that it is running already: 99.7 instead of 87 fps in a town, limited by the processor (RX 9070 XT, Linux, 4K Performance).
- The water flash fix no longer depends on the `Exec` line. Cut: `BlackMs`, `Quality`, the `kick` command, the development commands in the shipped build.
- Installers: they look for `KingdomCome.exe` in every folder of `Bin` and ask Steam, GOG and Epic (on Linux Heroic) where the game is. Before, the Epic version (`Bin\Win64MasterMasterEpicPGO`) was never found.
- Installers: an update replaces the mod's own DLSS, OptiScaler and frame generation files; your own versions stay. The uninstaller of either download removes the files of both. Steam libraries in folders with non-English letters are found. `KCDDLSS-Report.bat` stays in the game folder.

## 1.1.0 (2026-12-24)

- New: frame generation, off by default. Row "Frame Generation" in Options > Advanced Graphics (Off, 2x; 3x and 4x on a GeForce RTX 50), `FrameGeneration = 0 / 2 / 3 / 4` in `KCDDLSS.ini`, console `r_DLSSFrameGen`. It needs a DLSS mode or DLAA, and a restart after switching it on; off and on again works live.
- Two libraries: NVIDIA DLSS Frame Generation through Streamline 2.14.16 on GeForce RTX 40 / 50 under Windows, AMD FidelityFX (FSR 3) on every other card and on Linux. If DLSS Frame Generation cannot start, FSR 3 is used and `KCDDLSS.log` says why. `FrameGenerationType = Auto / FSR / DLSS` overrides the choice; `FrameGenerationModel = 1` lets AMD's library pick its newest model.
- Tested at 2x: RTX 4070 on Windows 11 with both libraries, RX 9070 XT on Linux (Proton 11) with FSR 3 at 4K. 3x and 4x are untested (no RTX 50 here). A multiplier the card cannot do is lowered to the card's maximum.
- With frame generation on, fullscreen is a borderless window. With it off the plugin does not touch the swap chain.

## 1.0.0 (2026-12-23)

- New: DLAA (DLSS at native resolution) in the DLSS / Upscaling row, `Mode = DLAA` in `KCDDLSS.ini`. At render size = screen size the game draws its finished picture straight into the back buffer; the plugin copies it, runs DLSS on the copy (NGX quality value 5, preset K or F) and writes the result back before the UI is drawn. Jitter, motion vectors, mip bias and the inventory outline fix work as in the other modes.
- Fix: the menu row went back to Off after Apply and DLSS never started. With the Steam overlay of December 2026 the D3D11 runtime writes its own functions back into the device context's function table after the plugin has hooked it, and all of the plugin's per-frame work hung on that hook. The work now runs at the start of the renderer's own frame function (`CD3D9Renderer::RT_BeginFrame`), and lost context hooks are put back every frame. Reproduced with BETA 6 on the PC, gone with this build.
- Mode switches happen at the frame start. Before the game rebuilds its render targets the plugin waits until the GPU has finished the last upscale and frees the DLSS feature; it also holds the textures DLSS reads for a few frames. This is meant for the reported crash on quick mode switches, which could not be reproduced here with this mod alone (BETA 6's switching also survived 113 switches).
- Fix: a dark edge, one render pixel wide, on one side of the character in the inventory. BETA 6's outline fix took the jitter out of the depth with the next frame's offset and the wrong sign.
- `Mode = Native` / Off no longer runs DLSS when the game's own "1280x720 > 1080p" resolution entries are used, and the last jitter offset is cleared.

## BETA 6 (2026-11-16)

Plugin build 0.8.2 (same number, small iteration).

- Fix: jagged, blocky outline around the character in the inventory. After the upscale the game fills the screen-size depth buffer from the render-size one without filtering, and the inventory UI is depth-tested against it. The plugin rewrites that depth at screen size for the UI. `InventoryFix = 0` turns it off.
- Global illumination option reworked (`GIFullRes`, on by default; console `r_DLSSGI 0/1`). The SVOGI buffer is now a third of the render size on every graphics preset (`e_svoTI_LowSpecMode 3`, `e_svoTI_ResScaleBase 0`; the game's own size is 1/3 on Ultra down to 1/8 on Low, which shows as blocky shading at DLSS render sizes), with `e_svoTI_ConeMaxLength 16` and `e_svoTI_DiffuseConeWidth 32`. `0` puts the game's own values back, also live.
- Steam Deck: at its first start on a Deck the mod writes `GIFullRes = 0` into `KCDDLSS.ini`, once (mark: `SteamDeckDefaults = 1`), and never changes it again. The Deck is recognised by its hardware name (Valve Jupiter / Galileo), not by the `SteamDeck` variable, so a PC running SteamOS or Bazzite keeps the option on.
- GOG and Epic builds (experimental, untested: no such copy here). The 28 game addresses the plugin needs are no longer fixed Steam offsets; they are found at start by code signatures, each with several independent witnesses that must agree. On a mismatch the affected feature stays off and the log says which address. If you run a non-Steam copy, please post your `KCDDLSS.log`.
- `KCDDLSS.ini` is down to six settings (Mode, Preset, Sharpness, MipBiasOffset, GIFullRes, InventoryFix). The others still work when present, so an ini kept from an older version behaves as before; they are listed under "ADVANCED SETTINGS" in the README. The fix for the blue flash in water (`Exec = fxwrap WaterRipples`) is now built in instead of being an ini line.
- Fix: the plugin read only the first 4 KB of `KCDDLSS.ini` (no released ini was that long).
- `Report-Windows.bat` output is shorter.
- New offline test (`tools/asi/test.sh`, no game needed): build, address signatures against a stock DLL, parsers and ini handling, every shader through the compiler, and the shipped binaries installing themselves into a mapped `WHGame.dll`.
- Verified on the PC (RTX 4070, 1920x1080, Steam: inventory, GI values set and restored, water fix without the ini line) and on Bazzite (RX 9070 XT, FSR 4 through OptiScaler; the build before the ini change). Not verified on a real Steam Deck (the first-start rule is covered by the offline test only).

## BETA 5 (2026-11-12)

Plugin build 0.8.2.

- Fix: hair and beards wobbled on characters that barely move. Alpha-blended materials write only a part of their motion into the game's velocity buffer (velocity times alpha), so strands reported 0-60 % of the head's motion. Each object-velocity pixel now takes the longest object vector within a few pixels (`VelocityDilate` in `KCDDLSS.ini`: -1 automatic, 0 off, 1-4 fixed radius).
- Fix: the game started at a low resolution for some seconds (for example 800x600) and the Resolution row in Graphics Settings showed that value. The game saved the DLSS render size as its resolution and snapped it to the nearest display mode at the next start. The plugin hooks the settings object's profile Save and Load: the saved value stays the output size, and a profile saved by an older version is repaired at load in fullscreen and borderless (`SaveOutputRes` in `KCDDLSS.ini`, 0 = off).
- Fix: `Mode = Auto` in an ini kept from BETA 3 never started DLSS. It now falls back to Quality and the log says so.
- Fix attempt for "no KCDDLSS.log at all, files correct": when another program has loaded the Windows `version.dll` before the game loads its own DLLs, the loader copy named `version.dll` is skipped. `Install-Windows.bat` now also installs the loader as `dinput8.dll` (a foreign `dinput8.dll` is left alone); the uninstaller removes it. Reproduced on the PC with `tools/windows/test/prever.c` (starts the game with the Windows `version.dll` preloaded): no log with `version.dll` only, plugin loads with the `dinput8.dll` copy.
- A "1280x720 > 1080p" entry of the Resolution row is no longer taken as a new output size.
- `Report-Windows.bat`: new sections for the running game (loaded modules, whether `KCDDLSS.asi` is loaded) and Windows security (Smart App Control, antivirus, Code Integrity blocks).
- Debug build: `res:` lines (one per change of the game's resolution settings, window size and display mode), console commands `vstat`, `vdump`, `vdil`.
- Verified on the PC (RTX 4070, 1920x1080: fullscreen and borderless, old and new profiles, menu Confirm) and on Bazzite (RX 9070 XT, 3840x2160, FSR 4 through OptiScaler: display mode stays 3840x2160 from the first frame; 2560x1440 for 7 s with the fix off). Not tested: plain windowed mode. The hair fix is proven on velocity-buffer dumps, not by eye.

## BETA 4 (2026-11-10)

Plugin build 0.8.1.

- Fix: "Unsupported" on a GeForce system that also has an integrated GPU (or any other non-NVIDIA adapter). The game creates a device on every adapter while it enumerates them, and the first non-NVIDIA one switched the upscaling off for good. The decision is now made on the device the renderer really draws with, before the startup settings are applied.
- `KCDDLSS.log` starts with an `env:` block for bug reports: Windows / Proton version, game build, the files in `Bin\Win64`, installed mods, shader cache size, OptiScaler settings, all graphics adapters and the loaded loader / proxy / driver dlls. A line is logged at 1000 and 20000 upscaled frames.
- New `Report-Windows.bat`: changes nothing, collects the file list, a loader check, the graphics cards and the log into `KCDDLSS-report.txt` and opens it. It also explains a missing `KCDDLSS.log` (mod not loaded).
- The log falls back to `%TEMP%\KCDDLSS.log` when `Bin\Win64` is not writable.
- `Uninstall-Windows.bat`: the "is another .asi plugin left" test uses `if exist`, which also works under Wine's cmd.
- The debug console commands `jtest`, `jfixx`/`jfixy`/`jfix`, `jsx`/`jsy` (jitter tests through `KCDDLSS.cmd`) are in the source.
- Verified on the PC (RTX 4070: NVIDIA DLSS and the OptiScaler download, installer and report script on the real game folder) and on Bazzite (RX 9070 XT, FSR 4 through OptiScaler). The integrated-GPU case itself could not be reproduced on our machines.

## BETA 3 (2026-11-09)

Plugin build 0.8.0.

- No more `Mods/KCDDLSS` pak: the two menu rows are inserted into the Advanced Graphics page in memory while the game loads it (`ISystem::LoadXmlFromFile` hooked; the page is read through the game's own pak system, so another mod's copy of the page gets the rows too). The installers remove the BETA 1/2 pak and its `mod_order.txt` line; by hand, delete `Mods/KCDDLSS`. `MenuRows = 0` in the ini turns the rows off.
- The "Unsupported" choice is only added when no upscaler exists.
- Verified on the PC (RTX 4070, 1920x1080 desktop, profile anti-aliasing 2, Performance: rows shown, a row change applied live, exclusive fullscreen and borderless window both upscale) and on Bazzite (Proton, OptiScaler FSR 4).
- Added later the same day: a second download, `KCDDLSS-BETA-3-OptiScaler.7z`, same plugin, with OptiScaler 0.9.4 included and set up by the installers (copies OptiScaler and its FSR / XeSS files, sets `NgxDll = OptiScaler.dll`; default `Dx11Upscaler=fsr31_12`, which OptiScaler upgrades to FSR 4 on RDNA 3 / 4). No NVIDIA DLSS file in it. Verified on the PC (RTX 4070, FSR 3.1 via DX12, 3D menu at 60 fps) and on Bazzite (GE-Proton 11-12 with its own OptiScaler switched off: RX 9070 XT, FSR 4 from the game-folder copy).
- Tried and dropped: the game's own alt-tab repair routine (`DeviceInfo::OnActivate`) as a replacement for the minimize/restore fallback kick. It rebuilds the swap chain but minimizes the window as well, so the kick stays; the routine is reachable through a `kick` line in `KCDDLSS.cmd` for experiments.

## BETA 2 (2026-11-09)

Plugin build 0.7.5. Two player reports fixed (details in BUGS.md):

- Black screen at start until an alt-tab, when the profile's anti-aliasing was SMAA 1TX/2TX (`r_AntialiasingMode` 2/3). The plugin's live switch to 0 on the render thread left the game's render-target stack unbalanced, so the native-res stretch drew nothing until a swap-chain rebuild. The AA mode is now forced to 0 before the first frame and pinned there (the cvar's Set/ForceSet entries are hooked), so the profile load and the settings menu can no longer switch it live.
- Crash at the first upscaled frame with ReShade installed as dxgi.dll: the sampler cache created its biased samplers through ReShade's proxy device function but with the real device as `this`. It now uses the device's own vtable entry.
- The render size is computed from the desktop resolution from the first frame; the game saves the plugin's render size as the profile resolution at exit, so a session whose upscale never ran would have shrunk the next one.
- Crashes are logged in KCDDLSS.log (module and stack modules); the minimize/restore fallback kick restores the window from its own thread and reports the result.

## BETA 1 (2026-11-08)

- First public release (beta). Plugin build 0.7.4: DLSS Super Resolution with the game's camera and object motion vectors, camera jitter and mip bias; modes Ultra Quality (0.83, the mod's own), Quality, Balanced, Performance, Ultra Performance, Native; DLSS 4 Transformer or CNN model; two rows in Options > Advanced Graphics; "Unsupported" rows and native rendering on a PC without an upscaler; FSR / XeSS through OptiScaler (not included); the 30 FPS Grass Fix and the conversation-sharpening removal built in; installers for Windows and Steam Deck / Linux.
