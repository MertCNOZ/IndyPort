// IndyPort, the launcher of the PC port of Indiana Jones and the Emperor's Tomb: points the port at the player's own
// copy of the game (a disc image or the extracted files), edits the settings the port reads and starts it.
// Dear ImGui on Win32 and Direct3D 11 (SDL3 only for controller names and display modes), mouse, keyboard or
// controller. No game files are part of it.
//
// Home has the main action and shortcuts. The top navigation opens the settings and maintenance pages.
// It lives beside IndyET.exe; settings.toml (with game_path, the copy chosen here) and the hdd folder (saves) are
// beside the exe. Without a chosen copy the port looks in an "assets" folder beside it or in any folder above.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <d3d11.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wincodec.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <toml++/toml.hpp>

#include "key_icons.h"
#include "lang.h"
#include "update.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr const char* kVersion = "1.3.0";
// the game's exe for each release of the disc: USA, and Europe (PAL), whose code is linked at other addresses
constexpr const wchar_t* kGameExe = L"IndyET.exe";
constexpr const wchar_t* kGameExeEurope = L"IndyET_EU.exe";
enum class GameRelease { Unknown, Usa, Europe };
// the releases' entry points (the xbe header's, retail key), which tell them apart
constexpr uint32_t kEntryUsa = 0x47DE05, kEntryEurope = 0x47E365;
constexpr const char* kTitleId = "4c410007";

// colours: dark leather and the gold of the title
constexpr ImU32 kBg = IM_COL32(20, 17, 15, 255);
constexpr ImU32 kBar = IM_COL32(15, 13, 11, 255);
constexpr ImU32 kLine = IM_COL32(52, 44, 38, 255);
constexpr ImU32 kText = IM_COL32(236, 230, 222, 255);
constexpr ImU32 kDim = IM_COL32(150, 140, 128, 255);
constexpr ImU32 kAccent = IM_COL32(236, 160, 44, 255);
constexpr ImU32 kPlay = IM_COL32(236, 147, 61, 255);
constexpr ImU32 kGood = IM_COL32(130, 200, 110, 255);
constexpr ImU32 kBad = IM_COL32(236, 110, 90, 255);

std::atomic<int> g_wheel_seen{0};  // a wheel turn while a key binding waits (WndProc)
ImFont* g_font = nullptr;        // text
ImFont* g_font_head = nullptr;   // section headings
ImFont* g_font_nav = nullptr;    // sidebar pages
ImFont* g_font_title = nullptr;  // page titles
ImFont* g_font_hero = nullptr;
ImFont* g_font_play = nullptr;

// ---- paths

fs::path ExeDir() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

// the port's own rule when no copy is chosen: an "assets" folder beside the exe or in any folder above it
fs::path FindAssets() {
    std::error_code ec;
    fs::path dir = ExeDir();
    for (int i = 0; i < 6; i++) {
        if (fs::is_directory(dir / "assets", ec)) return dir / "assets";
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), ' ');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L' ');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

void OpenFolder(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p, ec);
    ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// launcher.log beside the exe: what the launcher did, for bug reports
void Log(const char* fmt, ...) {
    static std::mutex m;
    std::lock_guard l(m);
    static FILE* f = _wfopen((ExeDir() / "launcher.log").c_str(), L"w");
    if (!f) return;
    va_list a;
    va_start(a, fmt);
    std::vfprintf(f, fmt, a);
    va_end(a);
    std::fputc('\n', f);
    std::fflush(f);
}

// ---- the game's files

bool IsIso(const fs::path& p) {
    std::wstring ext = p.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
    return ext == L".iso";
}

// an Xbox disc image: the XDVDFS volume descriptor ("MICROSOFT*XBOX*MEDIA" in sector 32) at the start of a game
// partition (xiso), or behind the video partition of a whole disc dump (XGD1, XGD2, XGD3)
bool IsXboxImage(const fs::path& p);

GameRelease ReleaseOfHeader(const uint8_t* h, size_t n) {
    if (n < 0x130 || std::memcmp(h, "XBEH", 4) != 0) return GameRelease::Unknown;
    uint32_t enc;
    std::memcpy(&enc, h + 0x128, 4);
    uint32_t entry = enc ^ 0xA8FC57ABu;  // the retail key
    return entry == kEntryUsa ? GameRelease::Usa : entry == kEntryEurope ? GameRelease::Europe : GameRelease::Unknown;
}

// the release of an extracted game: its default.xbe's header
GameRelease ReleaseOfFolder(const fs::path& dir) {
    uint8_t h[0x200] = {};
    FILE* f = _wfopen((dir / "default.xbe").c_str(), L"rb");
    if (!f) return GameRelease::Unknown;
    size_t n = std::fread(h, 1, sizeof(h), f);
    std::fclose(f);
    return ReleaseOfHeader(h, n);
}

// the release of a disc image: default.xbe found in the root directory of its XDVDFS volume (a binary tree of
// entries: left, right in 4 byte units, sector, size, attributes, name length, name)
GameRelease ReleaseOfIso(const fs::path& p) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return GameRelease::Unknown;
    const int64_t partitions[] = {0, 0x18300000, 0xFD90000, 0x2080000};
    GameRelease r = GameRelease::Unknown;
    for (int64_t at : partitions) {
        uint8_t vd[28] = {};
        if (_fseeki64(f, at + 0x10000, SEEK_SET) != 0 || std::fread(vd, 1, sizeof(vd), f) != sizeof(vd) ||
            std::memcmp(vd, "MICROSOFT*XBOX*MEDIA", 20) != 0)
            continue;
        uint32_t root_sector, root_size;
        std::memcpy(&root_sector, vd + 20, 4);
        std::memcpy(&root_size, vd + 24, 4);
        if (root_size == 0 || root_size > (1u << 20)) break;
        std::vector<uint8_t> table(root_size);
        if (_fseeki64(f, at + int64_t(root_sector) * 2048, SEEK_SET) != 0 ||
            std::fread(table.data(), 1, table.size(), f) != table.size())
            break;
        std::vector<size_t> stack{0};
        std::vector<bool> seen(table.size() / 4 + 1);
        while (!stack.empty()) {
            size_t pos = stack.back();
            stack.pop_back();
            if (pos + 14 > table.size() || seen[pos / 4]) continue;
            seen[pos / 4] = true;
            uint16_t left, right;
            uint32_t sector, size;
            std::memcpy(&left, &table[pos], 2);
            std::memcpy(&right, &table[pos + 2], 2);
            std::memcpy(&sector, &table[pos + 4], 4);
            std::memcpy(&size, &table[pos + 8], 4);
            uint8_t len = table[pos + 13];
            if (left == 0xFFFF || pos + 14 + len > table.size()) continue;
            std::string name(reinterpret_cast<const char*>(&table[pos + 14]), len);
            if (_stricmp(name.c_str(), "default.xbe") == 0) {
                uint8_t h[0x200] = {};
                size_t n = 0;
                if (_fseeki64(f, at + int64_t(sector) * 2048, SEEK_SET) == 0) n = std::fread(h, 1, sizeof(h), f);
                r = ReleaseOfHeader(h, n);
                break;
            }
            if (left) stack.push_back(size_t(left) * 4);
            if (right) stack.push_back(size_t(right) * 4);
        }
        break;
    }
    std::fclose(f);
    return r;
}

bool IsXboxImage(const fs::path& p) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return false;
    const int64_t partitions[] = {0, 0x18300000, 0xFD90000, 0x2080000};
    bool found = false;
    for (int64_t at : partitions) {
        char magic[20] = {};
        if (_fseeki64(f, at + 0x10000, SEEK_SET) == 0 && std::fread(magic, 1, 20, f) == 20 &&
            std::memcmp(magic, "MICROSOFT*XBOX*MEDIA", 20) == 0) {
            found = true;
            break;
        }
    }
    std::fclose(f);
    return found;
}

struct GameFiles {
    enum State { None, Ready, Problem } state = None;
    std::string what;    // "Disc image: name.iso", "Extracted files", or what is wrong
    std::string where;   // the folder or file, for the page
    bool chosen = false; // from game_path, not the assets folder
    GameRelease release = GameRelease::Unknown;
};

// the exe that runs this release of the game
const wchar_t* GameExeFor(GameRelease r) { return r == GameRelease::Europe ? kGameExeEurope : kGameExe; }

GameFiles CheckFolder(const fs::path& dir) {
    GameFiles g;
    std::error_code ec;
    g.where = Utf8(dir.wstring());
    if (fs::exists(dir / "default.xbe", ec)) {
        g.state = GameFiles::Ready;
        g.what = T("Extracted game files");
        g.release = ReleaseOfFolder(dir);
        return g;
    }
    std::vector<fs::path> isos;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (IsIso(e.path()) && e.is_regular_file(ec)) isos.push_back(e.path());
    std::sort(isos.begin(), isos.end());
    for (auto& iso : isos)
        if (IsXboxImage(iso)) {
            g.state = GameFiles::Ready;
            g.what = T("Disc image: ") + Utf8(iso.filename().wstring());
            g.release = ReleaseOfIso(iso);
            return g;
        }
    g.state = GameFiles::Problem;
    g.what = isos.empty() ? T("This folder has no default.xbe and no disc image (.iso).")
                          : T("The disc images in this folder are not Xbox discs.");
    return g;
}

GameFiles CheckGame(const std::string& game_path) {
    GameFiles g;
    std::error_code ec;
    if (!game_path.empty()) {
        fs::path p(Wide(game_path));
        if (fs::is_directory(p, ec)) {
            g = CheckFolder(p);
        } else if (fs::is_regular_file(p, ec)) {
            g.where = game_path;
            bool ok = IsXboxImage(p);
            g.state = ok ? GameFiles::Ready : GameFiles::Problem;
            g.what = ok ? T("Disc image: ") + Utf8(p.filename().wstring()) : std::string(T("This file is not an Xbox disc image."));
            if (ok) g.release = ReleaseOfIso(p);
        } else {
            g.where = game_path;
            g.state = GameFiles::Problem;
            g.what = T("Not found. Was it moved, or is the drive unplugged?");
        }
        g.chosen = true;
        if (g.state == GameFiles::Ready && g.release == GameRelease::Europe && !fs::exists(ExeDir() / kGameExeEurope)) {
            g.state = GameFiles::Problem;
            g.what = T("This is the Europe (PAL) release; this copy of the port has no IndyET_EU.exe for it.");
        }
        return g;
    }
    if (fs::path a = FindAssets(); !a.empty()) {
        GameFiles in = CheckFolder(a);
        if (in.state == GameFiles::Ready) return in;
    }
    g.what = T("No game chosen yet.");
    return g;
}

// the Windows dialogs that choose the game
std::wstring PickIso(HWND owner) {
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Xbox disc image (*.iso)\0*.iso\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Choose the disc image of your copy of the game";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) ? file : L"";
}

std::wstring PickFolder(HWND owner) {
    std::wstring out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"Choose the folder of the extracted game (the one with default.xbe)");
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                out = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return out;
}

// ---- settings.toml beside the game

