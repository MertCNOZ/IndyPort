# Port notes: Indiana Jones and the Emperor's Tomb (Xbox, USA)

## Game image
- Redump USA disc, XISO made with extract-xiso (MD5 of the Redump ISO: e2f50e5ea83e9a247d593d4ec12ca0da)
- Title ID 0x4C410007, entry 0x47DE05
- **XDK 5120** for all libraries (XAPILIB, D3D8, D3DX8, XGRAPHC, DSOUND, XBOXKRNL, WMVDEC, LIBCMT)
- No XNET section, so the networking symbols do not apply. Movies use WMV (WMVDEC), not Bink.

## Tools in this repo
- `tools/xbe_info.py <xbe|iso>`: title, sections, XDK library versions
- `tools/xiso_extract.py <iso> assets`: extracts the disc into `assets/`
- `tools/vsenv.bat <cmd>`: runs a command with the VS 2022 Clang/CMake/Ninja toolchain

## XDK symbols (2026-11-08)
XboxXBERecomp has signatures for 4831 and 5849 only. Running `xbe_symbols` with each set renamed as 5120:

| Signatures | Found |
|---|---|
| 4831 | 78 |
| 5849 | 58 |
| Merged (no conflicts) | 89 |

`config/game.toml` holds the merged result. 131 names are still 0, ignoring networking and Bink. The core ones
(Direct3D_CreateDevice, D3DDevice_Swap/Clear/DrawVertices, DirectSoundCreateBuffer, the D3D_* data) must be found
by hand in Ghidra. Not all of the 131 are necessarily linked into this game.

## Finding symbols by hand (2026-11-08)
- `tools/ghidra_scripts/ExportLibs.java` dumps the library sections (decompiled C + asm) and the call graph of
  all 11,690 functions to `out/ghidra/export/`. Run it from a normal terminal:
  `.\tools\ghidra.bat headless "D:\Game Setups\Indy\ghidra" IndyET -process IndyET_xbe.exe -noanalysis -scriptPath "D:\Game Setups\Indy\tools\ghidra_scripts" -postScript ExportLibs.java "D:\Game Setups\Indy\out\ghidra\export"`
- `tools/find_in_export.py` searches that export by asm patterns (NV2A methods, struct offsets, constants).
- `tools/align_symbols.py` guesses addresses from a reference game's symbol order (007 NightFire, 4831):
  81% right in a leave-one-out test, so its guesses are only leads to verify.
- Found by hand so far (evidence in config/game.toml comments): Direct3D_CreateDevice, D3DDevice_Swap, Clear,
  End, SetIndices, DrawVerticesUP, Get{RenderTarget,DepthStencilSurface,BackBuffer}2, SetScreenSpaceOffset,
  SetGammaRamp, BlockUntilVerticalBlank, SetTextureStageStateNotInline, D3D_SetFence and the data D3D_pDevice,
  D3D_DirtyFlags, D3D_IndexData, D3D_Streams, D3D_DeferredTextureState.
- DirectSound and input: CDirectSoundStream GetInfo/GetStatus/Process/Flush (read from DSound_StreamVtable),
  IDirectSoundBuffer_SetAllParameters, IDirectSound EnableHeadphones/SetDistanceFactor/SetDopplerFactor/
  SetRolloffFactor, XInputOpen, XInitDevices. XGetDevices is 0x5194C8, XGetDeviceChanges 0x5194EA.
- The DSOUND section only holds what the game uses (the linker dropped the rest), so most DirectSound names
  still at 0 are simply not in this game: the wrapper rows at 0x4B07C0-0x4B08BD and 0x4B0EF3-0x4B0F63 and the
  listener rows at 0x4B17AD-0x4B18ED are all named now. 0x4B07E7 is IDirectSound_GetTime (KeQuerySystemTime,
  kernel ordinal 128), which the SDK does not replace.
- Status: 109 symbols found, 139 at 0. Of those, ~45 are networking/Bink (not in this game), 43 are D3DDevice
  (mostly render states, lights, push buffers; not all are necessarily linked), ~40 DirectSound (likely not
  linked, see above), 7 CRT math. Data still 0: D3D_FvfShader, D3D_RenderState, XPP_MemoryUnitType.
- CRT math: only crt_acos, crt_asin and crt_pow call the CRT dispatch helpers 0x4863C5/0x4863DC, and all three
  are found. The game uses sin, cos, tan, atan, sqrt, log and log10 as compiler intrinsics (inline FSIN, FCOS,
  ...; `tools/ghidra_scripts/FindCrtMath.java` lists them), so those crt_* stay 0.
- XInputGetCapabilities: the 4831 signatures matched 0x51E3A9 by constants (0.60), but that function takes one
  argument and has no callers; the game does not link it, so it is 0 again. The other constant matches were
  checked by argument count and NV2A method (SelectVertexShader 0x1EA0, StencilEnable 0x32C, LineWidth 0x380).
- Leads: 0x49EE80 CDevice_KickOff?, 0x49F340 MakeSpace?, 0x49D260 D3DResource_AddRef? (the surface getters call it).

## 5120 device layout
**5120 is its own layout**, see `xdk5120/layout.draft.toml`: the front of CDevice mostly matches 4831, a few
fields are 4 bytes lower (Time 0x2C, PixelShader 0x36C, VertexShader 0x37C, IndexBuffer 0x388), and everything
from RenderTarget on, the miniport block included, sits 0xC00 lower (miniport 0x17C0, SwapCount 0x2010, size
0x2030). ZScale moved too (0x50C; +0x510 now holds the surface pitch). **All 45 values are proven**, so the
draft can become `sdk/xdk/5120/layout.toml`; DSOUND and XPP match 4831.

## First build and boot (2026-11-08)
- `xdk5120/layout.draft.toml` is copied to `sdk/xdk/5120/layout.toml` (inside the sdk submodule, so it is not in
  this repo's commits yet; it needs a fork or an upstream PR). The file must start its values with `[layout]`.
- `tools\vsenv.bat cmake --build out\build\release` builds in a few minutes. On first start the exe compiles the
  game code from the player's own default.xbe (about 5 minutes), then reuses it.
- Fixed on the way: XInputGetCapabilities false match, missing `[layout]` header, D3D_RenderState (0x4A93D0) and
  D3D_FvfShader (0x4AB878). 5120 numbers render states like 4831/5659/5849 (proven by four setters).
- Third launch: D3D12 comes up on the GPU, the DirectSound effects image loads, the intro logos play with sound,
  then a black screen before the main menu.
- Black screen cause: an access violation writing guest 0x84000000 (the end of the 64 MB) from
  D3DDevice_DrawIndexedVerticesUP 0x49CC30, called by the game at 0x320DB1. The runtime replaces that function, but
  it is in no signature list, so xbe_symbols never wrote it; it is added to [symbols] by hand now. Comparing the
  runtime's HLE_* names with the config found no other gap that this game links (SetBackBufferScale and
  IDirectSound_CreateSoundStream are not in it).
- Also named on the way: the D3D wait and push buffer functions CDevice_KickOff, D3D_BlockOnTime,
  D3D_BlockOnResource, D3D_BlockOnNonSurfaceResource, D3D_KickOffAndWaitForIdle, D3D_MakeRequestedSpace and
  D3DDevice_MakeSpace (their lengths match the 4831 signatures).
- `tools/ghidra_scripts/DumpAt.java <out> <addr>...` dumps the functions holding given addresses (crash stacks).
- Fourth launch: no crash; it stops on the Loading screen.
- Loading screen "hang" is the game waiting for a button: FUN_000776b0 sets the loader callback 0x773F0 through
  the loading object's vtable 0x5FF7C0 (slot 0x190 = 0x31A020 stores it at 0x64A248), then slot 0x18C (0x31AAA0)
  loops `while (callback() && slot_1A0()) Sleep(15)`. The callback polls the pad manager at [0x6675E8]
  (0x77F60 polls 4 ports of 0x3C-byte states, 0x77FD0 returns the active port's) and waits for a press and release
  of state bits 0x1/0x1000. With no controller the runtime reports no ports, so it waits forever.
- Fix: `src/common/keyboard.cpp` makes the keyboard port 0's controller through GameInfo::pad (W A S D left
  stick, I J K L right stick, arrows d-pad, Space/Enter A, Q/Backspace B, E X, R Y, Enter start, Tab back,
  Left Shift / Left Ctrl triggers, C / Z black / white, V / B thumbs).
