# How it works

Game: Kingdom Come: Deliverance 1.9.8 (Steam, build 22623230), CryEngine, 64-bit DirectX 11. The plugin is `tools/asi/kcd_dlss.c` with no C runtime; that file is the list of its parts: `tools/asi/feature/` is what this mod does, `tools/asi/common/` ties it to the code all my KCD mods share. It is loaded by Ultimate ASI Loader (`version.dll`) when `KingdomCome.exe` starts.

## Where DLSS goes

The game already has a lower-resolution render path: the "native resolution" option (`r_FullscreenNativeRes`) renders the scene at 720p or 900p into a smaller target and then stretches it to the screen with a plain filter, the UI drawn on top at full size. That stretch is the natural place for an upscaler: the scene is finished (lighting, post effects) but not yet resized, and depth and motion data for the same frame still exist.

The plugin:

1. Intercepts `D3D11CreateDevice` through `WHGame.dll`'s imports, so it sees the game's device and immediate context, the adapter vendor and the swap chain sizes.
2. Loads the NGX core: NVIDIA's `_nvngx.dll` from the driver, or a drop-in `nvngx.dll` / the file named by `NgxDll` in the ini (OptiScaler) from the game folder, and `nvngx_dlss.dll` next to the plugin. The NGX calls are made through the C view of the SDK's parameter interface.
3. Forces the game to render at the chosen render size with native-resolution output (`r_Width`/`r_Height` for the scene, the window stays at the screen size). Render sizes come from NGX's optimal-settings query for the mode, or from the NVIDIA factor table when the core is not up yet. Ultra Quality is the mod's own 0.83; DLSS has no such size, so its feature is created with the Quality value at that size.
4. Hooks the stretch draw. Instead of the game's filter it hands DLSS the colour target, the depth buffer, the motion vectors, the jitter offset and the exposure settings, and copies the DLSS output into the game's full-size target. Everything on the immediate context that DLSS or the mod's own pass touches is saved before and restored after, because the game caches its D3D state and would otherwise keep stale bindings.

DLAA: at render size = screen size the game still calls its stretch once a frame, before the UI, but the function does nothing, because the finished picture is already in the back buffer. The plugin uses the same hook: it copies the back buffer, gives DLSS the copy as colour input and writes the output back.

The per-frame work (startup settings, menu polling, watchdog, mode switches) runs at the start of `CD3D9Renderer::RT_BeginFrame`, before the game compares its resolution settings and rebuilds its targets. Up to BETA 6 it hung on a hook in the D3D11 context's function table, which overlays and the D3D11 runtime can overwrite.

## Motion vectors

DLSS needs per-pixel motion. The game has two sources and the plugin uses both:

- **Object motion**: the game's motion-blur velocity buffer (`$VelocityObjects`, kept on by `r_MotionBlurGBufferVelocity 1`), written by moving and skinned objects within the motion-blur view distance, in the game's own sign-square-root encoding, which the plugin decodes.
- **Camera motion**: a small full-screen pass of the plugin's own (compiled at run time with `D3DCompile`) reprojects every pixel from depth with the previous and current view and projection matrices, read from the snapshots the game takes at the start of post-processing (the plugin keeps its own copy of the previous frame's matrices, so FOV changes are handled too), and writes the result into the plugin's motion-vector texture where the object buffer has nothing.

## Jitter and mip bias

- Each frame the plugin adds a sub-pixel offset (a Halton(2,3) sequence; the phase count grows with the upscale ratio, 8 for DLAA up to 64) to the camera projection, so DLSS gets different samples over time. The same offset is passed to DLSS so it can undo it.
- Texture sampling at a lower render size would pick blurrier mip levels. The plugin biases the game's samplers by `log2(renderW / nativeW)` plus the ini offset (NVIDIA's and AMD's guidance: -1.0; Intel: 0), by swapping each sampler the game binds for a biased twin from a cache, so a live mode change re-biases everything at once.

## Motion blur

The game blurs the small HDR scene before the upscale. The upscaler then gets pixels that are already smeared, and other ones in every frame because of the jitter, so moving things stay jagged. The plugin recognises the game's blur step by the order of the render targets before it (a strip of velocity tiles as high as the scene, two small tile textures, then the scene), binds no target for that one step and keeps its inputs, the packed velocity map and the tiles. After the upscaler and the sharpening it draws the same blur on the full-size picture: between the tiles the direction is interpolated instead of picked at random (nothing cleans up noise after it), there are more samples for longer trails, and light is added in squared values with the highlights stretched again, so bright things keep a bright trail. If the step is not where it should be three times in a row, or the upscaler gave no picture, the game's own blur stays.

## Frame generation

The game is D3D11 and every frame generation library needs D3D12. With `FrameGeneration` on, the plugin gives the game its own `IDXGISwapChain` (`tools/asi/fg.h`):