// the gamepad mapping: for each button of the Xbox controller the game reads, the button of a modern controller
// that presses it (the order of src/common/pad_map.cpp)
constexpr std::array<int, 16> kDefaultPadMap = {0, 1, 2, 3, 5, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
// the game's buttons with what they do in its first controller layout (Options, Controls, Configuration 1)
const char* kGameButtons[16] = {"A: Attack 2",          "B: Jump / swim",        "X: Attack 1",
                                "Y: Action",            "Black: Draw / pack",    "White: Reload",
                                "LT: First person",     "RT: Guard mode",        "Up: Open / draw item",
                                "Down: Close / pack item", "Left: Previous item", "Right: Next item",
                                "Start: Pause",         "Back: Back",            "Left stick click",
                                "Right stick click"};
// keyboard and mouse bindings (src/common/keyboard.cpp): the 16 buttons, then the left and right stick directions;
// a Windows virtual key, 0x100 / 0x101 the wheel, 0 none
constexpr int kKeyActions = 24;
constexpr int kWheelUp = 0x100, kWheelDown = 0x101;
using KeyBindings = std::array<std::array<int, 2>, kKeyActions>;
constexpr KeyBindings kDefaultKeys = {{{VK_LBUTTON, VK_RETURN},  {VK_SPACE, VK_BACK}, {'F', 0},        {'E', 0},
                                      {VK_TAB, 0},              {'R', 0},            {VK_LMENU, 0},   {VK_RBUTTON, 0},
                                      {VK_UP, '1'},             {VK_DOWN, '2'},      {VK_LEFT, kWheelUp}, {VK_RIGHT, kWheelDown},
                                      {VK_ESCAPE, VK_RETURN},   {VK_BACK, 0},        {'Z', 0},        {VK_MBUTTON, 0},
                                      {'W', 0},                 {'S', 0},            {'A', 0},        {'D', 0},
                                      {'I', 0},                 {'K', 0},            {'J', 0},        {'L', 0}}};
const char* kStickActions[8] = {"Move forward", "Move back", "Move left", "Move right",
                                "Camera up",    "Camera down", "Camera left", "Camera right"};
const char* kControllerButtons[16] = {"A",       "B",          "X",          "Y",
                                      "LB",      "RB",         "LT",         "RT",
                                      "D-pad up", "D-pad down", "D-pad left", "D-pad right",
                                      "Menu",    "View",       "LS (click)", "RS (click)"};

struct Settings {
    int display_mode = 1;  // fullscreen, borderless, windowed
    int width = 0, height = 0;
    int render_percent = 100;
    int fps_cap = 60;
    bool vsync = true;
    int aniso = 16;
    int sharpen = 40;
    int draw_distance = 100;
    int aspect = 0;  // 0 widescreen (wider view), 1 4:3, 2 stretched
    int hud_position = 0;  // widescreen HUD: 0 the 4:3 middle, 1 16:9, 2 the screen's edges
    bool full_width = true;
    int fov = 100;
    bool fxaa = false;
    bool seam_fill = true;
    int game_language = 1;  // the console's language (XC_LANGUAGE) the game follows: 1 English, 3 German, 4 French, 5 Spanish, 6 Italian
    std::string translation;  // a translation of the game's text over English: "" none, "tr" Turkish
    int rumble = 100;
    bool custom_textures = true;
    bool dump_textures = false;
    int dump_format = 0;
    bool show_fps = false;
    bool ui_upscale = true;
    bool video_filter = true;
    int audio_output = 0;  // 0 follows the output device, 1 stereo, 2 5.1
    std::string game_path;
    std::string texture_packs = "modern_buttons";  // built-in packs; modern_buttons: the modern Xbox icons
    std::array<int, 16> pad_map = kDefaultPadMap;
    KeyBindings keys = kDefaultKeys;
    bool mouse_look = true;
    int mouse_sensitivity = 50;
    bool mouse_invert_y = false;  // game button -> controller button, -1 none (pad_map.cpp)
    std::string language = "auto";  // launcher language: auto (Windows), en, tr, ru
    bool close_on_play = false;     // close the launcher once the game starts, rather than minimize it
    bool update_check = true;       // look for a new release when the launcher starts
    bool operator==(const Settings&) const = default;
};

const char* kModes[] = {"fullscreen", "borderless", "windowed"};

fs::path SettingsFile() { return ExeDir() / "settings.toml"; }

Settings LoadSettings() {
    Settings s;
    try {
        toml::table t = toml::parse_file(SettingsFile().string());
        std::string mode = t["display_mode"].value_or(std::string("borderless"));
        for (int i = 0; i < 3; i++)
            if (mode == kModes[i]) s.display_mode = i;
        s.width = int(t["width"].value_or(int64_t(0)));
        s.height = int(t["height"].value_or(int64_t(0)));
        s.render_percent = int(t["render_percent"].value_or(int64_t(100)));
        s.fps_cap = int(t["fps_cap"].value_or(int64_t(60)));
        s.vsync = t["vsync"].value_or(true);
        s.aniso = int(t["anisotropic_filtering"].value_or(int64_t(16)));
        s.sharpen = std::clamp(int(t["sharpen"].value_or(int64_t(40))), 0, 100);
        s.draw_distance = std::clamp(int(t["draw_distance"].value_or(int64_t(100))), 25, 1000);
        s.aspect = std::clamp(int(t["aspect"].value_or(int64_t(0))), 0, 2);
        s.hud_position = std::clamp(int(t["hud_position"].value_or(int64_t(0))), 0, 2);
        s.full_width = t["full_width"].value_or(true);
        s.fov = std::clamp(int(t["fov"].value_or(int64_t(100))), 70, 120);
        s.fxaa = t["fxaa"].value_or(false);
        s.seam_fill = t["seam_fill"].value_or(true);
        s.game_language = int(t["game_language"].value_or(int64_t(1)));
        s.translation = t["translation"].value_or(std::string());
        if (s.translation != "tr") s.translation.clear();
        s.rumble = std::clamp(int(t["rumble"].value_or(int64_t(100))), 0, 100);
        s.custom_textures = t["custom_textures"].value_or(true);
        s.dump_textures = t["dump_textures"].value_or(false);
        s.dump_format = int(t["texture_dump_format"].value_or(int64_t(0)));
        s.show_fps = t["show_fps"].value_or(false);
        s.ui_upscale = t["ui_upscale"].value_or(true);
        s.video_filter = t["video_filter"].value_or(true);
        s.audio_output = std::clamp(int(t["audio_output"].value_or(int64_t(0))), 0, 2);
        s.game_path = t["game_path"].value_or(std::string());
        s.texture_packs = t["texture_packs"].value_or(s.texture_packs);
        s.language = t["language"].value_or(s.language);
        s.close_on_play = t["close_on_play"].value_or(s.close_on_play);
        s.update_check = t["update_check"].value_or(s.update_check);
        if (const toml::array* a = t["keys"].as_array(); a && a->size() == kKeyActions) {
            KeyBindings k{};
            bool ok = true;
            for (size_t i = 0; i < kKeyActions && ok; i++) {
                const toml::array* pair = (*a)[i].as_array();
                ok = pair && pair->size() == 2;
                for (size_t j = 0; ok && j < 2; j++) {
                    k[i][j] = int((*pair)[j].value_or(int64_t(-1)));
                    ok = k[i][j] >= 0 && k[i][j] <= kWheelDown;
                }
            }
            if (ok) s.keys = k;
        }
        // keys_version 2: Enter presses Start too (the title screen), added to a file from before when Start's
        // second slot is free
        if (!t.contains("keys_version") && !s.keys[12][1] && s.keys[12][0] != VK_RETURN) s.keys[12][1] = VK_RETURN;
        s.mouse_look = t["mouse_look"].value_or(true);
        s.mouse_sensitivity = std::clamp(int(t["mouse_sensitivity"].value_or(int64_t(50))), 1, 100);
        s.mouse_invert_y = t["mouse_invert_y"].value_or(false);
        if (const toml::array* a = t["pad_map"].as_array(); a && a->size() == 16) {
            std::array<int, 16> m{};
            bool ok = true;
            for (size_t i = 0; i < 16; i++) {
                m[i] = int((*a)[i].value_or(int64_t(-2)));
                ok &= m[i] >= -1 && m[i] <= 15;
            }
            if (ok) s.pad_map = m;
        }
    } catch (...) {
    }
    return s;
}

// the keys the launcher owns are replaced, any other key in the file is kept
void SaveSettings(const Settings& s) {
    toml::table t;
    try {
        t = toml::parse_file(SettingsFile().string());
    } catch (...) {
    }
    t.insert_or_assign("display_mode", kModes[s.display_mode]);
    t.insert_or_assign("width", int64_t(s.width));
    t.insert_or_assign("height", int64_t(s.height));
    t.insert_or_assign("render_percent", int64_t(s.render_percent));
    t.insert_or_assign("fps_cap", int64_t(s.fps_cap));
    t.insert_or_assign("vsync", s.vsync);
    t.insert_or_assign("anisotropic_filtering", int64_t(s.aniso));
    t.insert_or_assign("sharpen", int64_t(s.sharpen));
    t.insert_or_assign("draw_distance", int64_t(s.draw_distance));
    t.insert_or_assign("aspect", int64_t(s.aspect));
    t.insert_or_assign("hud_position", int64_t(s.hud_position));
    t.insert_or_assign("full_width", s.full_width);
    t.insert_or_assign("fov", int64_t(s.fov));
    t.insert_or_assign("fxaa", s.fxaa);
    t.insert_or_assign("seam_fill", s.seam_fill);
    t.insert_or_assign("game_language", int64_t(s.game_language));
    t.insert_or_assign("translation", s.translation);
    t.insert_or_assign("rumble", int64_t(s.rumble));
    t.insert_or_assign("custom_textures", s.custom_textures);
    t.insert_or_assign("dump_textures", s.dump_textures);
    t.insert_or_assign("texture_dump_format", int64_t(s.dump_format));
    t.insert_or_assign("show_fps", s.show_fps);
    t.insert_or_assign("ui_upscale", s.ui_upscale);
    t.insert_or_assign("video_filter", s.video_filter);
    t.insert_or_assign("audio_output", int64_t(s.audio_output));
    t.insert_or_assign("game_path", s.game_path);
    t.insert_or_assign("texture_packs", s.texture_packs);
    t.insert_or_assign("language", s.language);
    t.insert_or_assign("close_on_play", s.close_on_play);
    t.insert_or_assign("update_check", s.update_check);
    toml::array map;
    for (int v : s.pad_map) map.push_back(int64_t(v));
    t.insert_or_assign("pad_map", std::move(map));
    toml::array keys;
    for (const auto& pair : s.keys) keys.push_back(toml::array{int64_t(pair[0]), int64_t(pair[1])});
    t.insert_or_assign("keys", std::move(keys));
    t.insert_or_assign("keys_version", int64_t(2));
    t.insert_or_assign("mouse_look", s.mouse_look);
    t.insert_or_assign("mouse_sensitivity", int64_t(s.mouse_sensitivity));
    t.insert_or_assign("mouse_invert_y", s.mouse_invert_y);
    std::ofstream out(SettingsFile());
    out << t << "\n";
}

// the keyboard icon pack follows the bindings: drawn again when they or the choice of icons change (key_icons.cpp)
void UpdateKeyIcons(const Settings& s) {
    if (s.texture_packs.find("keyboard_icons") == std::string::npos) return;
    if (!MakeKeyIcons(ExeDir() / "textures" / "packs" / "keyboard_icons", s.keys, s.mouse_look))
        Log("icons: could not draw the keyboard icons");
}

// ---- saves

struct Save {
    std::string name, folder, when;
};

fs::path SavesDir() { return ExeDir() / "hdd" / "E" / "UDATA" / kTitleId; }

std::vector<Save> ListSaves() {
    std::vector<Save> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(SavesDir(), ec)) {
        if (!e.is_directory()) continue;
        Save s;
        s.folder = Utf8(e.path().filename().wstring());
        s.name = s.folder;
        // SaveMeta.xbx: UTF-16 "Name=..."
        std::ifstream f(e.path() / "SaveMeta.xbx", std::ios::binary);
        std::string raw((std::istreambuf_iterator<char>(f)), {});
        std::wstring w;
        for (size_t i = 0; i + 1 < raw.size(); i += 2) w += wchar_t(uint8_t(raw[i]) | uint8_t(raw[i + 1]) << 8);
        if (size_t at = w.find(L"Name="); at != std::wstring::npos) {
            std::wstring n = w.substr(at + 5);
            n = n.substr(0, n.find_first_of(L"\r\n"));
            if (!n.empty()) s.name = Utf8(n);
        }
        auto t = fs::last_write_time(e.path(), ec);
        auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
        std::time_t tt = std::chrono::system_clock::to_time_t(sys);
        char buf[32];
        std::tm tm{};
        localtime_s(&tm, &tt);
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
        s.when = buf;
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const Save& a, const Save& b) { return a.when > b.when; });
    return out;
}