- Debugging hangs: F3 in the game window logs every guest thread's guest stack (`tools/send_f3.ps1`,
  `tools/hang_probe.ps1` do it from a script). The recompiled code keeps guest return addresses on the guest
  stack, not the host one, so host minidumps (`tools/dump_process.ps1`, `tools/stack_scan.py`) show little.
  sdk/runtime/app/main.cpp DumpThreads scans 512 words instead of 32 (local sdk change).
- `tools/ghidra_scripts/FindRefs.java` lists code and data references to values (globals, vtable pointers).
- 0x47AE95 is Sleep (one argument), not WaitForSingleObject; 0x329FC0 is a Sleep-based lock.
- Main menu reached (keyboard Enter on the Loading screen). The keyboard now always reports port 0 connected, so
  the game sees a controller even when its window opens behind another one.
- Second hang: the render lock 0x329FC0/0x32A0A0 (object 0x6D64C4) is a plain count (`while (count) Sleep; count++;
  if (count != 1) count--`), safe on the single CPU Xbox but racy with guest threads in parallel; a lost update
  left the count at 1 with no owner. Fix: `kernel::g_guest_affinity` (new in sdk/runtime/kernel, opt-in, applied in
  Spawn) and `src/common/cpu.cpp`, which pins every guest thread to one CPU from GameInfo::init. Log line
  `cpu: game threads on CPU mask 2`. With it the texture dumper (also caught in that deadlock) works.
- Only LOGR lines reach release logs; LOGI (thread starts, "controller ports now") are filtered out.
- Fonts: 512x512 63a2aab7d65f6005 and 256x512 60a1460f61441655 (DXT5, glyphs in alpha) decode correctly
  (`tools/png_alpha.py` shows the alpha), so the garbled menu text comes from how its quads are drawn.

## Testing without a person at the keyboard
- `powershell -ExecutionPolicy Bypass -File tools\ap_start.ps1` starts the game with `INDY_AUTOPILOT=out\ap` and
  `XBE_CAPTURE_DIR=out\ap\capture`, and posts Enter to the "The game is ready" page (shown after the game code is
  rebuilt) until the renderer is up. Run it from a normal terminal, not the sandboxed shell.
- `bash tools/ap.sh press start`, `press a`, `hold lt 2`, `stick l 0 1 3` drive port 0 through
  `src/common/autopilot.cpp` (no window focus needed); `bash tools/ap.sh snap <name>` captures a frame and writes
  out\ap\snaps\<name>.png (640x480 guest image) and its draw list (out\ap\capture\<time>\frame.txt).
- settings.toml is set to a 1280x720 window for testing.
- Boot path: intro (Indy on a rope) -> Start -> attract fly-through (Loading) -> A -> menu camera tour -> Start ->
  throne room with the menu.
- Menu text = draws with FVF 0x104 (XYZRHW|TEX1), prim 5, font 835B4000 512x512 (decodes fine), e.g. draws
  1074-1075. They leave nothing in the captured frame. The capture only lists vertices for draws of up to 4
  vertices (CaptureInputs), and those lists came out empty; seeing the text vertices needs a capture change.
- Light shafts / lantern cones: hard-edged flat wedges, and in two shots cut by a horizontal line at y = 240
  (screen middle). Suspect near-plane / negative w handling for big polygons crossing the camera.

## Menu text: fixed (2026-11-08)
- Cause: the runtime's DrawUp (DrawVerticesUP / DrawIndexedVerticesUP) left g_state.base_vertex at whatever the
  last SetIndices set, and vertex.cpp adds it for indexed draws (`first_vertex = bounds.first + base_vertex`). UP
  indices count from the vertices passed, so the text read vertices ~1500 entries past its own (streaks, wrong
  glyphs, the font sheet rows). DrawUp now draws with base vertex 0 and restores it (sdk patch, d3d8.cpp). No
  other port used DrawIndexedVerticesUP, which is why it never showed.
- How it was found: INDY_WATCH (src/common/watch.cpp, write watch on guest memory, `tools/watch_map.py`) found the
  writers of the text buffer 0x6F7650 (sub_0031C390 for XYZRHW|TEX1, sub_0031C2C0 for XYZRHW, called from
  FUN_0031DFF0); XBE_TRACE_BATCH showed every batch valid at draw time; the capture showed the renderer reading
  1567 vertices further on.
- Menus now read correctly: options (Start, New Game, Load Game, Options, Artifacts, Credits), the Saved Games book.

## Gameplay test (2026-11-08, autopilot only)
- Menu -> Start continues the profile in the first level, Ceylon: opening cinematic (Start skips it), then play.
- Walking (left stick), camera (right stick), A (action), the tip boxes, climbing prompts all work; the sky, fog,
  foliage and lighting look right (the white sky sheets are gone with the render state setters named).
- A minute of random play: no errors, no crash. Falling off the cliff gives the game's own "The End / Continue /
  Quit" screen; Continue restarts the level.
- Still to check: the menu's light shafts (were hard-edged and cut at the screen middle), longer play, later
  levels, sound.

## Render states named (2026-11-08)
- 12 more D3DDevice_SetRenderState_* functions found where the 4831 order predicted them, each checked by `ret 4`
  and the D3D_RenderState slot it stores (0x4A93D0 + index * 4): TextureFactor 0x498FB0, Dxt1NoiseEnable 0x499080,
  ZEnable 0x499F50, YuvEnable 0x49A0E0, OcclusionCullEnable 0x49A110, StencilCullEnable 0x49A180,
  RopZCmpAlwaysRead 0x49A1F0, RopZRead 0x49A210, DoNotCullUncompressed 0x49A230, MultiSampleMode 0x49A250,
  MultiSampleRenderTargetMode 0x49A290, MultiSampleAntiAlias 0x49A2D0. Left unnamed, the original code ran and the
  runtime's state missed them: the options menu drew over an opaque white layer. Now the menu looks like the
  console's (throne room behind the yellow items).
- `tools/ap_to_level.sh` walks the menus into Ceylon (the menu remembers its cursor, so check with shots).

## Menu text: findings so far (history)
- The menu text is drawn by FUN_00320BC0 -> D3DDevice_DrawIndexedVertices with FVF 0x104, set through the
  game's cached wrapper 0x321F50 (SetVertexShader), 0x321E80 (SetStreamSource), 0x321ED0 (SetIndices); 0x321E60
  clears that cache after each batch. XBE_TRACE_VS=104 logs SetVertexShader callers (sdk change).
- The capture now prints each small or XYZRHW draw's vertices as the draw reads them (index + base vertex) and
  the buffer's guest address (sdk change in d3d12.cpp). The text buffer is exactly 60 x 24 bytes and moves every
  frame (0x839xxxxx / 0x83Axxxxx), but what is read there is the right kind of record (x y z color u v) shifted
  by 0, -8 or +16 bytes from draw to draw. So the vertex data is read from the wrong start address: suspect how
  the stream's start is taken (vertex buffer Data / lock offset) for these sub-allocated dynamic buffers.
- Ruled out: the runtime reads the vertex buffer's Data at draw time (vertex.cpp AddRawBuffer), SetIndices and
  SetTransform write the guest globals back, and the render thread (`-DINDY_RENDER_THREAD=OFF`, a CMake option
  now) changes nothing.
