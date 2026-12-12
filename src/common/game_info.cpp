#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>

#include <toml++/toml.hpp>

#include "../../launcher/lang.h"
#include "app/app.h"
#include "core/input.h"
#include "core/log.h"

namespace game {
void KeyboardPad(int port, input::Pad& pad);  // keyboard.cpp
void PinGuestThreads();                       // cpu.cpp
void StartAutopilot();                        // autopilot.cpp
void StartWatch();                            // watch.cpp
void StartFps();                              // fps.cpp
void FpsOverlay(double fps);                  // fps.cpp
extern bool g_show_fps;                       // fps.cpp
uint32_t g_draw_distance = 100;               // percent of each level's far clip (src/game/hooks.cpp)
uint32_t g_rumble = 100;                      // percent of the game's rumble

// the controller's rumble scaled by the rumble setting
void Rumble(int, uint16_t& left, uint16_t& right) {
    if (g_rumble >= 100) return;
    left = uint16_t(uint32_t(left) * g_rumble / 100);
    right = uint16_t(uint32_t(right) * g_rumble / 100);
}
void AutopilotPad(int port, input::Pad& pad);
void LoadPadMap(const void* table);  // pad_map.cpp
void SavePadMap(void* table);
void LoadKeys(const void* table);  // keyboard.cpp
void SaveKeys(void* table);
void MouseWindow(void* hwnd);
bool MouseMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
void MapPad(int port, input::Pad& pad);
bool HudSpread();  // keyboard.cpp
bool MenuPad(int port, input::Pad& pad);  // menu.cpp
bool MenuMessage(uint32_t msg, uintptr_t wp);
void MenuFonts(void* hwnd);
void MenuDraw();
extern std::string g_translation;  // translation.cpp
std::string Overlay(const std::string& device, const std::string& host);
std::shared_ptr<const app::ReadPatch> ReadPatch(const std::string& device, const std::string& host);

// the settings file's extra keys: the gamepad mapping, and the modern button icons on unless the file says otherwise
void Load(const void* table) {
    // the launcher's language, for the in-game settings menu
    SetLanguage((*static_cast<const toml::table*>(table))["language"].value_or(std::string("auto")));
    LoadPadMap(table);
    LoadKeys(table);
    // a translation of the game's text: "tr" Turkish (translation.cpp)
    g_translation = (*static_cast<const toml::table*>(table))["translation"].value_or(std::string());
    if (g_translation != "tr") g_translation.clear();
    if (!g_translation.empty()) app::Get().language = 1;  // it replaces the English text
    if (!static_cast<const toml::table*>(table)->contains("texture_packs")) app::Get().texture_packs = "modern_buttons";
}

void Save(void* table) {
    SavePadMap(table);
    SaveKeys(table);
}

// F9 turns the frame counter on and off for this run (the launcher's setting is what it starts with)
bool Message(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    if (MenuMessage(msg, wp)) {
        *result = 0;
        return true;
    }
    if (msg == WM_KEYDOWN && wp == VK_F9 && !(lp & (1 << 30))) g_show_fps = !g_show_fps;
    return MouseMessage(hwnd, msg, wp, lp, result);
}

// before the window and boot: guest threads on one core, the autopilot if INDY_AUTOPILOT is set
void Init() {
    PinGuestThreads();
    StartAutopilot();
    StartWatch();
    StartFps();
}

// the controller's buttons as mapped in the settings, the keyboard, then the autopilot's presses on top; a real controller plugging in or out is logged
void Pad(int port, input::Pad& pad) {
    static std::atomic<bool> real[4];
    if (port >= 0 && port < 4 && real[port].exchange(pad.connected) != pad.connected)
        LOGR("input: controller %s on port %d", pad.connected ? "connected" : "disconnected", port + 1);
    MapPad(port, pad);
    AutopilotPad(port, pad);
    // the settings menu (L3 and R3 together) takes the controllers while open; the keyboard then too
    if (!MenuPad(port, pad)) KeyboardPad(port, pad);
}

// the game window is up: raw mouse input, and the settings menu's fonts
void Window(void* hwnd) {
    MouseWindow(hwnd);
    MenuFonts(hwnd);
}

// each frame's ImGui: the frame counter and the settings menu over it
void Ui(double fps) {
    FpsOverlay(fps);
    MenuDraw();
}
}

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Indiana Jones and the Emperor's Tomb",  // window and splash
    .short_title = L"Emperor's Tomb",     // message boxes
#ifdef INDY_EU
    .name = L"IndyET_EU",                 // window classes, crash dumps, handover event
#else
    .name = L"IndyET",                    // window classes, crash dumps, handover event
#endif
    .log = "indyet",                      // log file prefix
    .settings = "settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"The game was not found. Open IndyPort.exe and choose your disc image (.iso) or the folder of the "
               L"extracted game (with default.xbe), or put either in the assets folder beside the game.",
#ifdef INDY_EU
    .images = {{"default.xbe", "IndyET_EU"}},  // the Europe (PAL) release's exe
#else
    .images = {{"default.xbe", "IndyET"}},  // each recompiled xbe and its exe, for title launches
#endif
    .options = {{"show_fps", &game::g_show_fps, nullptr}, {"draw_distance", nullptr, &game::g_draw_distance},
                {"rumble", nullptr, &game::g_rumble}},  // game settings kept in the settings file
    .load = game::Load,                   // reads more from the settings file's toml::table: pad_map
    .save = game::Save,                   // writes more into it: pad_map, keys, mouse
    .init = game::Init,                   // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = game::Window,               // the game window is up: raw mouse input, the menu's fonts
    .message = game::Message,             // window messages first; true takes one
    .ui = game::Ui,                       // ImGui drawing each frame: the frame counter, the settings menu
    .pad = game::Pad,                     // changes a polled pad: keyboard and autopilot drive port 0
    .rumble = game::Rumble,                   // changes a rumble before it is set
#ifdef INDY_EU
    .cache = "Z_EU",  // the Europe release installs its own data (other files, five languages) to Z:
    .languages = true,  // English, French, German, Spanish, Italian: the launcher's game language
#endif
    .hud_spread = game::HudSpread,  // the HUD to the sides only while playing
    // the other release's disc goes to its own exe (IndyET.exe "Europe.iso" starts IndyET_EU.exe on it)
#ifdef INDY_EU
    .handovers = {{"c7a844a47a709312b4d73f838c36c39549800ce9", L"IndyET"}},  // USA
#else
    .handovers = {{"4e93d98cf3a67b4865c61dcaf3833912a698ab5e", L"IndyET_EU"}},  // Europe
#endif
    .overlay = game::Overlay,  // the translation setting: the game's text files and font in the translation
    .read_patch = game::ReadPatch,  // and the font's new letters inside the level archives
};