std::string BackUpSaves() {
    std::error_code ec;
    char stamp[32];
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tm);
    fs::path dst = ExeDir() / "save backups" / stamp;
    fs::create_directories(dst, ec);
    fs::copy(SavesDir(), dst, fs::copy_options::recursive, ec);
    return ec ? T("Backup failed: ") + ec.message() : T("Saved to save backups\\") + std::string(stamp);
}

// ---- running the game

std::atomic<bool> g_game_running{false};

// an IndyET.exe already running (started by hand, or a relaunch the launcher did not see)
bool GameAlreadyRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{sizeof(e)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &e); ok && !found; ok = Process32NextW(snap, &e))
        found = _wcsicmp(e.szExeFile, kGameExe) == 0 || _wcsicmp(e.szExeFile, kGameExeEurope) == 0;
    CloseHandle(snap);
    return found;
}

// The game runs in a job: it restarts itself as a new process when it launches an Xbox image (the old one exits once
// the new one shows its first frames), and the game code compiler runs as child processes. The game has ended only
// when the job has no process left.
void Play(HWND window, bool close_launcher, GameRelease release) {
    if (g_game_running || GameAlreadyRunning()) {
        Log("play: the game is already running");
        return;
    }
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT assoc{job, port};
    SetInformationJobObject(job, JobObjectAssociateCompletionPortInformation, &assoc, sizeof(assoc));

    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    fs::path exe = ExeDir() / GameExeFor(release);
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, ExeDir().c_str(),
                        &si, &pi)) {
        Log("play: cannot start %s (error %lu)", Utf8(exe.wstring()).c_str(), GetLastError());
        CloseHandle(job);
        CloseHandle(port);
        return;
    }
    if (!AssignProcessToJobObject(job, pi.hProcess)) Log("play: no job for the game (error %lu)", GetLastError());
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Log("play: started the game, process %lu", pi.dwProcessId);
    g_game_running = true;
    if (close_launcher) {
        // the game does not need the launcher: closing the job's handle does not end its processes
        CloseHandle(job);
        CloseHandle(port);
        PostMessageW(window, WM_CLOSE, 0, 0);
        return;
    }
    ShowWindow(window, SW_MINIMIZE);
    std::thread([job, port, window] {
        DWORD msg;
        ULONG_PTR key;
        LPOVERLAPPED data;
        while (GetQueuedCompletionStatus(port, &msg, &key, &data, INFINITE)) {
            if (msg == JOB_OBJECT_MSG_NEW_PROCESS) Log("play: process %lu started", DWORD(uintptr_t(data)));
            if (msg == JOB_OBJECT_MSG_EXIT_PROCESS || msg == JOB_OBJECT_MSG_ABNORMAL_EXIT_PROCESS)
                Log("play: process %lu exited", DWORD(uintptr_t(data)));
            if (msg == JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO) break;
        }
        Log("play: the game has ended");
        CloseHandle(job);
        CloseHandle(port);
        g_game_running = false;
        ShowWindow(window, SW_RESTORE);
        SetForegroundWindow(window);
    }).detach();
}

// ---- the banner: the jpg in the resources, decoded with WIC into a Direct3D 11 texture

ID3D11Device* g_dev = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
UINT g_resize_w = 0, g_resize_h = 0;
RECT g_caption{};

struct Image {
    ID3D11ShaderResourceView* srv = nullptr;
    int w = 0, h = 0;
};
Image g_banner;

Image LoadResourceImage(int id) {
    Image img;
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));  // RT_RCDATA
    if (!res) return img;
    HGLOBAL mem = LoadResource(nullptr, res);
    auto* bytes = static_cast<const BYTE*>(LockResource(mem));
    IStream* stream = SHCreateMemStream(bytes, SizeofResource(nullptr, res));
    IWICImagingFactory* wic = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    if (stream && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        std::vector<uint8_t> px(size_t(w) * h * 4);
        if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, UINT(px.size()), px.data()))) {
            D3D11_TEXTURE2D_DESC td{w, h, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE,
                                    D3D11_BIND_SHADER_RESOURCE};
            D3D11_SUBRESOURCE_DATA init{px.data(), w * 4};
            ID3D11Texture2D* tex = nullptr;
            if (SUCCEEDED(g_dev->CreateTexture2D(&td, &init, &tex))) {
                g_dev->CreateShaderResourceView(tex, nullptr, &img.srv);
                tex->Release();
                img.w = int(w);
                img.h = int(h);
            }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (wic) wic->Release();
    if (stream) stream->Release();
    return img;
}

// ---- widgets

// a settings row: the label on the left, the control in a column at the same place on each row, the description
// in dim text below
float g_col = 0;  // the controls' column, from the page's left

void Row(const char* label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T(label));
    ImGui::SameLine(g_col);
}

void Desc(const char* text) {
    if (!text) return;
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - ImGui::GetFontSize());
    ImGui::TextUnformatted(T(text));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.35f));
}

bool Check(const char* id, bool* v) {
    float s = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(id, ImVec2(s, s));
    if (pressed) *v = !*v;
    ImDrawList* d = ImGui::GetWindowDrawList();
    bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    float in = s * 0.12f;
    d->AddRect(ImVec2(p.x + in, p.y + in), ImVec2(p.x + s - in, p.y + s - in), hot ? kAccent : kDim, 3, 0, 1.5f);
    if (*v) {
        d->AddRectFilled(ImVec2(p.x + in, p.y + in), ImVec2(p.x + s - in, p.y + s - in), kPlay, 3);
        ImVec2 a(p.x + s * 0.28f, p.y + s * 0.52f), b(p.x + s * 0.44f, p.y + s * 0.68f), c(p.x + s * 0.73f, p.y + s * 0.32f);
        d->AddLine(a, b, kText, 2.2f);
        d->AddLine(b, c, kText, 2.2f);
    }
    return pressed;
}

float ControlWidth() { return ImGui::GetFontSize() * 14; }

bool Combo(const char* id, int* current, const std::vector<std::string>& items, float width = 0) {
    ImGui::SetNextItemWidth(width > 0 ? width : ControlWidth());
    bool changed = false;
    const char* preview = *current >= 0 && *current < int(items.size()) ? T(items[size_t(*current)].c_str()) : "";
    if (ImGui::BeginCombo(id, preview)) {
        for (int i = 0; i < int(items.size()); i++) {
            bool sel = i == *current;
            if (ImGui::Selectable(T(items[size_t(i)].c_str()), sel)) {
                *current = i;
                changed = true;
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool Slider(const char* id, int* v, int lo, int hi, int step, const char* fmt, float width = 0) {
    ImGui::SetNextItemWidth(width > 0 ? width : ControlWidth());
    int s = *v / step;
    char buf[32];
    std::snprintf(buf, sizeof(buf), fmt, *v);
    std::string shown;  // the slider's format: its % doubled
    for (const char* c = buf; *c; c++) shown += *c == '%' ? "%%" : std::string(1, *c);
    std::snprintf(buf, sizeof(buf), "%s", shown.c_str());
    bool changed = ImGui::SliderInt(id, &s, lo / step, hi / step, buf);
    if (changed) *v = s * step;
    return changed;
}

bool Button(const char* label, float width = 0);

void Heading(const char* text) {
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.5f));
    ImGui::PushFont(g_font_head);
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::TextUnformatted(T(text));
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x - ImGui::GetFontSize();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y), ImVec2(p.x + w, p.y), kLine, 1.5f);
    ImGui::Dummy(ImVec2(w, ImGui::GetFontSize() * 0.4f));
}

void PageTitle(const char* title, const char* sub) {
    ImGui::PushFont(g_font_title);
    ImGui::TextUnformatted(T(title));
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextUnformatted(T(sub));
    ImGui::PopStyleColor();
}

// ---- pages

enum class Page { Home, Graphics, Game, Controls, Saves, Advanced, About, Count };
const char* kPageNames[] = {"HOME", "GRAPHICS", "GAME", "CONTROLS", "SAVES", "ADVANCED", "ABOUT"};

struct Ui {
    Page page = Page::Home;
    int shown = -1;  // the page drawn last frame: a new one puts the controller's focus on its first control
    Settings s = LoadSettings();
    Settings saved = s;
    GameFiles game = CheckGame(s.game_path);
    std::vector<std::pair<int, int>> modes;  // display modes, desktop first as 0x0
    std::vector<Save> saves = ListSaves();
    std::string message;
    double message_until = 0;
    HWND window = nullptr;
    int capture = -1;  // the key binding slot waiting for a key (action * 2 + slot)
    std::array<bool, 256> capture_held{};
};

void Note(Ui& ui, std::string m) {
    ui.message = std::move(m);
    ui.message_until = ImGui::GetTime() + 4;
}

void LoadModes(Ui& ui) {
    ui.modes.clear();
    ui.modes.push_back({0, 0});
    int n = 0;
    SDL_DisplayMode** list = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &n);
    for (int i = 0; list && i < n; i++) {
        std::pair<int, int> m{list[i]->w, list[i]->h};
        if (m.first >= 640 && std::find(ui.modes.begin(), ui.modes.end(), m) == ui.modes.end()) ui.modes.push_back(m);
    }
    SDL_free(list);
}

void ChooseGame(Ui& ui, const std::wstring& path) {
    if (path.empty()) return;
    ui.s.game_path = Utf8(path);
    ui.game = CheckGame(ui.s.game_path);
    Log("game: chose %s: %s", ui.s.game_path.c_str(), ui.game.what.c_str());
    Note(ui, ui.game.state == GameFiles::Ready ? "The game is ready." : ui.game.what);
}

// the shared controls, on Home and on their pages
void DisplayModeControl(Ui& ui, float w = 0) { Combo("##mode", &ui.s.display_mode, {"Fullscreen", "Borderless", "Windowed"}, w); }

void ResolutionControl(Ui& ui, float w = 0) {
    std::vector<std::string> names;
    int cur = 0;
    for (size_t i = 0; i < ui.modes.size(); i++) {
        auto [mw, mh] = ui.modes[i];
        names.push_back(mw ? std::to_string(mw) + " x " + std::to_string(mh) : "Desktop");
        if (mw == ui.s.width && mh == ui.s.height) cur = int(i);
    }
    if (Combo("##res", &cur, names, w)) {
        ui.s.width = ui.modes[size_t(cur)].first;
        ui.s.height = ui.modes[size_t(cur)].second;
    }
}

void FpsControl(Ui& ui, float w = 0) {
    const int caps[] = {30, 60, 1, 120, 144, 165, 240, 0};
    std::vector<std::string> names = {"30", "60", "Monitor refresh rate", "120", "144", "165", "240", "Unlimited"};
    int cur = 1;
    for (int i = 0; i < 8; i++)
        if (caps[i] == ui.s.fps_cap) cur = i;
    if (Combo("##fps", &cur, names, w)) ui.s.fps_cap = caps[cur];
}

