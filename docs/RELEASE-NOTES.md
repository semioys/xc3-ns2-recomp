# Release notes

## 0.0.4 (community build)

- **Fixed: the 3D scene freezing for 1-3 s** in the field and in battle while the HUD kept moving (0.0.3 regression). Upstream PR #34 (a 0.665x floor on the dynamic resolution with `render_quality = native` / `lock_render_size`) is reverted; dynamic resolution and DLSS behave as in 0.0.2. Found by A/B testing on an RTX 5070 with DLSS DLAA.
- The shader translator is unchanged from 0.0.3: updating from 0.0.3 does **not** re-translate the shader cache (updating from 0.0.2 or the official build still does, once).

Upstream pull requests merged since 0.0.3 (as submitted):

- (no new upstream PRs since 0.0.3)

## 0.0.3 (community build, semioys/xc3-ns2-recomp)

Unofficial build: upstream 0.0.2 plus every pull request that was open upstream on 2026-12-10, merged as submitted
(MorpheusCode117/xc3-ns2-recomp#16, #18, #19, #22, #24, #27, #29, #33-#39, #42; #42 was still a draft).

- **Ultrawide 21:9 and 32:9** on game version 3.0.0 (`[xc3] ultrawide = auto`): Hor+ scene, 16:9 menus, HUD at the screen edges (#16).
- **Mods:** `adr x30, #8; b helper` is lifted as a call, fixing the Unburger boot crash (#18); the language named in `nxrt.ini` is kept after Set up and outside the launcher (#19).
- **Cutscene stutter:** stream-out pipeline keys no longer include the fragment shader; large GPU allocations fixed (#22).
- **Particles:** SPIR-V switch-fallthrough fix for clumped particles, steadier stream-out (#27).
- **Frame generation:** HUD-less colour on by default for XC3 (#29); Frame Generation selector in F1 > Graphics (#39).
- **Upscalers:** real depth polarity and HDR/exposure flags passed to FSR and DLSS, fixing shimmering edges (#33); `render_quality` and `lock_render_size` honoured on 3.0.0 (#34).
- **Controls:** hold ZL+R3 for the nav picker, remappable nav chords (#35); face-button mapping fix and clearer South-confirm behaviour (#42).
- **AMD / Vulkan:** unaligned vertex stream realignment, RGBX DST_ALPHA blend fix, MRT MaskClear parity (#36).
- **Shaders and pipelines:** unready pipelines skipped only on recent or main targets (`[nvn] pipe_skip`, #37); missing shaders translated during play (`[nvn] live_translate`, #38).
- **Setup:** a failing child command's output is echoed to `setup.log` (#24).

## 0.0.2

- **Red particles and explosion effects are back** (#4, #11). The particle systems stream their state out of a geometry shader;
  that stage is now captured, and its unwritten output components are zeroed as the console does (Vulkan leaves them
  undefined, which launched the particles off screen).
- **Frame rate** (#2, #11): the asynchronous-replay defaults (`mirror_capture`, `snapshot_instances`, `present_ahead`, all
  `auto`) now also apply on game version 3.0.0, so the game thread no longer waits on the GPU where the card has the video
  memory for it. Settings you made in `nxrt.ini` still win.
- **GPU pipelines are prepared during setup**: the setup pairs the game's vertex, fragment and geometry shaders and builds the
  pipeline cache ahead, which reduces the stutter the first time an effect appears. The shipped pipeline list is merged into
  the one your install already recorded, and the shader blocks the game dumped while you played are translated on the next
  Set up.
- **Menus at 1440p output** keep their size (#3).
- **Native HDR** on game version 3.0.0 (scene highlights above paper white, HUD held at paper white), and the device loss when
  opening the X menu with native HDR is fixed.
- **Mods**: code-cave patches may use the padding after an NSO segment.
- Updating from 0.0.1: see the release page. Your saves, settings and the extracted game stay.

## 0.0.1 – first public release (release candidate)

- One input: your own *Xenoblade Chronicles 3 – Nintendo Switch 2 Edition* `.nup` (v3.0.0). The
  launcher extracts the ExeFS and the add-on contents, recompiles the game for this PC, translates the
  game's shaders and starts it. Nothing derived from the game ships in this package.
- 60 fps target, window or fullscreen, TAAU / AMD FSR 3 / NVIDIA DLSS upscaling (`F1` settings overlay, `F10` FPS
  counter). The launcher downloads the AMD FSR 3 (and NVIDIA DLSS) packages from Settings > Upscaler.
- Keyboard + mouse and gamepad. F1 > Controls > "Confirm button" swaps A and B on the pad.
- The 3D pass follows `Render quality` in `F1`. It starts at `Native` (the game's own dynamic resolution); on a laptop-class
  NVIDIA card pick **Quality** (the 3D pass renders at 1280x720 and holds 60 fps).
- AMD graphics cards: a pass that reads its own colour target takes a snapshot copy instead of reading it in place
  (`[nvn] feedback_loop_hw`, automatic: off on AMD, on elsewhere), because the in-place read made shadows on walls
  unstable in the opening on an RX 9070 XT.
- The game log counts the shaders the cache lacked in the run ("N missing so far this run").
- Game pipelines are built as the game meets them, so the first fights and new effects can stutter for a moment. A
  list of the pipelines of the opening and first fights ships with the package and is built ahead at start-up; the
  game records the new ones it meets and builds them ahead on the next launch.
- Known issues: see [../TODO-XC3.md](../TODO-XC3.md) and [COMPATIBILITY.md](COMPATIBILITY.md). A few shaders exist
  in no game file; they are collected during setup and, if any is still missing, while you play (the cache is
  completed in the background on the next launch).