- The back buffer the game draws into is a D3D11 texture shared with a D3D12 device on the same adapter. `Present` copies it into the library's D3D12 swap chain, which makes the extra frames and paces them.
- The library gets what DLSS already gets: depth and motion vectors at render size, plus the upscaled picture before the UI is drawn, so the UI comes from the finished frame and does not smear.
- While a fade to black covers the screen (decided on the graphics card from 24x14 places of both pictures), the finished picture takes the place of the one before the UI. Otherwise the scene under the fade shows through in made frames wherever both pictures are black.
- A shared fence keeps the order: the D3D11 queue signals, the D3D12 queue waits, works and signals back.
- Frames without DLSS input (loading screens, videos) are shown as they are.
- Two libraries: AMD FidelityFX (always 2x) and NVIDIA DLSS Frame Generation through Streamline (`tools/asi/fgsl.cpp`, C++ because of the headers), used when its files are there and the card can do it.
- If anything fails while the swap chain is made, the game gets its normal one.

## HDR

With the KCDHDR plugin next to it the picture after the tone map has 16 bits per colour: still sRGB-encoded with 1.0 as paper white, but highlights go on to 10 and more. KCDDLSS recognises it by the texture format, every frame:

- Before DLSS a small pass squeezes the picture into 0..1: everything up to 0.86 only gets the factor 0.7, highlights go smoothly into the rest, decided by the strongest channel so that colours keep their tint. DLSS and the sharpening then see values they are made for; a pass at the end is the exact way back. DLSS's own HDR mode expects linear light and is not used.
- HDR going on or off, or a loading screen without HDR, only exchanges the output texture. DLSS itself is not started again.
- Without frame generation KCDHDR owns the swap chain. With frame generation KCDDLSS does: it exports `KCDDLSS_OwnsSwapChain`, makes 10-bit buffers and lets KCDHDR convert both the finished picture and the one without the UI (`kcdhdr_api.h`), so the library gets both in HDR10. Windows' HDR switch is followed while the game runs.
- KCDHDR gives the device context a function table of its own that leads through the one KCDDLSS has hooked. The plugin asks a new table with an empty call whether it leads back to it, and only hooks it if not.

## Settings the game needs

At start, and again whenever the settings menu reapplies the profile, the plugin sets in memory: `r_FullscreenNativeRes 1`, `r_AntialiasingMode 0` (DLSS does the anti-aliasing), `r_MotionVectors 1`, `r_MotionBlurGBufferVelocity 1`, and with `GIFullRes = 1` the global illumination values `e_svoTI_LowSpecMode 3`, `e_svoTI_ResScaleBase 0`, `e_svoTI_ConeMaxLength 16` and `e_svoTI_DiffuseConeWidth 32`: its buffer is then a third of the render size on every preset (the game's own is 1/3 on Ultra down to 1/8 on Low, which shows as blocks at a DLSS render size). A watchdog re-forces them the same frame the menu's Apply puts the game's values back. The cvars are reached through the engine's `IConsole` interface (the game's copy of `gEnv->pConsole`, at a known offset in `WHGame.dll` 1.9.8).

## The menu rows

The plugin registers console variables: `r_DLSSMode`, `r_DLSSPreset`, `r_DLSSSharpness` and `r_DLSSFrameGen` belong to menu rows, `r_DLSSGI` and `r_DLSSInfo` are for the console only. Since BETA 3 the plugin hooks `ISystem::LoadXmlFromFile` (CSystem vtable slot 112), reads the game's `MM_AdvancedGraphics.xml` through `gEnv->pCryPak`, inserts its rows as text (DLSS Model only with NVIDIA DLSS) and parses the result with `LoadXmlFromBuffer` (slot 111); before that a small mod in `Mods/KCDDLSS` replaced the Advanced Graphics page definition (`Libs/UI/UIActions/MM_AdvancedGraphics.xml`, a flowgraph) with one that added rows built from the same node types the page already uses (`AddChoicesButton`, `AddChoiceOption`, `SetChoice`, `GetChoice`, and a `Debug:ConsoleVariable` node per row). The page reads the cvar when it opens and writes it when a choice changes, and the plugin polls its cvars every frame, applies the mode or model live and saves the choice to `KCDDLSS.ini`. On a PC without an upscaler the mode is pinned to the "Unsupported" choice. `tools/menu-mod/MM_AdvancedGraphics.patch` holds exactly the lines added; `build_menu_mod.py` validates the patched flowgraph against every shipped UIAction file before it packs it.

## Also in the plugin

- The 30 FPS Grass Fix, same code and byte signature as the standalone mod (`sig.h`), so the two need not be installed together.
- The forced sharpening in conversations is removed, and the water-ripple post effect is wrapped so that it restores the renderer's state after its render (it otherwise leaves a binding behind that breaks the upscaled frame).
- The debug build (`-DKCDDLSS_DEBUG`) adds a blue-frame probe, NVIDIA's NGX log messages and post-effect tracing to `KCDDLSS.log`; the release build logs the minimum and mirrors a few lines into the game's console and `kcd.log` with the prefix `[KCDDLSS]`.