void AspectControl(Ui& ui, float w = 0) {
    Combo("##aspect", &ui.s.aspect, {"16:9", "4:3", "Stretched"}, w);
}

void ScaleControl(Ui& ui, float w = 0) { Slider("##scale", &ui.s.render_percent, 50, 200, 10, "%d%%", w); }

void PageGraphics(Ui& ui) {
    Settings& s = ui.s;
    PageTitle("GRAPHICS", "How the game appears on your screen.");
    Heading("WINDOW");
    Row("Display mode");
    DisplayModeControl(ui);
    Desc("Fullscreen changes the monitor's mode; Borderless fills the screen with a window; Windowed opens a window "
         "of the chosen resolution.");
    Row("Resolution");
    ResolutionControl(ui);
    Desc("The size of the game's picture. Desktop uses your monitor's current resolution.");
    Row("Aspect ratio");
    AspectControl(ui);
    Desc("16:9 shows a wider view of the game with the menus and HUD kept in proportion (on a wider monitor, such as "
         "21:9, it follows the monitor). 4:3 is the Xbox picture with bars at the sides; Stretched pulls the 4:3 "
         "picture wide.");
    if (s.aspect == 0) {
        Row("Full width detail");
        Check("##fullw", &s.full_width);
        Desc("Draws the game as wide as the screen, so 100% render scale is the screen's full resolution. Off draws it "
             "4:3 and widens it: a little softer, a little faster.");
        Row("HUD position");
        Combo("##hudpos", &s.hud_position, {"Middle (4:3)", "16:9", "Screen edges"});
        Desc("Where the gauges in the HUD's top corners go while you play: in the 4:3 middle as on the Xbox, out to a "
             "16:9 area (for 21:9 and wider monitors), or out to the screen's edges. The item wheel, tips, menus and "
             "subtitles stay in the middle.");
    }
    Row("VSync");
    Check("##vsync", &s.vsync);
    Desc("Waits for the monitor's refresh: no tearing. Off gives the lowest latency.");

    Heading("RENDERING");
    Row("Render scale");
    ScaleControl(ui);
    Desc("Draws the game at this share of the resolution: above 100% is supersampling (sharper, slower), below is "
         "faster.");
    Row("Frame rate limit");
    FpsControl(ui);
    Desc("The Xbox ran the game at 30 frames a second. The game keeps its speed at any frame rate.");
    Row("Anisotropic filtering");
    {
        const int levels[] = {0, 2, 4, 8, 16};
        std::vector<std::string> names = {"Game default", "2x", "4x", "8x", "16x"};
        int cur = 0;
        for (int i = 0; i < 5; i++)
            if (levels[i] == s.aniso) cur = i;
        if (Combo("##aniso", &cur, names)) s.aniso = levels[cur];
    }
    Desc("Sharper floors and walls seen at an angle, at little cost on most graphics cards. 16x is best.");
    Row("Draw distance");
    {
        const int values[] = {100, 150, 200, 300, 400};
        std::vector<std::string> names = {"Original (100%)", "150%", "200%", "300%", "400%"};
        int cur = 0;
        for (int i = 0; i < 5; i++)
            if (values[i] == s.draw_distance) cur = i;
        if (Combo("##dd", &cur, names)) s.draw_distance = values[cur];
    }
    Desc("How far each level draws. The game cuts the view off at each level's own distance (Ceylon: 5555 units); "
         "longer distances show more of large outdoor areas at a small cost. Applied when a level loads.");
    Row("Field of view");
    Slider("##fov", &s.fov, 70, 120, 5, "%d%%");
    Desc("How wide the camera sees, as a share of the game's own view (100%). Wider shows more around Indy.");
    Row("Anti-aliasing (FXAA)");
    Check("##fxaa", &s.fxaa);
    Desc("Smooths jagged edges at almost no cost. It softens textures a little; sharpening makes up for it.");
    Row("Fill seams");
    Check("##seams", &s.seam_fill);
    Desc("Fills the hairline cracks between the level's surfaces that show at high resolutions as pale dots along "
         "the edges of stones and boxes.");
    Row("Sharpening");
    Slider("##sharpen", &s.sharpen, 0, 100, 5, "%d%%");
    Desc("Contrast adaptive sharpening of the final picture: the game's low resolution textures look crisper, "
         "without halos on edges. 0% turns it off.");

    Heading("TEXT AND HUD");
    Row("Sharp text and HUD");
    Check("##uiup", &s.ui_upscale);
    Desc("The game's fonts, menus, HUD and icons are made at up to four times their size when the game starts using "
         "them, with smooth outlines for text, so they stay sharp at high resolutions. Made on your PC from your copy "
         "of the game.");

    Row("Sharper movies");
    Check("##vidf", &s.video_filter);
    Desc("The game's videos are 640 x 480. This scales them up with a sharper filter than the usual blur.");

    Heading("OVERLAY");
    Row("Show FPS counter");
    Check("##showfps", &s.show_fps);
    Desc("The game's frames per second and frame time in the top left corner. F9 in the game turns it on and off.");

    Heading("TEXTURES");
    Row("Load custom textures");
    Check("##custom", &s.custom_textures);
    Desc("Images in the textures\\replacement folder replace the game's textures.");
    Row("Texture packs");
    if (Button("Open the textures folder")) OpenFolder(ExeDir() / "textures" / "replacement");
    Desc(nullptr);
    Row("Dump textures");
    Check("##dump", &s.dump_textures);
    Desc("Saves every texture the game uses into textures\\dumps, for making texture packs.");
    Row("Dump format");
    Combo("##dumpfmt", &s.dump_format, {"PNG", "DDS"});
    Desc("PNG to edit; DDS keeps the original compression and mipmaps.");
}

void PageGame(Ui& ui) {
    PageTitle("GAME", "Your copy of the game and where the port keeps its files.");
    Heading("GAME FILES");
    Row("Your game");
    {
        std::string shown = ui.game.where.empty() ? std::string(T("Nothing chosen")) : ui.game.where;
        float w = ImGui::GetContentRegionAvail().x - ImGui::GetFontSize();
        ImGui::SetNextItemWidth(w);
        ImGui::BeginDisabled();
        ImGui::InputText("##where", shown.data(), shown.size() + 1, ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
    }
    ImGui::SetCursorPosX(g_col);
    ImU32 colour = ui.game.state == GameFiles::Ready ? kGood : ui.game.state == GameFiles::Problem ? kBad : kDim;
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextUnformatted(ui.game.what.c_str());
    ImGui::PopStyleColor();
    ImGui::SetCursorPosX(g_col);
    float bw = ImGui::GetFontSize() * 10;
    if (Button("Disc image (.iso)...", bw)) ChooseGame(ui, PickIso(ui.window));
    ImGui::SameLine();
    if (Button("Extracted folder...", bw)) ChooseGame(ui, PickFolder(ui.window));
    ImGui::SameLine();
    ImGui::BeginDisabled(ui.game.where.empty());
    if (Button("Open", bw * 0.6f)) {
        fs::path p(Wide(ui.game.where));
        std::error_code ec;
        OpenFolder(fs::is_directory(p, ec) ? p : p.parent_path());
    }
    ImGui::EndDisabled();
    Desc(nullptr);
    Desc("Indiana Jones and the Emperor's Tomb for the original Xbox (USA or Europe), from your own disc: a disc image (.iso; a "
         "whole disc dump or an xiso), or the extracted files (the folder with default.xbe). The port reads it where "
         "it is; nothing is copied and nothing is changed.");
    if (ui.game.chosen) {
        ImGui::SetCursorPosX(g_col);
        if (Button("Forget this choice", bw)) {
            ui.s.game_path.clear();
            ui.game = CheckGame(ui.s.game_path);
        }
        Desc("Without a choice the port looks for the game in an \"assets\" folder beside it.");
    }
    if (ui.game.release != GameRelease::Unknown) {
        // the Europe disc has five languages, the game takes the console's; Turkish is a translation of the English
        // text (either release), with English speech
        bool eu = ui.game.release == GameRelease::Europe;
        std::vector<int> codes = eu ? std::vector<int>{1, 4, 3, 5, 6, 0} : std::vector<int>{1, 0};
        std::vector<std::string> names = {"English"};
        if (eu) names.insert(names.end(), {"Fran\xc3\xa7" "ais", "Deutsch", "Espa\xc3\xb1" "ol", "Italiano"});
        names.push_back("T\xc3\xbcrk\xc3\xa7" "e");
        int pick = 0;
        for (size_t i = 0; i < codes.size(); i++)
            if (ui.s.translation.empty() ? codes[i] == ui.s.game_language : codes[i] == 0) pick = int(i);
        Row("Game language");
        if (Combo("##gamelang", &pick, names)) {
            ui.s.translation = codes[size_t(pick)] ? "" : "tr";
            ui.s.game_language = codes[size_t(pick)] ? codes[size_t(pick)] : 1;
        }
        Desc(eu ? "The language of the game's text and speech (Europe release). The first start in a language installs "
                  "its files, which takes a minute. Turkish is a translation of the text: menus, subtitles, tips and "
                  "objectives in Turkish, the speech in English."
                : "The language of the game's text. Turkish is a translation of the text: menus, subtitles, tips and "
                  "objectives in Turkish, the speech in English.");
    }

    Heading("SOUND");
    Row("Sound output");
    Combo("##audio", &ui.s.audio_output, {"Automatic", "Stereo", "5.1 surround"});
    Desc("Automatic plays 5.1 when your speakers or headset are set to surround in Windows, and stereo otherwise. In 5.1 "
         "the effects and their echo also come from the centre and rear speakers, as on an Xbox set to surround; music "
         "and movies are recorded in stereo. Applied when the game starts.");

    Heading("FOLDERS");
    Row("Port folder");
    if (Button("Open##port", bw)) OpenFolder(ExeDir());
    Desc("The port, settings.toml and the logs folder.");
    Row("Saves");
    if (Button("Open##saves", bw)) OpenFolder(SavesDir());
    Desc("The Xbox hard disk of the port: hdd\\E\\UDATA holds the saved games.");
}

// text in a small dark rounded box centred at c
void Badge(ImDrawList* d, ImVec2 c, float s, const char* t) {
    ImVec2 ts = ImGui::CalcTextSize(t);
    float w = std::max(ts.x + s * 0.4f, s * 0.84f), h = s * 0.74f;
    d->AddRectFilled(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f),
                     IM_COL32(36, 36, 38, 255), h * 0.3f);
    d->AddRect(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), IM_COL32(80, 80, 84, 255),
               h * 0.3f, 0, 1.2f);
    d->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(230, 230, 232, 255), t);
}

// a modern controller's button as a small badge: A B X Y as coloured letters in a dark circle, the others as text in
// a rounded box
void ButtonGlyph(int button) {
    float s = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(s * 1.6f, s));
    if (button < 0) return;
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 c(p.x + s * 0.8f, p.y + s * 0.5f);
    const char* text = kControllerButtons[button];
    const char* shortname[16] = {"A",  "B",    "X",    "Y",     "LB",   "RB",   "LT", "RT",
                                 "UP", "DOWN", "LEFT", "RIGHT", "MENU", "VIEW", "LS", "RS"};
    if (button < 4) {
        const ImU32 colours[4] = {IM_COL32(110, 200, 70, 255), IM_COL32(230, 70, 60, 255), IM_COL32(70, 140, 235, 255),
                                  IM_COL32(240, 200, 50, 255)};
        d->AddCircleFilled(c, s * 0.42f, IM_COL32(36, 36, 38, 255), 24);
        d->AddCircle(c, s * 0.42f, IM_COL32(80, 80, 84, 255), 24, 1.2f);
        ImVec2 ts = ImGui::CalcTextSize(text);
        d->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), colours[button], text);
        return;
    }
    Badge(d, c, s, shortname[button]);
}