- The capture also saves the guest memory around each XYZRHW draw's buffer (vb_<draw>_<address>.bin). No
  screen-space text records (x 0..640, y 0..480, uv inside the sheet) are anywhere near: these FVF 0x104 draws
  carry world-space quads (x y z color u v, uv 0/1 per quad), i.e. the font sheet rows seen at the top left. The
  readable menu text is likely the vertex program B01C8BA1 strips with font 830D2000 (draws 0150-0166 in the
  first capture), which also leave nothing in captured frames.
- Menu navigation without readable text is guesswork; the camera moves between the door, the shelf and the
  throne per section.
- Window screenshots (`bash tools/ap.sh shot <name>`, tools/winshot.ps1, PrintWindow) show the menu text that
  frame captures leave out. New game path: menu -> Start (options) -> A (Start Game) -> save slot book ("EMPTY")
  -> A -> slot list -> A -> "ENTER A NAME" (on-screen keyboard, A types, Start accepts) -> slot shows INDY...
  `tools/ap_to_book.sh` goes from boot to the book.
- The book text is FVF 0x104 screen-space quads with the 512x512 font, drawn by FUN_00320FC0:
  `DrawVerticesUP(prim, count, obj[+0x18] ? obj[+0x18] : obj + obj[+0x2C], stride_of(fvf))`. The records in memory
  are right (x y z rhw u v, 24 bytes, e.g. 202 260 0 1 0.5616 0.1018) and start on 16-byte boundaries (..2C0,
  ..9B0), but the pointer the draw gets is 8 or 24 bytes before them (..2A8, ..9A8), so every vertex is read
  shifted and the glyph quads become streaks; it changes per frame as the text animates. Both the writer and the
  pointer are the game's own recompiled code, so suspect a mistranslated instruction in the code that builds
  these text objects (where obj[+0x2C] is set, or the vertex stores). Next: find that writer (FindRefs on the
  object fields, DumpAt) and compare its stores with the pointer.
- Corrected (per-frame trace `XBE_TRACE_ORIGIN=cap`, sdk debug code in d3d8.cpp, logs every d3d8 draw of a captured
  frame): the book and menu text are D3DDevice_DrawIndexedVerticesUP draws (vs 0x104, from 0x320DB6 in
  FUN_00320BC0), copied into the runtime's UP ring at draw time. The ring copy, its 64-byte aligned Data and the
  indices are right; the capture's raw vertex print had not subtracted first_vertex. Reading the ring with that
  in mind, the game's own vertex array is wrong in places: e.g. vertex 7 holds (0.7339 0.0509 474 412 0 1), a
  record 8 bytes off, while vertex 8 is (202 260 0 1 0.5616 0.1018). So the recompiled code that fills this array
  writes some vertices shifted. Next: find the writer of the array FUN_00320BC0 gets as vertices ([EBP+8]) and
  check its instructions against the recompiler.
- Earlier per-call-site traces (XBE_TRACE_UP, XBE_TRACE_ORIGIN=<vs>/q<count>) only log the first few draws per path
  and hid this; use `XBE_TRACE_ORIGIN=cap` with a capture.
- Ruled out: runtime address conversions (memory.cpp keeps the low bits, contiguous allocations are page aligned),
  the render thread, IsBusy/BlockOnResource (both replaced and wait correctly), vertex copy timing (the raw path
  copies at Draw).

## Playable (2026-11-08)
- With guest threads on one core the first level (the jungle, with the stone head) loads and plays; the tip box
  text renders correctly. Starting a new game made the game relaunch its own default.xbe (log: "Relaunched").
- Graphics bugs seen:
  - Sky: large white translucent sheets. Frame 131130: draws 0009-0045 (blend srcalpha/one) and 0046-0082
    (srcalpha/invsrcalpha), vertex program B01C9821 (vs_661671090BACCE2F.hlsl, a lit reflective program using
    c[97..104] and point lights c[170..182]), texture 82B11000 = clouds (decodes fine). Suspect the vertex
    program's outputs (alpha/fade or positions), not the texture.
  - Menu: text and lens flare skewed into rows at the top left live; in the 640x480 capture (130925) the font
    draws 0147-0166 (vs B01C8BA1, prim 5/6, fonts 830E8000 512x512 / 830D2000 256x512) leave nothing visible.
- Capture workflow: `$env:XBE_CAPTURE_DIR = '...'`, F3 in game; `tools/frame_summary.py <frame.txt>` groups draws by
  state, `tools/bmp2png.py` converts the BMPs (final.bmp, tex_*.bmp, --alpha), textures dump to
  out/build/release/textures/dumps with `dump_textures = true` in settings.toml.

## Open questions
- The old PC release shares the codebase and can help name game functions (camera, frame limiter, menus).

