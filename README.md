# IndyPort: Indiana Jones and the Emperor's Tomb on PC

An unofficial native PC port of the original Xbox version of *Indiana Jones and the Emperor's Tomb* (USA and
Europe), made by statically recompiling the game's code with [Xbox XBE Recomp](https://github.com/TGP482/XboxXBERecomp).
It comes with **IndyPort**, a launcher for choosing your copy of the game and setting up graphics and controls.

PC port by [MertCNOZ](https://github.com/MertCNOZ).

**[Download the latest release](https://github.com/MertCNOZ/IndyPort/releases/latest)**

![The IndyPort launcher](docs/launcher_home.png)

> [!NOTE]
> No game files are included. The port runs from your own legally acquired copy of the game: a disc image (`.iso`)
> or the extracted files of the Xbox USA or Europe (PAL) release.

## Getting started

1. Download the release and unzip it anywhere.
2. Run **IndyPort.exe**.
3. On the **Game** page, choose your disc image (`.iso`, a whole disc dump or an xiso) or the folder of the
   extracted game (the one with `default.xbe`). Nothing is copied; the port reads the game where it is.
4. Press **Play**. The first start compiles the game's code for your PC; this only happens once.

Without a choice in IndyPort, the port also finds the game in an `assets` folder beside it.

## Without the launcher

IndyPort is only needed to choose the game and change settings; they are kept in `settings.toml` beside it, and
the game reads them itself. After that, `IndyET.exe` (or `IndyET_EU.exe` for the Europe release) starts the game
directly, and it can be given the game on its command line, as front ends such as EmulationStation or Playnite do:

```
IndyET.exe "D:\Games\Indiana Jones and the Emperor's Tomb.iso"
```

Either exe hands a disc of the other release to the right one, so `IndyET.exe` works for both. IndyPort itself can
be used with a controller (LB / RB change pages, A chooses, Start plays).

**In-game settings**: press **F1**, or **L3 and R3 together** (both sticks pressed in) on a controller, for a settings menu over the
game: display mode, resolution, aspect ratio, HUD position, VSync, render scale, frame rate limit, draw distance,
field of view, FXAA, sharpening, vibration and the mouse. The d-pad or the arrow keys move it, B or Esc closes it;
changes apply at once and are saved for IndyPort too. Opened while playing, it pauses the game first. Its last item,
**Quit game**, closes the game (press A or Enter twice).

## USA and Europe releases

Both Xbox releases run: the USA disc and the Europe (PAL) disc, *Indiana Jones and the Emperor's Tomb (Europe)
(En,Fr,De,Es,It)*. IndyPort reads which one you chose and starts the right port for it; the Home page names it.

- **Five languages** on the Europe release: English, French, German, Spanish or Italian, chosen on the Game page.
  The first start in a language installs its files from the disc, which takes about a minute.
- **Turkish** (Türkçe) on either release: a translation of all the game's text (menus, subtitles, tips, objectives,
  chapter names, credits) with the English speech, chosen on the Game page. The font's missing letters (Ğ İ Ş ğ ş)
  are made from your own game files when it starts.
- **Saves are shared**: both releases use the same saves, so a game saved on one continues on the other.
- The modern Xbox and keyboard and mouse button icons cover both releases, including the Europe release's French,
  Italian and Spanish trigger and stick icons.

## Features

### Display and performance
- Fullscreen, borderless or windowed, at any resolution.
- **Widescreen**: a wider view at your screen's shape (16:9, 21:9) with the menus and HUD kept in proportion, or
  the original 4:3. On wide monitors the gauges in the HUD's top corners can move out to a 16:9 area or to the
  screen's edges (Graphics, HUD position).
- Render scale from 50% to 200% (supersampling above 100%).
- Frame rate limit of 30, 60, 120, 144, 165, 240, your monitor's refresh rate or unlimited. The game keeps its speed at any
  frame rate.
- An FPS counter (F9 in the game toggles it).

### Picture
- **Sharp text and HUD**: the game's fonts, menus and HUD are upscaled on your PC with smooth outlines, so they stay
  crisp at 4K.
- **Modern Xbox button icons** in the game's prompts and menus (LB/RB for White/Black, LT, RT, LS, RS), drawn for
  high resolutions, or **keyboard and mouse icons** drawn from your own key bindings. The original icons are one
  click away.
- **Sharpening** (contrast adaptive) and up to 16x anisotropic filtering for the game's low resolution textures.
- **Draw distance** up to 400% of each level's own.
- **Fill seams**: fills hairline cracks between surfaces that can show as pale dots at high resolutions.
- **Sharper movies**: the game's 640 x 480 videos are scaled with a sharper filter.
- Texture packs: images in `textures\replacement` replace the game's textures; the game's textures can be dumped
  to make them.
- Sharper textures with AI (scripts in this repository): `tools/extract_pak_textures.py` takes every texture from your game's level archives and
  `tools/upscale_textures.py` upscales them 4x with [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN)
  (realesrgan-ncnn-vulkan) into `textures\replacement`. It needs Python with Pillow; the images stay on your PC.

### Sound
- **5.1 surround**: on speakers or a headset set to surround in Windows the game's effects and their echo also play
  from the centre and rear speakers, as on an Xbox set to surround. Stereo devices get the stereo mix (Game, Sound
  output). Music and movies are stereo on the disc.

### Controls
- Xbox, PlayStation and Switch controllers, with hot plugging and rumble.
- Remap every button of the game's controller in IndyPort, with a reset to defaults.
- **Keyboard and mouse**: every button and stick direction can be bound to two keys or mouse buttons. Defaults:
  move W A S D, action E, attack left mouse / F, jump Space, first person Left Alt, guard right mouse, draw / pack
  Tab, reload R, items arrow keys, 1, 2 and the wheel, pause Esc, camera I J K L.
- **Mouse look, one to one** in third and first person: the camera turns exactly as far as the mouse moves, with no
  stick acceleration or smoothing, and stays where you leave it. Menus are played with the keyboard; there is no
  cursor in the game.
- Typing names for new saves with the keyboard.

### Saves
- Saves live on the port's Xbox hard disk (`hdd\E\UDATA` beside the exe). IndyPort lists them and backs them up.

### Launcher
- A Home page with the game's name, Play and shortcuts over a slowly drifting jungle temple painting; the pages as
  tabs across the top; buttons that glow under the mouse. The motion follows Windows' animation effects setting.
- Mouse, keyboard or controller (LB / RB change pages, Start plays).
- English, Turkish and Russian (follows Windows, or chosen on the Advanced page).
- **Updates**: IndyPort looks for a new release on GitHub when it starts (this can be turned off) and installs it
  with one click. Only the port's own files are replaced: saves, settings, texture packs and your game files stay.

### Screenshots

| Graphics | Controls |
| --- | --- |
| ![Graphics settings](docs/launcher_graphics.png) | ![Controls and key bindings](docs/launcher_controls.png) |

## System requirements
- Windows 10 or 11, 64-bit
- A graphics card with Direct3D 12

## Building

1. Clone this repository with its submodules, and apply `sdk-patches\*.patch` to `sdk`.
2. Put your extracted game files in the `assets` folder: `default.xbe` with the game's folders beside it.
3. Install Visual Studio 2022 with **Desktop development with C++**, **C++ Clang tools for Windows** and
   **C++ CMake tools for Windows** (`build.bat` offers to add the last two).
4. For the Europe release's exe as well, copy its `default.xbe` to `assets_eu`
   (`python tools\xiso_file.py <europe.iso> default.xbe assets_eu\default.xbe`).
5. Run `build.bat`. The first build recompiles the game and takes a while. `IndyET.exe`, `IndyET_EU.exe` (Europe)
   and `IndyPort.exe` are written to `out\build\release`; `release.bat` makes the zip.

## Credits

- [Xbox XBE Recomp](https://github.com/TGP482/XboxXBERecomp) by TGP482, the recompiler and runtime this is built on.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) for the overridable function layout and instruction hooks.
- [Zydis](https://github.com/zyantific/zydis), [toml++](https://github.com/marzer/tomlplusplus),
  [Dear ImGui](https://github.com/ocornut/imgui) and [SDL](https://github.com/libsdl-org/SDL).
- The launcher's jungle temple painting is royalty-free art; the modern button icons are drawn by
  `tools\make_button_icons.ps1` from shapes and text.

## Legal

Indiana Jones is a trademark of Lucasfilm Ltd. This project is not affiliated with or endorsed by Lucasfilm,
LucasArts, Disney or Microsoft. It contains no game code or assets; you need your own copy of the game.