// the controller part a keyboard binding presses: keys press the game's own Xbox buttons (the gamepad mapping above
// does not apply to them), shown as today's controller labels them, as the Modern Xbox icons do in the game (Black
// RB, White LB, Start Menu, Back View); the stick directions as the stick with an arrow
void KeyActionGlyph(int action) {
    if (action < 16) {
        ButtonGlyph(kDefaultPadMap[size_t(action)]);
        return;
    }
    float s = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(s * 1.6f, s));
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 c(p.x + s * 0.55f, p.y + s * 0.5f);
    int dir = (action - 16) % 4;  // up, down, left, right
    d->AddCircleFilled(c, s * 0.42f, IM_COL32(36, 36, 38, 255), 24);
    d->AddCircle(c, s * 0.42f, IM_COL32(80, 80, 84, 255), 24, 1.2f);
    const char* t = action < 20 ? "LS" : "RS";
    ImVec2 ts = ImGui::CalcTextSize(t);
    d->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(230, 230, 232, 255), t);
    // the arrow to the right of the stick
    ImVec2 a(p.x + s * 1.28f, p.y + s * 0.5f);
    float r = s * 0.17f;
    const ImVec2 kDir[4] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
    ImVec2 f = kDir[dir], n(-f.y, f.x);
    d->AddTriangleFilled(ImVec2(a.x + f.x * r, a.y + f.y * r), ImVec2(a.x - f.x * r + n.x * r, a.y - f.y * r + n.y * r),
                         ImVec2(a.x - f.x * r - n.x * r, a.y - f.y * r - n.y * r), kAccent);
}

// a binding's name: the mouse's own, else the keyboard layout's name for the key
std::string KeyName(int vk) {
    switch (vk) {
        case 0: return "-";
        case VK_LBUTTON: return T("Left mouse");
        case VK_RBUTTON: return T("Right mouse");
        case VK_MBUTTON: return T("Middle mouse");
        case VK_XBUTTON1: return T("Mouse 4");
        case VK_XBUTTON2: return T("Mouse 5");
        case kWheelUp: return T("Wheel up");
        case kWheelDown: return T("Wheel down");
        default: break;
    }
    UINT sc = MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC);
    bool extended = vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_INSERT ||
                    vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
                    vk == VK_RCONTROL || vk == VK_RMENU || vk == VK_DIVIDE;
    wchar_t name[64] = {};
    if (sc && GetKeyNameTextW(LONG(sc << 16 | (extended ? 1 << 24 : 0)), name, 64) > 0) return Utf8(name);
    char hex[16];
    std::snprintf(hex, sizeof(hex), "Key %02X", vk);
    return hex;
}

// waiting for a key for a binding slot: the keys held when it starts do not count (the click that started it)
void StartCapture(Ui& ui, int slot) {
    ui.capture = slot;
    for (int vk = 1; vk < 255; vk++) ui.capture_held[size_t(vk)] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    g_wheel_seen = 0;
}

void PollCapture(Ui& ui) {
    if (ui.capture < 0) return;
    int got = 0;
    if (int w = g_wheel_seen.exchange(0)) got = w > 0 ? kWheelUp : kWheelDown;
    for (int vk = 1; vk < 255 && !got; vk++) {
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (!down) {
            ui.capture_held[size_t(vk)] = false;
            continue;
        }
        // the generic shift / control / alt codes come with their left or right one: take the side
        if (ui.capture_held[size_t(vk)] || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
        got = vk;
    }
    if (!got) return;
    ui.s.keys[size_t(ui.capture / 2)][size_t(ui.capture % 2)] = got;
    ui.capture = -1;
}

void PageControls(Ui& ui) {
    PageTitle("CONTROLS", "Gamepad mapping, controllers and the keyboard.");
    Heading("BUTTON ICONS");
    Row("In-game button icons");
    {
        int cur = ui.s.texture_packs.find("keyboard_icons") != std::string::npos   ? 2
                  : ui.s.texture_packs.find("modern_buttons") != std::string::npos ? 0
                                                                                     : 1;
        if (Combo("##icons", &cur, {"Modern Xbox", "Original Xbox", "Keyboard and mouse"}))
            ui.s.texture_packs = cur == 0 ? "modern_buttons" : cur == 2 ? "keyboard_icons" : "";
    }
    Desc("Modern Xbox shows today's controller buttons (LB and RB for White and Black, LT, RT, LS, RS) in the "
         "game's prompts and menus, drawn sharp for high resolutions. Keyboard and mouse shows the keys and mouse "
         "buttons you bound below instead (in menus, a key rather than a mouse button, as menus take keys only). "
         "Applied when the game starts.");
    Row("Vibration");
    Slider("##rumble", &ui.s.rumble, 0, 100, 5, "%d%%");
    Desc("Strength of the controller's vibration; 0% turns it off.");
    Heading("GAMEPAD MAPPING");
    Desc("Which button of your controller presses each button of the game's Xbox controller. The game's Black and "
         "White buttons are RB and LB by default. Applied when the game starts.");
    std::vector<std::string> names = {"None"};
    for (const char* n : kControllerButtons) names.push_back(n);
    for (int g = 0; g < 16; g++) {
        Row(kGameButtons[g]);
        int& m = ui.s.pad_map[size_t(g)];
        ButtonGlyph(m);
        ImGui::SameLine();
        int cur = m + 1;
        ImGui::PushID(g);
        if (Combo("##map", &cur, names)) {
            // a controller button presses one game button: the one it pressed before gets this one's old button
            int chosen = cur - 1;
            if (chosen >= 0)
                for (int& other : ui.s.pad_map)
                    if (&other != &m && other == chosen) other = m;
            m = chosen;
        }
        ImGui::PopID();
        if (m != kDefaultPadMap[size_t(g)]) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T("changed"));
            ImGui::PopStyleColor();
        }
    }
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::SetCursorPosX(g_col);
    ImGui::BeginDisabled(ui.s.pad_map == kDefaultPadMap);
    if (Button("Reset gamepad to defaults", ImGui::GetFontSize() * 14)) ui.s.pad_map = kDefaultPadMap;
    ImGui::EndDisabled();
    Desc(nullptr);
    Heading("CONTROLLERS");
    int n = 0;
    SDL_JoystickID* pads = SDL_GetGamepads(&n);
    if (n == 0) Desc("No controller connected. Xbox, PlayStation and Switch controllers work.");
    for (int i = 0; i < n; i++) {
        const char* name = SDL_GetGamepadNameForID(pads[i]);
        Row((std::string(T("Player ")) + std::to_string(i + 1)).c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name ? name : T("Controller"));
    }
    SDL_free(pads);

    Heading("KEYBOARD AND MOUSE");
    Row("Mouse look");
    Check("##mlook", &ui.s.mouse_look);
    Desc("The mouse turns the camera one to one, as far as it moves, in third and first person, and the camera "
         "stays where you leave it; the right stick or the camera keys bring back the game's own camera that swings "
         "behind Indy. The mouse counts only while playing: menus take keys. There is no cursor in the game window.");
    if (ui.s.mouse_look) {
        Row("Mouse sensitivity");
        Slider("##msens", &ui.s.mouse_sensitivity, 1, 100, 1, "%d");
        Desc(nullptr);
        Row("Invert vertical");
        Check("##minv", &ui.s.mouse_invert_y);
        Desc(nullptr);
    }
    Desc("Each row is a button or stick of the game's Xbox controller (the badge), pressed by the keys beside it. "
         "Click a slot, then press a key, a mouse button or turn the wheel. Right click a slot to clear it. "
         "Applied when the game starts. F9 in the game shows the frame counter. When the game asks for a name, "
         "letters, digits, Backspace and the arrows type it, Enter chooses OK and Esc goes back.");
    for (int i = 0; i < kKeyActions; i++) {
        Row(i < 16 ? kGameButtons[i] : kStickActions[i - 16]);
        KeyActionGlyph(i);
        ImGui::SameLine();
        for (int j = 0; j < 2; j++) {
            ImGui::PushID(1000 + i * 2 + j);
            bool waiting = ui.capture == i * 2 + j;
            std::string label = waiting ? std::string("Press a key...") : KeyName(ui.s.keys[size_t(i)][size_t(j)]);
            if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, kPlay);
            if (Button(label.c_str(), ImGui::GetFontSize() * 9)) StartCapture(ui, i * 2 + j);
            if (waiting) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ui.s.keys[size_t(i)][size_t(j)] = 0;
            ImGui::PopID();
            if (j == 0) ImGui::SameLine();
        }
    }
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::SetCursorPosX(g_col);
    ImGui::BeginDisabled(ui.s.keys == kDefaultKeys);
    if (Button("Reset keyboard and mouse", ImGui::GetFontSize() * 14)) ui.s.keys = kDefaultKeys;
    ImGui::EndDisabled();
    Desc(nullptr);
}

void PageSaves(Ui& ui) {
    PageTitle("SAVES", "The games saved on the port's Xbox hard disk.");
    Heading("SAVED GAMES");
    if (ui.saves.empty()) Desc("No saved games yet.");
    for (auto& s : ui.saves) {
        Row(s.name.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(s.when.c_str());
        ImGui::PopStyleColor();
    }
    Heading("BACKUPS");
    float bw = ImGui::GetFontSize() * 10;
    Row("Saves folder");
    if (Button("Open##saves", bw)) OpenFolder(SavesDir());
    Desc(nullptr);
    Row("Back up");
    if (Button("Back up now", bw)) Note(ui, BackUpSaves());
    ImGui::SameLine();
    if (Button("Open backups", bw)) OpenFolder(ExeDir() / "save backups");
    Desc("Copies every save into the save backups folder beside the port, stamped with the date.");
}

void PageAbout(Ui&) {
    PageTitle("ABOUT", "IndyPort");
    Heading("THE PORT");
    ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - ImGui::GetFontSize());
    ImGui::TextUnformatted(T("An unofficial native PC port of the original Xbox version of Indiana Jones and the "
                             "Emperor's Tomb, made by statically recompiling the game's code."));
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextUnformatted(T("No game files are included. The port runs from your own legally acquired copy of the game."));
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::TextUnformatted(T("Built with Xbox XBE Recomp by TGP482, Dear ImGui, SDL3 and toml++. Indiana Jones is a "
                             "trademark of Lucasfilm Ltd. This project is not affiliated with or endorsed by Lucasfilm, "
                             "LucasArts, Disney or Microsoft."));
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    Heading("VERSION");
    Row("IndyPort");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(kVersion);
}

// Respect Windows' animation preference at startup and when it changes.
bool g_motion = true;

void RefreshMotionPreference() {
    BOOL enabled = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    g_motion = enabled != FALSE;
}

float EaseOut(float t) {
    t = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - t * t * t;
}

float Follow(float value, float target) {
    if (!g_motion) return target;
    return target + (value - target) * std::exp(-14.0f * ImGui::GetIO().DeltaTime);
}

ImU32 Blend(ImU32 a, ImU32 b, float t) {
    return ImGui::ColorConvertFloat4ToU32(ImLerp(ImGui::ColorConvertU32ToFloat4(a),
                                               ImGui::ColorConvertU32ToFloat4(b), t));
}