## Ghidra
- Ghidra 12.2 in `D:\Tools\ghidra_12.2_PUBLIC`, using Temurin JDK 25.0.5 in `D:\Tools\jdk-25.0.5+8`
  (set in Ghidra's `support\launch.properties`; the system Java 1.8 is untouched). Ghidra 12.x needs JDK 25+.
- `tools\ghidra.bat` opens the GUI; `tools\ghidra.bat headless <args>` runs analyzeHeadless.
- Project: `ghidra\IndyET.gpr` (gitignored), program `IndyET_xbe.exe` made by
  `python sdk/tools/symbols/xbe2pe.py config/game.toml out/ghidra/IndyET_xbe.exe`. Auto-analysis: 172 s.
- Headless runs from Claude's sandboxed shell fail with a Felix "data file must be inside the data dir" error;
  run Ghidra from a normal terminal.

## Next steps
1. Optionally REA (`npx rea-agents setup`) so the agent can query the Ghidra project directly.
2. Re-export the PE after each config change and re-import it in Ghidra.
3. Fill in the missing XDK functions and data, then write `xdk/5120/layout.toml`.
4. `xbe_symbols --sign` to produce 5120 signatures (worth sending upstream).
5. First full build and boot.

## Launcher, IndyPort (launcher/main.cpp → out/build/release/IndyPort.exe)
- Dear ImGui on Win32 + Direct3D 11. The SDK builds SDL3 with SDL_RENDER OFF, so SDL is only used for controller
  names and display modes; imgui_impl_win32 drives controller navigation through XInput.
- Home: game files status (assets folder: extracted files or an .iso), PLAY (starts IndyET.exe, minimizes, restores when
  the game exits), SETTINGS, or ADD DISC IMAGE (hard link on the same drive, else a copy with progress).
- Settings sidebar: Graphics (writes settings.toml beside the exe, keeps unknown keys), Controls, Saves (SaveMeta.xbx
  names, open folder, backup to "save backups"), About. LB/RB pages, B/Escape back. launcher.log records Play.
- Testing: INDY_LAUNCHER_PAGE=0..5 opens a page (Home, Graphics, Game, Controls, Saves, About); tools/postkey.ps1
  posts keys; tools/winshot.ps1 <png> -Name IndyPort.
- 2026-11-08 redesign: sidebar + bottom bar with Play (Start on a controller plays), banner on Home from
  launcher/banner.jpg (a royalty-free jungle temple painting the user supplied, embedded as RCDATA 101 and decoded
  with WIC; cropped to cover, faded in code), icon launcher/indyport.ico cut from the temple in the same image. The
  game's key art and film stills are not used (copyright).
- Game files: the Game page picks a disc image (.iso, checked for "MICROSOFT*XBOX*MEDIA" at +0x10000 of partition
  0, XGD1 0x18300000, XGD2 0xFD90000, XGD3 0x2080000) or an extracted folder (default.xbe, or an .iso in it) and
  writes `game_path` (UTF-8) into settings.toml. Nothing is copied. The runtime (SDK app::Settings::game_path,
  game_files.cpp) tries the chosen place first, then assets. Tested: game started from the xiso in the repo root
  with assets present, log "Game: default.xbe in ...xiso.iso", also after the relaunch; a save loaded.
- FPS counter: settings key show_fps (a GameInfo option, so the game's own settings save keeps it), drawn by
  game::FpsOverlay (src/common/fps.cpp) through the GameInfo ui hook from the game's D3D SwapCount, top left, F9
  toggles it for the run. Tested at 120: "120 FPS 8.3 ms"; F9 hides it.

## Frame rate, sound, relaunch (2026-11-08)
- 30 FPS came from the game's own limiter: vars.cfg (signed) fpsLimit=30, frame function 0x9A4C0 spins on rdtsc for
  1000/fpsLimit ms; src/common/fps.cpp sets [0x6B93A8]+0x8C from fps_cap. Simulation steps at a fixed 1/60 s
  (0x17D50), walking speed checked equal at 30 and 60.
- The vertical blank ran at ~31 Hz on the pinned core: the runtime's host threads (vblank, DPC, dsound) now run at
  time critical priority.
- Gameplay sound was silent: every world sound is a 3D buffer with min distance 0.1, and the game turns distance
  rolloff off (IDirectSound_SetRolloffFactor 0) to attenuate by volume itself; the runtime ignored it. Now honoured.
  The DSOUND functions without addresses are not used by this game (0x4B07E7 is IDirectSound_GetTime).
- Starting a level from the menu makes the game relaunch itself as a new process; the launcher runs the game in a
  job and waits for all of it.
- Load a save: main menu Load Game (below New Game) -> slot -> chapter -> mission returns to the menu on Start ->
  Start loads the level (tools/ap_to_level.sh).
- Debug switches: XBE_LOG=info|warn, XBE_AUDIO_DUMP=<wav>, XBE_TRACE_DSOUND, XBE_TRACE_WAIT, XBE_TRACE_DELAY,
  XBE_PERF, INDY_FPS=1; tools/sample_thread.ps1, tools/audio_check.py.

## Picture and controls features (2026-11-08)

- Gamepad mapping: settings pad_map (16 game buttons -> controller button or -1), src/common/pad_map.cpp in the pad
  hook before keyboard/autopilot; IndyPort Controls page with reset. Logic checked with a standalone test (A/B swap,
  LB->Black, unmapped White, View->Start). Not tried on a physical pad by me.
- Built-in texture packs: textures/packs/<name>, texture_packs = "a,b" (SDK texturedumper: the player's replacement
  folder is listed first and wins). packs/ in the repo is copied there by the texture_packs target and release.bat.
- modern_buttons pack: tools/make_button_icons.ps1 draws the 32x32 A/B/X/Y (keys be24b0363a4db709, 46079a11e789a4d5,
  46095a0cd4438b43, 2978e289885083bb) and the 128x256 icon atlas ae7c8bc40d1623af at 8x from shapes and text.
  Atlas boxes found from the dump's alpha. Black/White become RB/LB. Default on (game load hook sets it when the
  settings file has no texture_packs key).
- Sharp text and HUD (ui_upscale, SDK gpu/ui_upscale.cpp): a texture first bound in a pretransformed draw is keyed and
  a copy made on a worker: x4 (longest side up to 2048) Catmull-Rom; alpha masks (mostly 0/255, few between) get a
  two-pass box blur of ~0.75 source texel then a tightened edge -> smooth glyph outlines. Soft glows are not masks
  (a glow misread as a mask became an opaque grey disc before the "between" rule). No premultiply (additive effects).
- Sharper movies (video_filter): WMVs are 640x480; linear textures >=256x192 in screen space get kTexSmooth ->
  cubictap() 16-tap Catmull-Rom, in both the combiner and the fixed-function pixel paths (the logos use the latter).
- Sharpening (sharpen 0-100, default 40): CAS-style pass in the final blit (kBlitHlsl, opts2.x). Anisotropic default 16.
- Cinematics (.ssc) are in-engine and already follow the render resolution.
- vars.cfg already has allshadows/highresmeshes/highrestextures true; maxlights=8 is D3D8's fixed-function limit.
- Draw distance (draw_distance percent, 25-1000, IndyPort 100/150/200/300/400): 0x323A10 is the level's SetFarClip
  (float far; clamped to 65536; stores 0x6D7614 and its reciprocal 0x6D7618; 0x323160 rebuilds the projection).
  Ceylon passes 5555 (projection far 5556.37, near 1). Found by scanning guest memory for the far value and grepping
  the recompiled code for writes to 0x6D7614. src/game/hooks.cpp scales the argument. At 3% (167 units) the room's
  walls vanish entirely, so the engine culls against it too, not only the projection. 300% loads and plays; a
  longer view itself still needs an outdoor level to see (my test saves only reach Ceylon's first room).
- The inventory wheel's "U" (d-pad up) is not an icon texture: neither dump (menus, level, wheel open) holds it,
  and no new texture appears with the wheel; most likely a font letter over the dark 32x32 disc c3527d3af978232e
  and a tinted ring. It already reads as a modern dark button, so it is left. Frame captures (ap.sh snap) do not
  work after the relaunch ("no capture appeared"), which is why it was not pinned down by draw.

## Music, widescreen (2026-11-09)

- Level music was silent the first time a track played: the game copies each track into the Z: cache as name.wma_
  and renames it through the open handle (NtSetInformationFile class 10). Windows will not rename a file the CRT has
  open, the rename failed, the copy stayed .wma_ and the music thread gave up. The rename now closes and reopens the
  file. Tracks already cached as .wma played, which is why the menu music worked.
- Widescreen (aspect 0, default): the projection was 4:3 (m11/m00 = 1.333) and the frame was stretched to 16:9.
  0x323160 builds the projection and culling planes from the half angles at 0x6D75F0 (horizontal) and 0x6D75F4
  (vertical; 0x323AE0 derives it from the 640x480 viewport). src/game/hooks.cpp widens 0x6D75F0 by
  app::WideFactor (output aspect / 4:3, tan scaled) only while 0x323160 runs: Hor+ with matching culling. The frame
  is shown at the output aspect (ShownAspect). HUD: screen space draws on the main target with every vertex at z 0
  and less than 90% of the width wide get hud.x = 1 / WideFactor in the XYZRHW vertex shader (narrower about the
  centre); full width ones (fades, loading pictures, movies) stay. This game leaves the depth test on for its HUD
  (zfunc ALWAYS or LEQUAL), so z 0 is the test, not the depth state. aspect 1 = 4:3 pillarbox (the console is told
  4:3), 2 = the old stretch.
- The 4:3 render target is stretched: at 4K the 3D picture is 2880 wide; render scale 133% gives full width.
- tools/ap_to_level.sh: the menu needs ~8 s after ap_to_menu or the first presses are lost.
- Loading screens are the LevelTransitions WMVs (640x480 with letterbox bars, the map zooming to the level). The
  movie filter (cubictap) now also sharpens at the movie's own scale: Catmull-Rom pushed away from the bilinear blend
  of the 4 nearest texels, clamped to their range (no halos). A final-pass CAS cannot do this for a 6x frame.
  Redrawing them (or shipping AI upscales) would copy the game's art, so it is not done.
- Movies on a widened view (FitMovie in d3d12.cpp): the rows with picture are found by brightness (Y of the YUY2
  frame), and the frame is zoomed until the picture fills the height but never past the screen's width: the map
  transitions lose their letterbox bars and fill 16:9, the 4:3 logos keep bars at the sides. The zoom only eases out
  within a movie (reset when another texture or a 30 frame gap). Passed to the XYZRHW shader as hud.xy.
- Test hygiene: tools/ap_to_level.sh can miss the "down" on the main menu and walk into New Game, where its A presses
  type a name and can start a new game with a new save (it made "IndyY", 0064114C19B3, on 2026-11-09). Check the
  cursor with a screenshot before pressing A.
- Full width (full_width, default on): in widescreen the screen's 4:3 targets (gw*3 == gh*4: 640x480 and its
  fractions; square shadow targets stay) are created WideFactor times wider (CreateTargetResource), so no detail is
  lost stretching. Uses of one scale were split into across/down: SetViewportScissor, ScaledRect (clears), CopyByDraw
  and CopyByRegion rects; TargetScale (points, the half pixel shift), the wide-tap factor and the slope bias use the
  vertical scale. Targets are remade when the factor changes (ApplySettings). Checked: menu, level, pause, HUD,
  identical framing to the stretched path, sharper.
- Shader disk cache: D3D12Backend::Compile keeps every compiled shader as shadercache\<hash>.cso beside the exe
  (hash of source, entry and profile; written as .part then renamed). To the menu: 20 compiled on the first run,
  0 on the second (XBE_PERF counts).
- Release: release.bat finds 7-Zip in Program Files when it is not on PATH and writes IndyPort.zip (59 MB: both
  exes, compiler without work, textures\packs, empty assets, VC runtime, README). Clean install test (unzipped
  outside the repo, game_path to the xiso): the game code built on first start in ~35 s, the game ran from the ISO
  with the modern_buttons pack.

## Keyboard and mouse (2026-11-09)

- The game's own layout (Options, Controls, Configuration 1): A Attack 2, B Jump/swim, X Attack 1, Y Action,
  Black Draw/pack, White Reload, LT First person, RT Guard mode, d-pad up Open/draw item, down Close/pack, left and
  right scroll items, right stick Camera/rope, Start Pause, Back Back.
- src/common/keyboard.cpp: settings keys = 24 pairs (16 buttons in pad_map order, left stick U D L R, right stick U
  D L R), Windows virtual keys incl. mouse buttons, 0x100/0x101 wheel up/down (a notch is a 90 ms press). Mouse
  look: raw input (registered in the GameInfo window hook), speed smoothed over ~30 ms, past a 0.22 dead zone,
  1500 counts/s full at sensitivity 50; cursor hidden (WM_SETCURSOR) and clipped while focused. Tested with
  tools/sendinput.ps1: 500 counts right turned the camera right ~90 deg, W walked forward.
- IndyPort Controls: mouse look, sensitivity, invert, two slots per action (click then press a key / mouse button /
  wheel; right click clears), reset. Each keyboard row shows the game's Xbox button it presses as today's controller
  labels it (Black RB, White LB, Start Menu, Back View; the gamepad mapping does not apply to keys) and the stick
  directions as LS / RS with an arrow. Tested with tools/clickat.ps1 (real clicks; its Y is the window image's, which
  lands one row higher: the title bar is not counted).

## Typing names (2026-11-10)

- New Game's "Enter a name" box is the game's text box class (vtable 0x58DD00, made by 0x22D600, 0x160 bytes):
  ASCII text at +0x2C, charset index +0x28 (0x632710, A-Z 0-9 for the pad), cursor +0x12C, limit +0x13C (8 there).
  0x22D700 (thiscall, one DIK code, ret 4) is its key handler for the Xbox keyboard: Backspace 0x0E, Delete 0xD3,
  arrows, Home/End; other keys through the DIK table at 0x64B520 (0x64B620 shifted), made upper case. 0x22DCE0 runs
  every frame while the box is up (found by counting calls of the class's methods).
- src/game/hooks.cpp: after 0x22DCE0, keys queued by keyboard.cpp are fed to 0x22D700 on the game's thread.
  keyboard.cpp: while the box was seen in the last 200 ms, WM_KEYDOWN of letters, digits, Backspace, Delete, Home,
  End, left/right go to the queue as DIK codes (MapVirtualKey, 0x80 for extended) and those keys' bindings are off;
  Esc presses B (leave), Enter and up/down keep their bindings (OK). The game has no space in names.
- Tested: slot 6, Backspace x5 and M E R T space 7 with real keys gave MERT7; Esc went back to the book; no save
  written. In Ceylon (Load Game, slot 1) W still walks.

## Mouse camera, one to one (2026-11-10)

- How it was found (new autopilot commands, src/common/autopilot.cpp): `scan start|same|changed|inc|dec|eq|mark|
  back|list` narrows floats in guest memory by how they change; `watch <addr> [w|rw]` sets a hardware breakpoint
  (DR0/DR7 on every thread) and `watch list` names the code that touched it by the nearest export of IndyET.dll
  (every recompiled function is exported; the DLL has no PDB). The right stick X is -1 at three heap copies while
  held (pad layer 0x28D20/0x28EF0); the action mapper 0x8A630 reads it; consumers ask 0x8A5B0(player, &record,
  action, history, back) for an action record (player object + action*16 + 0x3F4; 0x3F8 is one history frame). A
  temporary hook on 0x8A5B0 showed action 0x13 (camera x, scaled by 10 in the mapper) and 0x14 (camera y) read at
  0x104128 in 0x1040B0, which gathers the player's input (deadzone 0.1, times 0.1) and returns the camera pair in
  its second argument to 0x10B360 (return address 0x10B3F9).
- 0x10B360 is the third person camera's update (this = the camera, 0x015260A0 in Ceylon). The stick is squared
  (v*|v|) and adds to a yaw speed [+0x7C] (clamped and damped: inertia) and a pitch speed [+0x80]; [+0x84] is the
  drift back behind Indy; [+0x4C] = the camera stick is non-zero this frame, which zeroes the drift and the idle
  timer [+0x54] (that recentres the camera after ~3 s without input). There is no yaw angle: 0x10B1A0 returns the
  flat vector from the camera [+0x130] to its target [+0x100], which is turned by the yaw speed (fsin/fcos). The
  pitch is an angle, [+0x68] (0.2 at rest, [+0x6C] its default), less the pitch speed, kept within limits.
- src/game/hooks.cpp: before 0x10B360 the mouse movement since the last frame is taken (keyboard.cpp
  TakeMouseCamera: 0.0022 rad a count at sensitivity 50; the view turns the way the mouse goes; invert applies to
  the pitch) and added to [+0x68]; the vector 0x10B1A0 returns to 0x10B513 is turned by the yaw; and while the mouse
  rather than the stick moved the camera last, the camera x that 0x1040B0 returns to 0x10B3F9 is set to 1e-4 when
  it is zero, so [+0x4C] is set: no drift back, no recentring. The stick (or IJKL) hands the camera back to the
  game until the mouse moves again. While the hook runs (seen in the last 200 ms) the mouse feeds no stick;
  elsewhere (menus, other cameras) the old mouse-as-stick path stays.
- Tested in Ceylon with real mouse input (tools/sendinput.ps1): 60 counts right turned the view a little right;
  400 right then 400 left came back to the same view; the view stayed put 5 s after the mouse stopped; mouse up
  looked up; W walked the way the camera faced; first person (LT) turned with the mouse, and the third person
  camera came out of it facing the same way.
- tools/ap_load_slot1.sh: Load Game, slot 1, Ceylon, with pixel checks (tools/checkpx.ps1) before each A.

## Keyboard and mouse, round two (2026-11-10)

- Default bindings are the user's own: A left mouse / Enter, B Space / Backspace, X F, Y E, Black Tab, White R,
  LT left Alt, RT right mouse, d-pad arrows (1, 2, wheel), Start Esc / Enter, Back Backspace, LS click Z, RS click
  middle mouse, W A S D, I J K L (keyboard.cpp kDefaults, launcher kDefaultKeys).
- Cursor: it showed because the runtime's window procedure hands messages to ImGui (the FPS overlay) first, and
  ImGui answered WM_SETCURSOR with the arrow; fps.cpp sets ImGuiConfigFlags_NoMouseCursorChange, keyboard.cpp hides
  the cursor on WM_SETCURSOR and clears the window class's cursor. Checked with GetCursorInfo (DPI aware): hidden in
  play and in the pause menu.
- Alt: WM_SYSKEYDOWN / WM_SYSKEYUP / WM_SYSCHAR and SC_KEYMENU are swallowed (Alt+F4 still closes), so Alt (first
  person by default) and Alt with a letter no longer start the window menu's modal loop. Holding Alt 10-16 s with
  real input kept LT at 255 every frame (logged) and first person on; the one drop seen came from the test tool
  activating the window between calls.
- First person (LT): 0x108450 (this = camera) keeps real angles, yaw [+0x5C] and pitch [+0x58] (clamped there),
  driven by speeds [+0x70]/[+0x74] from the stick (cubed, with inertia); it gathers input through 0x1040B0 (return
  0x10850A). hooks.cpp adds the mouse to the angles before it runs (yaw + counts, pitch + counts, both checked on
  screenshots); the third person hook leaves the mouse to it while it runs.
- Menus: the player's input is gathered (0x1040B0, any caller) only in play; keyboard.cpp counts mouse buttons, the
  wheel and mouse movement only within 200 ms of that, so menus take keys only (a left click in the pause menu did
  nothing). The game stops gathering input that way in some moves (an attack's animation, the whip swing), which
  looked like a menu and let go of a held left button mid-swing: a mouse button pressed while playing now stays held
  until it is let go (logged: A stayed 255 across such a gap). Only new presses are ignored in menus.
- Button icons "Keyboard and mouse" (texture_packs = keyboard_icons): launcher/key_icons.cpp draws the pack with
  GDI+ into textures/packs/keyboard_icons from the bindings whenever they or the choice change (and at launcher
  start): key caps with the key's label, a mouse with the bound button lit, W A S D and the arrow keys as small
  clusters for the sticks and the d-pad, the mouse for the right stick while mouse look is on. The menus' 32x32 A B
  X Y use a key bound to the button rather than a mouse button. Seen in Ceylon: "Move the [W A S D] thumbstick".

## Seam fill (2026-11-13, v1.1.0)

- Pale dots in rows along the edges of stones, beams and boxes at some angles (reported at 4K; their size followed
  the render scale: render target pixels). They are gaps between a level's triangles (corners not bit equal,
  T junctions) through which the cleared background shows: nothing is drawn behind the inside of a stone.
- Ruled out on the way, and reverted: `precise` on the fixed function clip position and a tolerant EQUAL test for
  second passes (a debug mode painting EQUAL passes black showed no failing pixels on the stones); CPU writes to
  the frame (counted: none during play); conservative rasterization (closes the gaps but extrapolates texture
  coordinates at edges: new dashes on Indy's hat band); an image fill keyed on "farther than both sides" (caught
  the holes in alpha tested foliage).
- d3d12.cpp SeamFill (setting `seam_fill`, default on; launcher Graphics, "Fill seams"): before the frame is shown,
  when it is the colour target last drawn with a depth target of its size and the scene was drawn since the last
  frame, a full screen pass (kSeamHlsl) over a copy of it: a pixel whose depth is still the clear value (never
  drawn) takes the colour of the pixels across it when those, and the next ones outward, were drawn on one plane
  (reversed depth linear on screen; 0.1% tolerance), for gaps one or two pixels wide in four directions. Checked
  with a debug colour in Ceylon: nothing on the rock or the bushes in front of it; only one or two pixel holes in
  distant foliage against the sky (the sky writes no depth).

## Europe (PAL) release (2026-11-14, v1.1.0)

- Asked for on GitHub. "Indiana Jones and the Emperor's Tomb (Europe) (En,Fr,De,Es,It)": the same XDK (5120) and
  title ID (0x4C410007) as the USA disc, so saves on E: are shared; entry 0x47E365 (USA 0x47DE05), sha1
  4e93d98cf3a67b4865c61dcaf3833912a698ab5e. The code is the USA code linked a little differently: XDK library code
  +0x5A0, .data +0x900/+0x910, the game's own functions shifted by region (-0x110 .. +0x2A0).
- Its own exe, IndyET_EU.exe (CMakeLists: built when assets_eu/default.xbe and config/game_eu.toml exist; copy the
  xbe out of the disc with `python tools/xiso_file.py <iso> default.xbe assets_eu/default.xbe`). The same port at
  that release's addresses: src/game/addresses.h names each hooked function and address (FN_*, k*), INDY_EU picks
  the Europe column; src/game_eu/hooks.cpp includes src/game/hooks.cpp with INDY_EU set.
- config/game_eu.toml and the addresses were mapped with tools/map_release.py: code by masked byte matching near the
  same address (call and jump displacements and anything that looks like an image address left out, the match must
  be the only one), data through the instructions that load it (several must agree). All 146 config addresses and
  the hooks' addresses were found.
- The disc installs its data to Z: (install_pal.dat; USA install.dat), and skips the install when files are there:
  with the USA data in hdd/Z, the title logo was a green and white checker texture. GameInfo `cache` (SDK) gives
  the Europe exe its own Z folder, hdd/Z_EU; E: (saves) stays shared.
- Launcher: reads default.xbe's header in the chosen folder or disc image (the XDVDFS root directory) and starts
  IndyET.exe or IndyET_EU.exe; the Home page says Xbox (USA) or Xbox (Europe).
- Checked (autopilot): boot, install, main menu, the USA saves in the save book, Ceylon from slot 1, widescreen,
  mouse camera. The game's language follows the console's (English); the other four are on the disc.
- Testing tools take `INDY_EXE=IndyET_EU` (tools/ap_start.ps1, winshot.ps1, sendinput.ps1).
- Button icons: the Europe disc's icon atlas is 256x256 (hash 580cbc930c7d23a5; USA 128x256 ae7c8bc40d1623af), laid
  out differently and with LT, RT, LS, RS lettered again for French (G D), Italian (S D) and Spanish (I D). Its boxes
  (found from the alpha of a dump) are in tools/make_button_icons.ps1 and launcher/key_icons.cpp; the 32x32 A B X Y
  are the same textures as the USA disc's.
- Game language: the setting `game_language` (XC_LANGUAGE: 1 English, 3 German, 4 French, 5 Spanish, 6 Italian;
  launcher Game page, shown for a Europe disc) is what ExQueryNonVolatileSetting reports when GameInfo `languages`
  is set (the Europe exe); else English. The disc installs that language's data (install_fra.dat, version_fra.dat)
  over Z:, so each language past English has its own folder: hdd/Z_EU_fr, _de, _es, _it. Checked: French menus and
  hints after a first start's install.

## HUD: the advanced canteen, the death fade (2026-12-17)

- The advanced canteen's gauge is one piece from about 15% to 37% of the width, past the 30% corner rule, so it
  stayed in the middle while the health gauge moved out. A corner piece is now also one that starts in the outer
  20% and ends within 45% (mirrored on the right); the old rule stays for the rest (the item wheel's side rings at
  about 31% and 69%).
- The fade on death covered only the 4:3 middle (user's report): taken to be drawn in pieces each under 90% of the
  width, so they were narrowed like HUD pieces. A screen piece with no texture (or reading a render target) that
  reaches the left or right edge and is 40% of the height or more is now a cover and stays at full width. Not
  seen: both left for the user's test.

## Upscaled textures, a test (2026-12-12)

- tools/upscale_textures.py: Real-ESRGAN (realesrgan-ncnn-vulkan 20220424, model realesrgan-x4plus, in out\realesrgan,
  not in the repo) over textures\dumps into textures\replacement, x4, longest side at most 2048. Skips P8 (all of
  this game's P8 dumps are lightmaps and shadow blobs), the font keys, keys a built-in pack replaces (the player's
  folder would win over modern_buttons' 580cbc930c7d23a5), under 32 px. Each texture is wrapped with its opposite
  edges (1/16 of the side) before and cut after, so tiling walls have no seam (edge difference measured about the
  same as inside); alpha upscaled alone as grey. 146 textures in 45 s on an RX 9070 XT, 149 MB.
- Whole game without playing it: tools/extract_pak_textures.py reads the paks on the disc image. A pak: header
  (0x00052020, string table size, 0, size, 0x8000, count), a u32 offset table into the string table, the string
  table, a folder table, then resources one after another, each u32 1, u32 its own offset, u32 size, u32 size,
  u32 0, u32 name length, name; the next at offset + size. In a .mtx resource a texture is name fields, then u32
  width, height, 0, 0, level 0 size, 8, format (0x41 DXT1, 0x45 DXT5, no others on the USA disc), 1, the data and
  its mipmaps. Key = Hash(level 0, Hash({Xbox format 0x0C / 0x0F, w, h})): 43 of res_m01_srilanka_01's match the
  game's own dumps and decode within 1/255 of them. 85,731 textures in the 67 paks, 10,861 different, 4,399 of
  32 px and up; the dumps' P8 lightmaps are not in the paks. Upscaled: about 1.9 GB of PNG. The player's
  replacement folder, not the repo: the images are the game's.

## Turkish translation (2026-12-12)

- Setting `translation` = "tr" (launcher Game page, "Türkçe", both releases; it sets game_language to English). The
  game's text lives on Z: in plain files, [KEY]text lines in Windows-1252: gameinfo\strings\strings.str (menus,
  items, 297), gameinfo\strings\gen_dialogue.str and m01-m10_dialogue.str (subtitles), gameinfo\tips.txt,
  objectives.txt, missionlist.txt (chapter names), interfc\credits.txt. USA and Europe English files are the same
  but for strings.str (Europe has two more lines) and credits' trailing spaces, so one translation serves both.
- SDK: GameInfo::overlay(device, host) gives another host file for a file opened to read (NtOpenFile,
  NtCreateFile with FILE_OPEN and no write access, NtQueryFullAttributesFile), on a host folder or on the disc
  image (host empty there); never for writes, so the game's install still writes its own files. device is the
  path under its device with links followed (\Device\CdRom0\..., \Device\Harddisk0\Partition5\... for Z:).
  src/common/translation.cpp: for a path on D: or Z:, translations\tr\<path> (UTF-8 in the repo) is encoded once
  into hdd\translation\2\tr\text\<path> and read from there.
- The text is read from Z: (the game copies it there from install.dat), but the font is not read from
  interfc\indy.mbf at all: the tests showed the text right and the letters as Latin-1's Ý Þ Ð ý þ ð. Every
  archive on the disc, pak\res_null.pak (menus) and the 66 pak\res_m*.pak (levels), holds its own copy of the
  file (entry "interfc\indy.mbf", same textures and glyph table byte for byte), and the game reads it from there
  ("%s\indy.mbf" with "Interfc", 0x5FB784, read through the game's archive layer). A patched 30 MB copy of each
  archive would be 2 GB, so the SDK has GameInfo::read_patch(device, host): {offset, bytes} spans laid over what
  NtReadFile / NtReadFileScatter read from a file opened to read (disc or host). translation.cpp finds the font in
  an archive (first "BankGothic Lt BT\0", the next 4 MB), patches that copy and keeps the changed bytes: 20 KB in
  67 spans, made once per archive and run (0.17 s). Checked offline: the patched res_null.pak's fonts are the
  checked indy.mbf's, nothing else changes. The indy.mbf overlay stays for the copy on Z:.
- Colour: the textures are not white everywhere. A block with ink has colours white and black (ink on white), an
  empty block black and black, so new ink drawn into the empty boxes came out black (second test). Every block
  encoded again gets white, white, index 0 (kMade 3).
- Font: interfc\indy.mbf has five sizes of BankGothic Lt BT ("BankGothic Lt BT\0", height i32, ..., at +20 width,
  height, DXT5 size; data at +32; at data + size + 12 a table of 255 glyphs from character 1, 24 bytes: u0 v0 u1 v1
  floats, three int16 metrics). Same textures in both releases (keys 32e55458f7625521, cbea35c4c8d7f69c,
  63a2aab7d65f6005, 60a1460f61441655, 430238607f2021d7); white, only the alpha carries the glyphs. Latin-1 has
  Ç Ö Ü ç ö ü; Ğ İ Ş ğ ş are made from the player's own file at run time: the breve from Ñ's tilde, the dot one of
  Ï's / ï's, the cedilla Ç's / ç's, drawn over the boxes of characters 1-5 (never shown), the alpha of those blocks
  encoded again, the glyphs of D0 F0 DD DE FE pointing there. The font's lowercase is small capitals, its i has no
  dot: 0xFD (ı) takes that glyph and i gets a dotted one, so the files' keys ([MoveIndy], M01_SriLanka_01) keep
  their 'i'. Checked offline (the patch built into a test program on both files, drawn back): only boxes 1-5 and
  those seven glyphs change.
- Not translated: the speech, and any text inside the movies.

## In-game settings menu (2026-11-22, issue #3)

- src/common/menu.cpp: F1, or L3 and R3 together, opens a settings menu over the game (GameInfo::ui draws it
  with ImGui's draw lists; its own navigation from the polled pads, so every controller SDL sees moves it, not only
  XInput ones as ImGui's backend would). Items are the launcher's (same texts, so the launcher's translations, its
  lang.cpp built into the game, its language from settings.toml): display mode and resolution (ApplyDisplay),
  aspect, HUD position, VSync, render scale, frame rate limit, draw distance, field of view, FXAA, Fill seams,
  sharpening, sharper movies, FPS counter, vibration, mouse look, sensitivity, invert. All are read live by the
  runtime (ApplySettings remakes the targets for a new scale) or by the hooks.
- Input: MenuPad runs after the pad mapping and the autopilot, before the keyboard. Open: every pad is cleared and
  the keyboard skipped; closed: a pad is kept from the game until neutral and the keyboard until Esc, Enter, the
  arrows... are let go, so the B or Esc that closed it does not jump or unpause. L3 or R3 alone are held back
  150 ms to see whether the other follows, then given (a tap let go in the wait is given late, 80 ms). Opened while
  playing (HudSpread), Start is pressed for 120 ms first: the game's pause menu, so it stands still behind. The
  mouse camera is held while open.
- Saving: app::Save now writes into settings.toml as it is (it rewrote the file, dropping the launcher's own keys
  such as its language). Checked: a change and back gave the same file; F1, the d-pad, B, Back+Start, Start alone,
  F1 while playing (paused), Esc closing (stayed paused). The controller's combination was Back and Start at
  first; the user chose L3 and R3 (it keeps Start and Back free of the 150 ms wait).
- Quit game (issue #4: the Xbox game has no way out but Alt+F4): the menu's last item, an Action. A or Enter arms
  it, a second press closes the menu (saving) and posts WM_CLOSE to the window, the same path as Alt+F4; moving
  off it or reopening the menu disarms it.

## HUD position, the game on the command line (2026-11-22, issue #3)

- Asked for on GitHub (#3, ultrawide 3440x1440): the HUD to the sides, and playing without the launcher
  (EmulationStation on a TV).
- HUD position (setting `hud_position`: 0 the 4:3 middle, 1 a 16:9 area, 2 the screen's edges; launcher Graphics,
  with the 16:9 aspect). A HUD piece is already drawn narrower about the centre (DrawConstants hud.x); hud.z now
  moves it sideways after that. Only pieces wholly in a top corner (outer 30% of the width, top 30% of the height,
  from ScreenSpanX's x span and greatest y) move, all on a side by the same distance, so a gauge's parts stay
  together. Wider rules broke things: by side of the centre the item wheel's side rings flew apart; by the outer
  30% alone the tip box's "Tip:" left its box. Only while playing (GameInfo hud_spread: the player's input or the
  first person camera read in the last 100 ms), so menus, the pause menu and the save book stay whole. Checked at
  3440x1440: menus, pause menu, tip box and item wheel unchanged; the corner gauges need a fight to show and were
  left for the user's test.
- The game on the command line: `IndyET.exe "<iso or folder>"` (the first argument not starting with --) comes
  before game_path. A copy of the other release, given or chosen, is handed to its exe (GameInfo handovers, by
  the xbe's SHA-1) with the same options; checked: IndyET.exe on the Europe disc started IndyET_EU.exe on it.

## Launcher look, 1.1.0 (2026-11-14)

- From a design the user made on launcher 1.0.0 (its source), with the port's changes since 1.0.0 (Europe release,
  game language, Fill seams) applied onto it. The pages are tabs in the launcher's own title bar with the window's
  buttons (WM_NCCALCSIZE takes away the system one, WM_NCHITTEST makes the bar a drag area left of the tabs, the
  edges resize). Home is the jungle temple painting across the page with the game's name, Play, the game found and
  cards to the Game, Saves and Advanced pages; the other pages keep the bar along the bottom with Play.
- Motion: buttons (PaintedButton) ease into a hover glow and lift and sink when pressed, the painting drifts slowly
  with lit dust over it, each page fades in; Windows' "animation effects" setting turns all of it off.
- Fixed in the design: the glow was drawn as overlapping outlines and showed as stripes around Play (now faint
  filled layers that fall off evenly); the gradient skipped the page's fade; the bottom bar's Play was narrower
  than the room the bar left for it; Play started the USA exe for a Europe disc. Home names the release found.
- The design had the game's official character art over the painting; it was left out, as the port ships no
  game assets. Quick settings left Home; they are all on Graphics.

## Launcher 1.0.0 (first public release): languages, updates, Advanced page (2026-11-10)

- Sidebar: "Indiana Jones and the Emperor's Tomb PC Port by MertCNOZ" under the logo; a GitHub button (top right of
  the Home banner) opens github.com/MertCNOZ/IndyPort.
- Languages (launcher/lang.cpp): English, Turkish, Russian; settings `language` = auto (Windows' UI language), en, tr,
  ru. Texts stay English in the source and are looked up by that text (T()); Row, Desc, Heading, PageTitle, Button
  and Combo translate on their own, "Text##id" labels keep their id. tools/lang_table.py holds the table and writes
  launcher/lang_table.inc (UTF-8 as byte escapes). Fonts load Latin Extended-A, Cyrillic and arrows. Checked on
  screenshots in Turkish and Russian (Home, Graphics, Controls, Advanced).
- Advanced page: language; `close_on_play` (close rather than minimize; the game's job handle closing does not end
  it); `update_check`, Check for updates, Releases page; Clear shader cache (shadercache beside the exe).
- Updates (launcher/update.cpp): GET api.github.com/repos/MertCNOZ/IndyPort/releases/latest (WinHTTP, user agent
  IndyPort-Launcher, nothing personal sent); tag_name, body, html_url and the IndyPort*.zip asset's
  browser_download_url, read with a small JSON string scan. A newer tag shows "A new version is available" on Home
  and Advanced; Update now downloads the zip to update\, unpacks it with Windows' tar.exe into update\new and copies
  each file over the port's, renaming one in place (the running launcher) to .old first; the next start removes the
  .old files. Paths that belong to the player are never written (assets, hdd, logs, save backups, shadercache,
  settings.toml, textures\replacement, textures\dumps). Then the new launcher starts and the old one closes.
  INDYPORT_UPDATE_URL replaces the API address for testing.
- Tested with a local server (python http.server) and a fake v9.9.9 release in a separate folder: the notice
  appeared at start, Update now replaced IndyPort.exe and added the release's file, did not apply the zip's own
  settings.toml and hdd file, restarted into the new launcher and the .old file was gone.
- Releases: build IndyPort.zip with release.bat and attach it to a GitHub release tagged vX.Y.Z (kVersion in
  launcher/main.cpp must be bumped to match).

## Extras (2026-11-09)

- fov (70-120%, app::Settings): the 0x323160 hook scales the tangents of both half angles (0x6D75F0 and 0x6D75F4)
  on top of the widescreen factor. The inventory wheel draws its items in 3D inside 2D rings, so the HUD pieces are
  scaled by the same (hud.x = 1 / (wide * fov), hud.y = 1 / fov): checked at 120%, items inside their rings, the HUD
  ~83% size. At 140% before this they sat off their rings.
- rumble (0-100%): GameInfo rumble hook scales both motors.
- fxaa (default off): classic PC FXAA in the final blit (kBlitHlsl, opts2.y), before the sharpening.
- Skip intro: not done. The logo movies are not opened through NtCreateFile/NtOpenFile (no open in the log while
  they play), so there is no file to hide; they can be skipped with a button press anyway.

- 2026-12-25, the user's screenshot: the advanced canteen's water moved to the side, its frame did not. The frame
  (h_waterbig_txr in interfc\hud.mtx, set up at 0x299AC4..0x299B6C) is a 256 x 32 picture at x 50, y 73, clear past its
  right end, so the piece spans 50 to 306 of 640: 47.8%, over the 45% limit. h_healthbarbig_txr (the larger health
  gauge) is the same size and place. The limit is now half the width.

## 5.1 surround (2026-12-25)

- Issue: "the port is stereo only, the Xbox had 5.1". Right for the effects: every world sound (0x7B1E0) is a 3D
  buffer with six mix bins, table 0x621C50: 6, 8, 7, 9 (crosstalk front left, back left, front right, back right),
  2 (centre) and 10 (I3DL2 reverb send). Nothing is sent to the LFE. Music streams (0x7CB5C) and the movie player
  (0x31A473) give no mix bins, so DirectSound's default: front left and right. All 139 WMA files and the 12 WMV files
  with real sound are 2 channel 44.1 kHz; the 66 cinematics have a mono 8 kHz track.
- The game never looks at the console's audio setting: XGetAudioFlags (0x48C66E) has one caller, DSOUND's own start
  (0x4B0FC8). DSOUND turns it into one "surround" byte (0x4B35D5, 0x4B3AF8: speaker config 2 or the AC3 bit 0x10000,
  headphones off), which its 3D pass reads. The runtime's DSOUND was written for a stereo console: that byte off, the
  back crosstalk pair silent, and the six speaker bins folded to two at the end.
- With the byte on (0x4B24FF): back share r = clamp((1 - |el|/90) (|az|/90 - 1) + 0.5, 0, 1); when s = distance x the
  voice's x the listener's distance factor is below 0.5, r = 0.5 (1 + (r - 0.5) s). Levels are 1000 log10(1 - r) mB on
  the front crosstalk pair and the centre and 1000 log10(r) on the back pair, so they share the power. BackShare in
  dsound.cpp.
- This game sets both distance factors to FLT_MIN (0x7C2AA, 0x7C176), so s is 0 and r is always 0.5: on a surround
  Xbox every effect plays at -3 dB from the front and from the back pair wherever it is, and only the centre (front, within
  45 degrees, ShareCentre) and the ears' delay tell its direction. Kept as the console does it. Making the back
  speakers follow the direction means a distance factor of 1 in BackShare (a change from the original).
- Still missing, in stereo as well: the voice processor's HRTF filter (31 taps an ear, table 0x4B9B90, sign and
  magnitude bytes, index 0x4CB150). The runtime only applies its delay, so left and right differ little in level.
- Output: audio/xaudio2.cpp mixes 5.1 when the device has back or side speakers (its channel mask), else stereo.
  Setting audio_output 0 auto, 1 stereo, 2 5.1; IndyPort Game page, Sound output. The matrix to the device is ours: the
  back pair on back or side speakers (both at -3 dB on 7.1), a missing centre or back pair folded to the front at -3 dB.
  A headset whose driver reports 7.1 gets 5.1. The choice is made once, at the game's start.
- Checked without 5.1 speakers and without running the game: dsound.cpp and dsp_image.cpp built into a test that makes
  the game's own calls with its dsstdfx.bin. The stereo mix is bit for bit the one from before; in 5.1 a sound on the right
  has back = front, one ahead has the centre, the reverb tail is in all four corners, music is in the front pair only.
  XAudio2 opened on an 8 channel device in all three settings. Not checked: by ear, or in the game itself.
- XBE_AUDIO_DUMP writes the mix's own channel count (6 in 5.1); tools/audio_check.py lists each channel. Log line
  `audio: 5.1 mix, the device has 8 channels (speakers 63F)`.