// Draw a soft halo: faint filled layers, each a little larger, so the light falls off evenly away from the button.
// (Outlines overlapped one another and showed as stripes around Play.) Keep the button hit box stationary during
// the lift.
void Glow(ImDrawList* draw, ImVec2 min, ImVec2 max, float radius, float spread, float strength) {
    constexpr int kLayers = 16;
    const ImU32 layer = ImGui::GetColorU32(ImVec4(1.0f, 0.56f, 0.23f, strength * 2.2f / kLayers));
    for (int i = kLayers; i >= 1; --i) {
        const float distance = spread * i / kLayers;
        draw->AddRectFilled(ImVec2(min.x - distance, min.y - distance), ImVec2(max.x + distance, max.y + distance),
                            layer, radius + distance);
    }
}

enum class ButtonLook { Primary, Secondary, Tab, Card };

bool PaintedButton(const char* label, ImVec2 size, ButtonLook look,
                   const char* detail = nullptr, bool selected = false) {
    const ImGuiID id = ImGui::GetID(label);
    const float unit = ImGui::GetFontSize() / 18.0f;
    const float radius = (look == ButtonLook::Card ? 13.0f : 9.0f) * unit;
    ImGui::PushStyleColor(ImGuiCol_Button, ImU32(0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImU32(0));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImU32(0));
    ImGui::PushStyleColor(ImGuiCol_Text, ImU32(0));
    ImGui::PushStyleColor(ImGuiCol_NavHighlight, ImU32(0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(5);
    if (!ImGui::IsItemVisible()) return clicked;

    ImGuiStorage* state = ImGui::GetStateStorage();
    ImGui::PushID(label);
    const ImGuiID press_id = ImGui::GetID("press");
    ImGui::PopID();
    const bool focused = ImGui::IsItemFocused() && !ImGui::GetCurrentContext()->NavDisableHighlight;
    // ImGui can report navigation focus as hover. Only the pointer drives the glow.
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride);
    const float hover = Follow(state->GetFloat(id), hovered ? 1.0f : 0.0f);
    const float press = Follow(state->GetFloat(press_id), ImGui::IsItemActive() ? 1.0f : 0.0f);
    state->SetFloat(id, hover);
    state->SetFloat(press_id, press);

    ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const float shrink = (max.y - min.y) * 0.035f * press;
    const float lift = unit * (look == ButtonLook::Card ? 2 : 1) * (hover - press);
    min.x += shrink;
    max.x -= shrink;
    min.y += shrink - lift;
    max.y -= shrink + lift;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const bool primary = look == ButtonLook::Primary;
    const auto color = [](ImU32 c) { return ImGui::GetColorU32(c); };
    ImU32 ink = color(kText);
    if (primary) {
        if (hover > 0.01f)
            Glow(draw, ImVec2(min.x, min.y + 4 * unit), ImVec2(max.x, max.y + 4 * unit),
                 radius, 21 * unit, 0.23f * hover);
        const int begin = draw->VtxBuffer.Size;
        draw->AddRectFilled(min, max, color(IM_COL32_WHITE), radius);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, begin, draw->VtxBuffer.Size,
            min, ImVec2(max.x, min.y), color(Blend(kPlay, IM_COL32(255, 193, 116, 255), hover)),
            color(Blend(IM_COL32(255, 190, 108, 255), IM_COL32(255, 216, 158, 255), hover)));
        draw->AddRect(min, max, color(IM_COL32(255, 237, 200, 130)), radius);
        ink = color(IM_COL32(43, 23, 13, 255));
    } else {
        const bool tab = look == ButtonLook::Tab;
        const ImU32 base = tab && !selected ? IM_COL32(79, 63, 57, 0) : IM_COL32(47, 37, 35, 220);
        if (hover > 0.01f) Glow(draw, min, max, radius, 9 * unit, hover * 0.075f);
        draw->AddRectFilled(min, max, color(Blend(base, IM_COL32(87, 61, 44, 240), hover * 0.7f)), radius);
        if (!tab || selected) {
            draw->AddRect(min, max, color(Blend(IM_COL32(238, 187, 147, 42),
                                               IM_COL32(255, 183, 106, 140), hover)), radius);
        }
        if (tab && !selected) ink = color(Blend(kDim, kText, hover));
    }
    if (focused) draw->AddRect(ImVec2(min.x - 2 * unit, min.y - 2 * unit),
                               ImVec2(max.x + 2 * unit, max.y + 2 * unit), color(kAccent), radius + 2 * unit);
    const char* end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 text = ImGui::CalcTextSize(label, end);
    if (look == ButtonLook::Card) {
        const float x = min.x + 17 * unit;
        draw->AddText(ImVec2(x, min.y + 10 * unit), ink, label, end);
        draw->AddText(ImVec2(x, min.y + 35 * unit), color(kDim), detail);
        draw->AddText(ImVec2(max.x - 23 * unit, min.y + 11 * unit), color(kAccent), "\xe2\x86\x92");
    } else {
        draw->AddText(ImVec2((min.x + max.x - text.x) * 0.5f, (min.y + max.y - text.y) * 0.5f), ink, label, end);
    }
    return clicked;
}

bool Button(const char* label, float width) {
    return PaintedButton(T(label), ImVec2(width, ImGui::GetFrameHeight()), ButtonLook::Secondary);
}

// The existing IndyPort cover, with a slow camera drift and lit dust in the foreground.
void Banner(float w, float h) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 end(p.x + w, p.y + h);
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float time = g_motion ? float(ImGui::GetTime()) : 0.0f;
    d->PushClipRect(p, end, true);
    if (g_banner.srv) {
        const float ia = float(g_banner.w) / float(g_banner.h);
        const float ba = w / h;
        const float zoom = 1.08f + 0.04f * std::sin(time * 0.26f);
        const float uw = std::min(1.0f, ba / ia) / zoom;
        const float vh = std::min(1.0f, ia / ba) / zoom;
        const ImVec2 uv((1 - uw) * (0.56f + 0.20f * std::sin(time * 0.17f)),
                        (1 - vh) * 0.42f);
        d->AddImage(ImTextureID(g_banner.srv), p, end, uv, ImVec2(uv.x + uw, uv.y + vh));
    } else {
        d->AddRectFilledMultiColor(p, end, IM_COL32(62, 41, 27, 255), IM_COL32(132, 81, 40, 255), kBg, kBg);
    }
    const ImU32 clear = kBg & 0x00FFFFFF;
    const ImU32 shade = IM_COL32(20, 17, 15, 238);
    d->AddRectFilledMultiColor(p, ImVec2(p.x + w * 0.76f, end.y), shade, clear, clear, shade);
    for (int i = 0; i < 36; ++i) {
        const float x = std::fmod(i * 0.618034f + time * (0.009f + 0.002f * (i % 5)), 1.0f);
        const float y = std::fmod(i * 0.381966f + time * 0.006f, 0.88f);
        const float edge = std::min({1.0f, x * 10, (1 - x) * 10, y * 12, (0.88f - y) * 12});
        const int alpha = int(edge * (65 + 44 * std::sin(time * 0.8f + i)));
        const ImVec2 at(p.x + x * w, p.y + (1 - y) * h);
        d->AddCircleFilled(at, ImGui::GetFontSize() * (0.045f + 0.021f * (i % 3)),
                           IM_COL32(255, 199, 114, alpha), 8);
    }
    d->AddRectFilledMultiColor(ImVec2(p.x, p.y + h * 0.37f), end, clear, clear, kBg, kBg);
    d->PopClipRect();
}

// ---- updates (update.cpp), the GitHub button, the Advanced page

struct UpdateState {
    std::mutex lock;
    enum Phase { Idle, Checking, UpToDate, Available, CheckFailed, Installing, Failed, Done } phase = Idle;
    bool quiet = false;  // the check at start: only a new version is shown
    Release release;
    std::string error;
};
UpdateState g_update;

void OpenUrl(const char* url) { ShellExecuteW(nullptr, L"open", Wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

void StartUpdateCheck(bool quiet) {
    {
        std::lock_guard l(g_update.lock);
        if (g_update.phase == UpdateState::Checking || g_update.phase == UpdateState::Installing) return;
        g_update.phase = UpdateState::Checking;
        g_update.quiet = quiet;
    }
    std::thread([] {
        Release r = LatestRelease();
        Log("update: latest %s%s", r.ok ? r.version.c_str() : "?", r.ok ? "" : (" (" + r.error + ")").c_str());
        std::lock_guard l(g_update.lock);
        g_update.release = r;
        g_update.error = r.error;
        g_update.phase = !r.ok                               ? UpdateState::CheckFailed
                         : NewerVersion(r.version, kVersion) ? UpdateState::Available
                                                             : UpdateState::UpToDate;
    }).detach();
}

void StartUpdateInstall(Ui& ui) {
    if (g_game_running || GameAlreadyRunning()) {
        Note(ui, T("Close the game first."));
        return;
    }
    Release r;
    {
        std::lock_guard l(g_update.lock);
        if (g_update.phase != UpdateState::Available) return;
        g_update.phase = UpdateState::Installing;
        r = g_update.release;
    }
    std::thread([r] {
        std::string error;
        bool ok = InstallRelease(r, ExeDir(), error);
        Log("update: install %s %s", r.version.c_str(), ok ? "done" : error.c_str());
        std::lock_guard l(g_update.lock);
        g_update.error = error;
        g_update.phase = ok ? UpdateState::Done : UpdateState::Failed;
    }).detach();
}

// the update's state as a line, and Update now while a new version waits; on Home only when there is news
void UpdateNotice(Ui& ui, bool always = false) {
    UpdateState::Phase phase;
    std::string text, version, error;
    bool quiet;
    {
        std::lock_guard l(g_update.lock);
        phase = g_update.phase;
        version = g_update.release.version;
        error = g_update.error;
        quiet = g_update.quiet;
    }
    switch (phase) {
        case UpdateState::Checking: text = T("Checking for updates..."); break;
        case UpdateState::UpToDate: text = T("IndyPort is up to date."); break;
        case UpdateState::CheckFailed: text = T("Could not check for updates: ") + error; break;
        case UpdateState::Available: text = T("A new version is available: ") + ("v" + version); break;
        case UpdateState::Installing: text = T("Installing the update..."); break;
        case UpdateState::Failed: text = T("The update failed: ") + error; break;
        default: break;
    }
    bool news = phase == UpdateState::Available || phase == UpdateState::Installing || phase == UpdateState::Failed;
    (void)quiet;
    if (text.empty() || (!always && !news)) return;
    ImGui::PushStyleColor(ImGuiCol_Text, phase == UpdateState::Failed || phase == UpdateState::CheckFailed ? kBad : kAccent);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
    if (phase == UpdateState::Available) {
        ImGui::SameLine();
        if (Button("Update now", ImGui::GetFontSize() * 9)) StartUpdateInstall(ui);
    }
}

// the GitHub button in the banner's top right corner
void GitHubButton(float pad) {
    float bw = ImGui::GetFontSize() * 7;
    ImVec2 keep = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - bw - pad, pad * 0.6f));
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(18, 15, 12, 200));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    if (Button("GitHub \xe2\x86\x97", bw)) OpenUrl(kRepoPage);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kRepoPage);
    ImGui::SetCursorPos(keep);
}

// a check box with its text after it, for options whose text is too long for the label column
void CheckLine(const char* id, bool* v, const char* text) {
    Check(id, v);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T(text));
}

void PageAdvanced(Ui& ui) {
    PageTitle("ADVANCED", "Language, updates and maintenance.");
    Heading("LAUNCHER");
    Row("Language");
    {
        const char* codes[] = {"auto", "en", "tr", "ru"};
        int cur = 0;
        for (int i = 0; i < 4; i++)
            if (ui.s.language == codes[i]) cur = i;
        if (Combo("##lang", &cur, {"Automatic (Windows)", "English", "T\xc3\xbcrk\xc3\xa7" "e",
                                    "\xd0\xa0\xd1\x83\xd1\x81\xd1\x81\xd0\xba\xd0\xb8\xd0\xb9"})) {
            ui.s.language = codes[cur];
            SetLanguage(ui.s.language);
            ui.game = CheckGame(ui.s.game_path);  // its messages in the new language
        }
    }
    Desc("The language of this launcher. The USA release plays in English; the Europe release's language is on the Game page.");
    CheckLine("##closeplay", &ui.s.close_on_play, "Close the launcher when the game starts");
    Desc("Off keeps it minimized while you play and shows it again when the game ends.");

    Heading("UPDATES");
    CheckLine("##updcheck", &ui.s.update_check, "Look for a new version when the launcher starts");
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
    float bw = ImGui::GetFontSize() * 11;
    if (Button("Check for updates", bw)) StartUpdateCheck(false);
    ImGui::SameLine();
    if (Button("Releases page", bw)) OpenUrl(kReleasesPage);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.2f));
    UpdateNotice(ui, true);
    {
        std::lock_guard l(g_update.lock);
        if (g_update.phase == UpdateState::Available && !g_update.release.notes.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kDim);
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - ImGui::GetFontSize());
            ImGui::TextUnformatted(g_update.release.notes.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
    }
    Desc("Updates come from the project's GitHub releases. Updating replaces only the port's own files: your saves, "
         "settings, texture packs and game files stay as they are.");

    Heading("SHADER CACHE");
    Desc("Compiled shaders are kept so the game does not stutter on them again. Clear the cache only if the picture "
         "is broken after an update.");
    if (Button("Clear shader cache", bw)) {
        std::error_code ec;
        fs::remove_all(ExeDir() / "shadercache", ec);
        Note(ui, T("The shader cache is cleared."));
    }
}

void PlayButton(Ui& ui, bool focus, float width = 0) {
    const bool ready = ui.game.state == GameFiles::Ready;
    const bool running = g_game_running;
    const char* label = T(running ? "RUNNING" : ready ? "PLAY" : "CHOOSE GAME");
    const float unit = ImGui::GetFontSize() / 18.0f;
    ImGui::PushFont(g_font_play);
    if (focus) ImGui::SetKeyboardFocusHere();
    const ImVec2 size(width > 0 ? width : std::max(232 * unit, ImGui::CalcTextSize(label).x + 52 * unit), 55 * unit);
    if (PaintedButton(label, size, running ? ButtonLook::Secondary : ButtonLook::Primary) && !running) {
        if (ready) Play(ui.window, ui.s.close_on_play, ui.game.release);
        else ui.page = Page::Game;
    }
    ImGui::PopFont();
}

void PageHome(Ui& ui, float height, double opened, bool focus) {
    const float width = ImGui::GetWindowWidth();
    const float unit = ImGui::GetFontSize() / 18.0f;
    const float left = std::max(48 * unit, width * 0.071f);
    const float top = std::max(42 * unit, height * 0.17f);
    Banner(width, height);
    GitHubButton(24 * unit);

    auto reveal = [&](float delay) {
        const float t = g_motion ? EaseOut((float(ImGui::GetTime() - opened) - delay) / 0.34f) : 1.0f;
        ImGui::SetCursorPosX(left);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (1 - t) * 4 * unit);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.68f + 0.32f * t);
    };
    ImGui::SetCursorPosY(top);
    reveal(0);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAccent), "I N D I A N A   J O N E S");
    ImGui::PopStyleVar();

    reveal(0.035f);
    ImGui::PushFont(g_font_hero);
    ImGui::TextUnformatted("Emperor's Tomb");
    ImGui::PopFont();
    ImGui::PopStyleVar();

    reveal(0.07f);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kDim), "PC Port by MertCNOZ  \xc2\xb7  v%s%s", kVersion,
                       ui.game.state != GameFiles::Ready          ? ""
                       : ui.game.release == GameRelease::Europe ? "  \xc2\xb7  Xbox (Europe)"
                                                                : "  \xc2\xb7  Xbox (USA)");
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, 11 * unit));

    reveal(0.11f);
    PlayButton(ui, focus);
    ImGui::PopStyleVar();

    reveal(0.14f);
    ImGui::PushTextWrapPos(std::min(width - left, left + 530 * unit));
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui.game.state == GameFiles::Ready ? kDim : kBad),
                       "%s", ui.game.what.c_str());
    ImGui::PopTextWrapPos();
    UpdateNotice(ui);
    ImGui::PopStyleVar();

    const float gap = 16 * unit;
    const float card_width = (width - 2 * left - 2 * gap) / 3;
    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY() + 20 * unit, height - 110 * unit));
    reveal(0.19f);
    const ImVec2 card_size(card_width, 72 * unit);
    if (PaintedButton(T("GAME"), card_size, ButtonLook::Card, T("GAME FILES"))) ui.page = Page::Game;
    ImGui::SameLine(0, gap);
    if (PaintedButton(T("SAVES"), card_size, ButtonLook::Card, T("BACKUPS"))) ui.page = Page::Saves;
    ImGui::SameLine(0, gap);
    if (PaintedButton(T("ADVANCED"), card_size, ButtonLook::Card, T("UPDATES"))) ui.page = Page::Advanced;
    ImGui::PopStyleVar();
}

void ApplyTheme(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowPadding = ImVec2(0, 0);
    st.FramePadding = ImVec2(10, 7);
    st.ItemSpacing = ImVec2(10, 9);
    st.FrameRounding = 6;
    st.PopupRounding = 8;
    st.GrabRounding = 4;
    st.ScrollbarRounding = 6;
    st.GrabMinSize = 14;
    st.ScrollbarSize = 10;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 0;
    st.FrameBorderSize = 1;
    st.PopupBorderSize = 1;
    ImVec4* c = st.Colors;
    auto col = [](ImU32 v) { return ImGui::ColorConvertU32ToFloat4(v); };
    c[ImGuiCol_WindowBg] = col(kBg);
    c[ImGuiCol_ChildBg] = col(kBg);
    c[ImGuiCol_PopupBg] = col(IM_COL32(28, 24, 21, 255));
    c[ImGuiCol_Border] = col(kLine);
    c[ImGuiCol_Text] = col(kText);
    c[ImGuiCol_TextDisabled] = col(kDim);
    c[ImGuiCol_FrameBg] = col(IM_COL32(26, 22, 19, 255));
    c[ImGuiCol_FrameBgHovered] = col(IM_COL32(38, 32, 27, 255));
    c[ImGuiCol_FrameBgActive] = col(IM_COL32(46, 38, 32, 255));
    c[ImGuiCol_SliderGrab] = col(kAccent);
    c[ImGuiCol_SliderGrabActive] = col(IM_COL32(255, 190, 80, 255));
    c[ImGuiCol_Header] = col(IM_COL32(60, 44, 30, 255));
    c[ImGuiCol_HeaderHovered] = col(IM_COL32(80, 56, 34, 255));
    c[ImGuiCol_HeaderActive] = col(IM_COL32(96, 66, 38, 255));
    c[ImGuiCol_NavHighlight] = col(kAccent);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = col(IM_COL32(60, 52, 45, 255));
    c[ImGuiCol_Button] = col(IM_COL32(30, 26, 22, 255));
    c[ImGuiCol_ButtonHovered] = col(IM_COL32(48, 40, 33, 255));
    c[ImGuiCol_ButtonActive] = col(IM_COL32(62, 50, 40, 255));
    st.ScaleAllSizes(scale);
}

void LoadFonts(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0100, 0x017F, 0x0400, 0x04FF, 0x2010, 0x2027, 0x2190, 0x21FF, 0};
    auto add = [&](const char* file, float size) -> ImFont* {
        std::string path = std::string("C:\\Windows\\Fonts\\") + file;
        if (fs::exists(path)) return io.Fonts->AddFontFromFileTTF(path.c_str(), size * scale, nullptr, ranges);
        ImFontConfig cfg;
        cfg.SizePixels = size * scale;
        return io.Fonts->AddFontDefault(&cfg);
    };
    g_font = add("segoeui.ttf", 18);
    g_font_head = add("georgiab.ttf", 20);
    g_font_nav = add("segoeuib.ttf", 17);
    g_font_title = add("georgiab.ttf", 40);
    g_font_hero = add("georgiab.ttf", 62);
    g_font_play = add("segoeuib.ttf", 20);
}

void WindowControls(HWND hwnd, float x, float height, float unit) {
    const float width = 46 * unit;
    const char* ids[] = {"##minimize", "##maximize", "##close"};
    for (int i = 0; i < 3; ++i) {
        ImGui::SetCursorPos(ImVec2(x + i * width, 0));
        ImGui::PushStyleColor(ImGuiCol_Button, ImU32(0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, i == 2 ? IM_COL32(159, 43, 36, 255) : IM_COL32(62, 48, 42, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(94, 54, 43, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
        const bool clicked = ImGui::Button(ids[i], ImVec2(width, height));
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 corner = ImGui::GetItemRectMin();
        const float cx = corner.x + width / 2, cy = corner.y + height / 2;
        const float r = 4.5f * unit;
        const ImU32 ink = ImGui::IsItemHovered() ? kText : kDim;
        if (i == 0) {
            draw->AddLine(ImVec2(cx - r, cy), ImVec2(cx + r, cy), ink, unit);
            if (clicked) ShowWindow(hwnd, SW_MINIMIZE);
        } else if (i == 1) {
            const bool maximized = IsZoomed(hwnd);
            if (maximized)
                draw->AddRect(ImVec2(cx - r + 2 * unit, cy - r - 2 * unit), ImVec2(cx + r + 2 * unit, cy + r - 2 * unit), ink);
            if (maximized)
                draw->AddRectFilled(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), ImGui::IsItemHovered() ? IM_COL32(62, 48, 42, 255) : kBar);
            draw->AddRect(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), ink);
            if (clicked) ShowWindow(hwnd, maximized ? SW_RESTORE : SW_MAXIMIZE);
        } else {
            draw->AddLine(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), ink, unit);
            draw->AddLine(ImVec2(cx + r, cy - r), ImVec2(cx - r, cy + r), ink, unit);
            if (clicked) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
    }
}

void TopBar(Ui& ui, float width, float height) {
    const ImVec2 o = ImGui::GetWindowPos();
    const float unit = ImGui::GetFontSize() / 18.0f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(o, ImVec2(o.x + width, o.y + height), kBar);
    draw->AddLine(ImVec2(o.x, o.y + height - 1), ImVec2(o.x + width, o.y + height - 1), kLine);
    draw->AddCircleFilled(ImVec2(o.x + 22 * unit, o.y + height * 0.5f), 5 * unit, kAccent);
    ImGui::PushFont(g_font_nav);
    draw->AddText(ImVec2(o.x + 36 * unit, o.y + (height - ImGui::GetFontSize()) * 0.5f), kText, "IndyPort");
    const float button_height = height - 14 * unit;
    const float gap = 4 * unit;
    float total = 0;
    std::array<float, int(Page::Count)> widths{};
    for (int i = 0; i < int(Page::Count); ++i) {
        widths[i] = ImGui::CalcTextSize(T(kPageNames[i])).x + 19 * unit;
        total += widths[i] + gap;
    }
    const float controls_x = width - 138 * unit;
    float x = controls_x - total - 12 * unit;
    g_caption = {0, 0, LONG(x), LONG(height)};
    draw->AddLine(ImVec2(o.x + controls_x, o.y + height * 0.25f),
                  ImVec2(o.x + controls_x, o.y + height * 0.75f), kLine);
    for (int i = 0; i < int(Page::Count); ++i) {
        ImGui::SetCursorPos(ImVec2(x, 7 * unit));
        if (PaintedButton(T(kPageNames[i]), ImVec2(widths[i], button_height), ButtonLook::Tab,
                          nullptr, ui.page == Page(i))) ui.page = Page(i);
        x += widths[i] + gap;
    }
    ImGui::PopFont();
    WindowControls(ui.window, controls_x, height, unit);
}

// the bar along the bottom: what will run, and Play
void BottomBar(Ui& ui, float x, float y, float w, float h) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 o = ImGui::GetWindowPos();
    d->AddRectFilled(ImVec2(o.x + x, o.y + y), ImVec2(o.x + x + w, o.y + y + h), kBar);
    d->AddLine(ImVec2(o.x + x, o.y + y), ImVec2(o.x + x + w, o.y + y), kLine);
    float pad = ImGui::GetFontSize() * 2;

    // the summary: resolution, scale, frame rate
    const Settings& s = ui.s;
    std::string res = s.width ? std::to_string(s.width) + " x " + std::to_string(s.height) : std::string(T("Desktop resolution"));
    std::string fps = s.fps_cap == 0   ? std::string(T("unlimited FPS"))
                      : s.fps_cap == 1 ? std::string(T("monitor refresh rate"))
                                       : std::to_string(s.fps_cap) + " FPS";
    const char* modes[] = {"Fullscreen", "Borderless", "Windowed"};
    std::string summary = std::string(T(modes[s.display_mode])) + "  \xc2\xb7  " + res + "  \xc2\xb7  " +
                          std::to_string(s.render_percent) + T("% scale") + "  \xc2\xb7  " + fps;
    if (!ui.message.empty() && ImGui::GetTime() < ui.message_until) summary = ui.message;
    const float bw = ImGui::GetFontSize() * 14, bh = 55 * ImGui::GetFontSize() / 18.0f;
    const float summary_w = w - bw - 2.6f * pad;
    const ImVec2 ts = ImGui::CalcTextSize(summary.c_str(), nullptr, false, summary_w);
    d->PushClipRect(ImVec2(o.x + x + pad, o.y + y),
                    ImVec2(o.x + x + pad + summary_w, o.y + y + h), true);
    d->AddText(g_font, ImGui::GetFontSize(), ImVec2(o.x + x + pad, o.y + y + std::max(0.0f, (h - ts.y) * 0.5f)),
               summary == ui.message ? kAccent : kDim, summary.c_str(), nullptr, summary_w);
    d->PopClipRect();

    ImGui::SetCursorPos(ImVec2(x + w - bw - pad, y + (h - bh) * 0.5f));
    PlayButton(ui, false, bw);
}

void CreateTarget() {
    ID3D11Texture2D* back = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    g_dev->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
}

bool CreateDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want, 2, D3D11_SDK_VERSION,
                                               &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, want, 2, D3D11_SDK_VERSION, &sd,
                                           &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) return false;
    CreateTarget();
    return true;
}

}  // namespace

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp && IsZoomed(hwnd)) {
                auto& rect = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0];
                const UINT dpi = GetDpiForWindow(hwnd);
                const int pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int x = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + pad;
                const int y = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + pad;
                InflateRect(&rect, -x, -y);
            }
            return 0;
        case WM_NCACTIVATE:
            return DefWindowProcW(hwnd, msg, wp, -1);
        case WM_NCHITTEST: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &point);
            if (!IsZoomed(hwnd)) {
                RECT rect{};
                GetClientRect(hwnd, &rect);
                const int edge = MulDiv(6, GetDpiForWindow(hwnd), 96);
                const bool left = point.x < edge, right = point.x >= rect.right - edge;
                if (point.y < edge) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (point.y >= rect.bottom - edge) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
            }
            return PtInRect(&g_caption, point) ? HTCAPTION : HTCLIENT;
        }
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                g_resize_w = LOWORD(lp);
                g_resize_h = HIWORD(lp);
            }
            return 0;
        case WM_SETTINGCHANGE:
            RefreshMotionPreference();
            break;
        case WM_MOUSEWHEEL:
            g_wheel_seen = GET_WHEEL_DELTA_WPARAM(wp);
            break;
        case WM_GETMINMAXINFO: {
            UINT dpi = GetDpiForWindow(hwnd);
            if (!dpi) dpi = 96;
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            mm->ptMinTrackSize = {LONG(960 * dpi / 96), LONG(640 * dpi / 96)};
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wp & 0xfff0) == SC_KEYMENU) return 0;  // no Alt menu
            break;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    RefreshMotionPreference();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);

    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WndProc, 0, 0, inst};
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"IndyPort";
    RegisterClassExW(&wc);
    float scale = float(GetDpiForSystem()) / 96.0f;
    int w = int(1240 * scale), h = int(800 * scale);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min<int>(w, wa.right - wa.left);
    h = std::min<int>(h, wa.bottom - wa.top);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"IndyPort (PC)", WS_OVERLAPPEDWINDOW,
                                wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h,
                                nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    // Keep the system's window shadow and corners, with a neutral outline.
    using DwmSet = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
        if (auto set = reinterpret_cast<DwmSet>(GetProcAddress(dwm, "DwmSetWindowAttribute"))) {
            const BOOL dark = TRUE;
            const COLORREF border = RGB(54, 43, 39);
            set(hwnd, 20, &dark, sizeof(dark));    // DWMWA_USE_IMMERSIVE_DARK_MODE
            set(hwnd, 34, &border, sizeof(border)); // DWMWA_BORDER_COLOR
        }
        FreeLibrary(dwm);
    }
    if (!CreateDevice(hwnd)) {
        MessageBoxW(hwnd, L"Direct3D 11 is not available.", L"IndyPort", MB_ICONERROR);
        return 1;
    }
    g_banner = LoadResourceImage(101);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    LoadFonts(scale);
    ApplyTheme(scale);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);

    Ui ui;
    SetLanguage(ui.s.language);
    ui.game = CheckGame(ui.s.game_path);  // its messages in the chosen language
    RemoveOldFiles(ExeDir());             // left by an update
    if (ui.s.update_check) StartUpdateCheck(true);
    UpdateKeyIcons(ui.s);  // a pack missing or from another build
    ui.window = hwnd;
    Log("IndyPort %s, game: %s (%s)", kVersion, ui.game.what.c_str(), ui.game.where.c_str());
    // INDY_LAUNCHER_PAGE=0..6 opens a page at once (screenshots)
    if (const char* pg = std::getenv("INDY_LAUNCHER_PAGE"); pg && *pg >= '0' && *pg <= '6') ui.page = Page(*pg - '0');
    LoadModes(ui);
    bool quit = false;
    double checked = 0;
    double page_opened = 0;
    while (!quit) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) quit = true;
        }
        if (quit) break;
        SDL_PumpEvents();
        if (IsIconic(hwnd)) {
            Sleep(50);
            continue;
        }
        if (g_resize_w && g_resize_h) {
            if (g_rtv) g_rtv->Release();
            g_rtv = nullptr;
            g_swap->ResizeBuffers(0, g_resize_w, g_resize_h, DXGI_FORMAT_UNKNOWN, 0);
            g_resize_w = g_resize_h = 0;
            CreateTarget();
        }

        // the controller only moves the launcher while it is the window in front (never while the game plays)
        bool front = GetForegroundWindow() == hwnd && !g_game_running;
        if (front) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // a key binding waiting for its key takes every key, Escape included
        bool capturing = ui.capture >= 0;
        PollCapture(ui);
        if (ui.page != Page::Controls) ui.capture = -1;
        // pages with LB / RB, Home with B or Escape, Play with Start
        bool popup = capturing || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
        int count = int(Page::Count), p = int(ui.page);
        if (!capturing && ImGui::IsKeyPressed(ImGuiKey_GamepadL1)) ui.page = Page((p + count - 1) % count);
        if (!capturing && ImGui::IsKeyPressed(ImGuiKey_GamepadR1)) ui.page = Page((p + 1) % count);
        if (!popup && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight) || ImGui::IsKeyPressed(ImGuiKey_Escape)))
            ui.page = Page::Home;
        if (front && !popup && ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false) &&
            ui.game.state == GameFiles::Ready)
            Play(ui.window, ui.s.close_on_play, ui.game.release);
        if (ImGui::GetTime() > checked + 2) {
            ui.saves = ListSaves();
            ui.game = CheckGame(ui.s.game_path);
            checked = ImGui::GetTime();
        }

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("launcher", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PushFont(g_font);
        float fs = ImGui::GetFontSize();
        float bar_h = fs * 4.4f;
        const float top_h = fs * 2.9f;
        TopBar(ui, io.DisplaySize.x, top_h);

        // a new page puts the focus on its first control (Home: on Play), shown at once, so the first A or Enter
        // presses it
        bool new_page = int(ui.page) != ui.shown;
        ui.shown = int(ui.page);
        if (new_page) page_opened = ImGui::GetTime();
        const bool home = ui.page == Page::Home;
        const float page_h = io.DisplaySize.y - top_h - (home ? 0 : bar_h);
        float pad = fs * 2.2f;
        ImGui::SetCursorPos(ImVec2(0, top_h));
        ImGui::BeginChild("page", ImVec2(io.DisplaySize.x, page_h));
        if (new_page) {
            ImGui::SetScrollY(0);
            ImGui::SetWindowFocus();
            if (!home) ImGui::SetKeyboardFocusHere();
            ImGui::GetCurrentContext()->NavDisableHighlight = home;
        }
        const float reveal = g_motion ? EaseOut(float(ImGui::GetTime() - page_opened) / 0.28f) : 1.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.72f + reveal * 0.28f);
        if (!home) ImGui::Indent(pad);
        ImGui::SetCursorPosY(home ? 0 : pad * 0.8f);
        g_col = pad + fs * 13;
        ImGui::PushItemWidth(ControlWidth());
        switch (ui.page) {
            case Page::Home: PageHome(ui, page_h, page_opened, new_page); break;
            case Page::Graphics: PageGraphics(ui); break;
            case Page::Game: PageGame(ui); break;
            case Page::Controls: PageControls(ui); break;
            case Page::Saves: PageSaves(ui); break;
            case Page::Advanced: PageAdvanced(ui); break;
            case Page::About: PageAbout(ui); break;
            default: break;
        }
        ImGui::PopItemWidth();
        if (!home) {
            ImGui::Dummy(ImVec2(0, pad));
            ImGui::Unindent(pad);
        }
        ImGui::PopStyleVar();
        ImGui::EndChild();

        if (!home) BottomBar(ui, 0, top_h + page_h, io.DisplaySize.x, bar_h);
        ImGui::PopFont();
        ImGui::End();

        // settings take effect when they change: the game reads the file at its start
        if (!(ui.s == ui.saved)) {
            SaveSettings(ui.s);
            ui.saved = ui.s;
            UpdateKeyIcons(ui.s);
        }
        // an update is in place: the new launcher takes over
        if (std::lock_guard l(g_update.lock); g_update.phase == UpdateState::Done) {
            g_update.phase = UpdateState::Idle;
            fs::path exe = ExeDir() / "IndyPort.exe";
            std::wstring cmd = L"\"" + exe.wstring() + L"\"";
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, ExeDir().c_str(), &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
        }

        ImGui::Render();
        const float clear[4] = {20 / 255.0f, 17 / 255.0f, 15 / 255.0f, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_banner.srv) g_banner.srv->Release();
    if (g_rtv) g_rtv->Release();
    g_swap->Release();
    g_ctx->Release();
    g_dev->Release();
    DestroyWindow(hwnd);
    SDL_Quit();
    CoUninitialize();
    return 0;
}
