// Translations of the game's text that the original release does not have (the setting `translation`, "tr":
// Turkish). The game runs in English; the files it reads its text from are given in the translation instead
// (GameInfo::overlay), and its font gets the letters the language needs.
//
// Text: translations\<name>\<path> beside the exe, UTF-8, at the path the file has on Z: (gameinfo\tips.txt,
// gameinfo\strings\strings.str...). Each is turned into the game's one byte encoding once, into
// hdd\translation\1\<name>\<Z folder>\, and read from there.
//
// Font (Turkish): the font file interfc\indy.mbf holds five sizes of one font, each a white DXT5 texture and a table
// of 255 glyphs (UV rectangle and metrics). Its Latin-1 set has Ç Ö Ü ç ö ü but no Ğ İ Ş ğ ı ş. Those six are made
// from the player's own file: G and g get a breve (the tilde of Ñ / ñ, bent), I and the small-capital i a dot (one of
// the two of Ï / ï), S and s the cedilla of Ç / ç; they are drawn over the empty boxes of the control characters
// (never shown) and the glyphs point at them. The font's lowercase letters are small capitals, so its own i has no
// dot: that is ı, and i gets the dotted one. In the files, as Windows-1254 has them: Ğ D0, ğ F0, İ DD, ı FD, Ş DE,
// ş FE; i stays 'i', as the files' keys ([MoveIndy], M01_SriLanka_01) need it.
// Nothing of the game is shipped: the patched copy is made beside the original, in hdd\translation.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/log.h"

namespace fs = std::filesystem;

namespace kernel {
bool ReadGameFile(const std::string& xbox_path, std::vector<uint8_t>& out);  // kernel.h
}

namespace game {

std::string g_translation;  // the setting `translation`: "" (the game's own text) or "tr"

namespace {

std::mutex g_lock;

bool ReadAll(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

bool WriteAll(const fs::path& p, const std::vector<uint8_t>& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}

// made already and newer than what it is made from
bool Fresh(const fs::path& made, const fs::path& from) {
    std::error_code ec, ec2;
    auto m = fs::last_write_time(made, ec);
    auto f = fs::last_write_time(from, ec2);
    return !ec && !ec2 && m >= f;
}

// ---- text: UTF-8 into the game's bytes

std::vector<uint8_t> Encode(const std::vector<uint8_t>& in) {
    std::vector<uint8_t> out;
    out.reserve(in.size());
    size_t i = 0;
    if (in.size() >= 3 && in[0] == 0xEF && in[1] == 0xBB && in[2] == 0xBF) i = 3;  // a BOM
    while (i < in.size()) {
        uint32_t c = in[i];
        int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (n > 1) {
            c &= 0x3F >> (n - 1);
            for (int k = 1; k < n && i + size_t(k) < in.size(); k++) c = (c << 6) | (in[i + size_t(k)] & 0x3F);
        }
        i += size_t(n);
        switch (c) {
            case 0x11E: out.push_back(0xD0); continue;  // Ğ
            case 0x11F: out.push_back(0xF0); continue;  // ğ
            case 0x130: out.push_back(0xDD); continue;  // İ
            case 0x131: out.push_back(0xFD); continue;  // ı: the font's own i
            case 0x15E: out.push_back(0xDE); continue;  // Ş
            case 0x15F: out.push_back(0xFE); continue;  // ş
            case 0x2018: case 0x2019: out.push_back('\''); continue;
            case 0x201C: case 0x201D: out.push_back('"'); continue;
            case 0x2013: case 0x2014: out.push_back('-'); continue;
            case 0x2026: out.insert(out.end(), {'.', '.', '.'}); continue;
            case '\n':  // the game's files end lines with CR LF
                if (out.empty() || out.back() != '\r') out.push_back('\r');
                out.push_back('\n');
                continue;
        }
        out.push_back(c < 0x100 ? uint8_t(c) : uint8_t('?'));
    }
    return out;
}

// ---- the font

constexpr char kFontName[] = "BankGothic Lt BT";
constexpr char kMade[] = "3";  // the way the files are made: a change here makes them again

struct Rect {
    float u0, v0, u1, v1;  // in texels
};

struct Font {
    uint8_t* file = nullptr;
    int w = 0, h = 0;
    uint8_t* data = nullptr;  // DXT5, level 0
    uint8_t* table = nullptr;  // 255 glyphs of 24 bytes, from character 1
    std::vector<uint8_t> a;    // the alpha (the colour is white throughout)

    uint8_t* Glyph(int c) { return table + (c - 1) * 24; }
    Rect Get(int c) {
        float f[4];
        std::memcpy(f, Glyph(c), 16);
        return {f[0] * w, f[1] * h, f[2] * w, f[3] * h};
    }
    void Set(int c, Rect r) {
        float f[4] = {r.u0 / w, r.v0 / h, r.u1 / w, r.v1 / h};
        std::memcpy(Glyph(c), f, 16);
    }
    int A(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h ? a[size_t(y) * w + x] : 0; }
};

// a glyph's texels: its rectangle out to whole texels
struct Img {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<uint8_t> p;
    uint8_t Get(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h ? p[size_t(y) * w + x] : 0; }
    void Max(int x, int y, int v) {
        if (x >= 0 && y >= 0 && x < w && y < h) p[size_t(y) * w + x] = uint8_t(std::max<int>(p[size_t(y) * w + x], v));
    }
};

Img Crop(const Font& f, Rect r) {
    Img g;
    g.x0 = int(std::floor(r.u0));
    g.y0 = int(std::floor(r.v0));
    g.w = int(std::ceil(r.u1)) - g.x0;
    g.h = int(std::ceil(r.v1)) - g.y0;
    g.p.resize(size_t(g.w) * g.h);
    for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w; x++) g.p[size_t(y) * g.w + x] = uint8_t(f.A(g.x0 + x, g.y0 + y));
    return g;
}

std::vector<int> Body(const Img& g) {  // the rows with ink
    std::vector<int> rows;
    for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w; x++)
            if (g.Get(x, y) > 40) {
                rows.push_back(y);
                break;
            }
    return rows;
}

// the ink's centre across the top (or bottom) quarter of the body
double EdgeCentre(const Img& g, bool top) {
    std::vector<int> b = Body(g);
    if (b.empty()) return g.w / 2.0;
    size_t n = std::max<size_t>(2, b.size() / 4);
    n = std::min(n, b.size());
    double s = 0, wsum = 0;
    for (size_t k = 0; k < n; k++) {
        int y = top ? b[k] : b[b.size() - 1 - k];
        for (int x = 0; x < g.w; x++) {
            s += double(x) * g.Get(x, y);
            wsum += g.Get(x, y);
        }
    }
    return wsum ? s / wsum : g.w / 2.0;
}

struct Px {
    int x, y, v;
};

// the accent of glyph acc: its ink above (or below) the body of base, and acc's body centre at that edge
std::vector<Px> Accent(Font& f, int base, int acc, bool top, double* centre) {
    Img b = Crop(f, f.Get(base)), a = Crop(f, f.Get(acc));
    std::vector<int> br = Body(b);
    std::vector<Px> m;
    if (br.empty()) return m;
    int y0 = top ? 0 : br.back() + 1, y1 = top ? br.front() : a.h;
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < a.w; x++)
            if (int v = a.Get(x, y)) m.push_back({x, y, v});
    *centre = EdgeCentre(a, top);
    return m;
}

double InkCentre(const std::vector<Px>& m) {
    double s = 0, w = 0;
    for (const Px& p : m) {
        s += double(p.x) * p.v;
        w += p.v;
    }
    return w ? s / w : 0;
}

// one dot of a diaeresis, where the pair's middle was
std::vector<Px> OneDot(const std::vector<Px>& m) {
    if (m.empty()) return m;
    int lo = m[0].x, hi = m[0].x;
    for (const Px& p : m) {
        lo = std::min(lo, p.x);
        hi = std::max(hi, p.x);
    }
    double mid = (lo + hi) / 2.0;
    std::vector<Px> left;
    for (const Px& p : m)
        if (p.x < mid) left.push_back(p);
    int shift = int(std::lround(InkCentre(m) - InkCentre(left)));
    for (Px& p : left) p.x += shift;
    return left;
}

// a breve in the place of a tilde: the lower half of a ring as thick as the tilde's stroke, slanted as the font
std::vector<Px> Breve(const std::vector<Px>& tilde) {
    std::vector<Px> out;
    if (tilde.empty()) return out;
    int x0 = tilde[0].x, x1 = x0, y0 = tilde[0].y, y1 = y0;
    double ink = 0;
    for (const Px& p : tilde) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
        ink += p.v / 255.0;
    }
    double th = std::max(1.0, ink / (x1 - x0 + 1));
    double rx = (x1 - x0 + 1) * 0.8 / 2, ry = (y1 - y0 + 1) + 0.5;
    double cx = (x0 + x1 + 1) / 2.0, top = y0 - 0.3, slant = 0.2;
    for (int y = y0 - 1; y <= y1 + 1; y++)
        for (int x = int(cx - rx) - 3; x <= int(cx + rx) + 3; x++) {
            int cov = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    double py = y + (sy + 0.5) / 4;
                    double px = x + (sx + 0.5) / 4 - (top + ry - py) * slant;
                    double qx = px - cx, qy = py - top;
                    if (qy < 0) continue;
                    double dist = (1 - std::hypot(qx / rx, qy / ry)) * std::min(rx, ry);
                    if (dist >= 0 && dist <= th) cov++;
                }
            if (cov) out.push_back({x, y, std::min(255, cov * 255 / 16)});
        }
    return out;
}

// base's texels with the accent added, its edge centre where the accent's glyph had its own
Img Put(Font& f, int base, const std::vector<Px>& m, double centre, bool top) {
    Img g = Crop(f, f.Get(base));
    int shift = int(std::lround(EdgeCentre(g, top) - centre));
    for (const Px& p : m) g.Max(p.x + shift, p.y, p.v);
    return g;
}

uint8_t Pal(const uint8_t* b, int i) {
    int a0 = b[0], a1 = b[1];
    if (i == 0) return uint8_t(a0);
    if (i == 1) return uint8_t(a1);
    if (a0 > a1) return uint8_t(((8 - i) * a0 + (i - 1) * a1) / 7);
    if (i == 6) return 0;
    if (i == 7) return 255;
    return uint8_t(((6 - i) * a0 + (i - 1) * a1) / 5);
}

void DecodeAlpha(Font& f) {
    f.a.assign(size_t(f.w) * f.h, 0);
    int bw = f.w / 4;
    for (int by = 0; by < f.h / 4; by++)
        for (int bx = 0; bx < bw; bx++) {
            const uint8_t* b = f.data + (size_t(by) * bw + bx) * 16;
            uint64_t bits = 0;
            for (int k = 0; k < 6; k++) bits |= uint64_t(b[2 + k]) << (8 * k);
            for (int i = 0; i < 16; i++) f.a[size_t(by * 4 + i / 4) * f.w + bx * 4 + i % 4] = Pal(b, int((bits >> (3 * i)) & 7));
        }
}

// the alpha of the blocks over [x0, x1) x [y0, y1) again from f.a; their colour stays (white)
void EncodeAlpha(Font& f, int x0, int y0, int x1, int y1) {
    int bw = f.w / 4;
    for (int by = std::max(0, y0 / 4); by <= std::min(f.h / 4 - 1, (y1 - 1) / 4); by++)
        for (int bx = std::max(0, x0 / 4); bx <= std::min(bw - 1, (x1 - 1) / 4); bx++) {
            uint8_t* b = f.data + (size_t(by) * bw + bx) * 16;
            int v[16], lo = 255, hi = 0;
            for (int i = 0; i < 16; i++) {
                v[i] = f.A(bx * 4 + i % 4, by * 4 + i / 4);
                lo = std::min(lo, v[i]);
                hi = std::max(hi, v[i]);
            }
            b[0] = uint8_t(hi);
            b[1] = uint8_t(lo);
            if (hi == lo && hi < 255) b[0] = uint8_t(hi + 1);  // eight steps, index 0 or 1 hold it
            uint64_t bits = 0;
            for (int i = 0; i < 16; i++) {
                int best = 0, err = 1 << 30;
                for (int k = 0; k < 8; k++) {
                    int e = std::abs(Pal(b, k) - v[i]);
                    if (e < err) {
                        err = e;
                        best = k;
                    }
                }
                bits |= uint64_t(best) << (3 * i);
            }
            for (int k = 0; k < 6; k++) b[2 + k] = uint8_t(bits >> (8 * k));
            // the colour white: an empty block's is black, which the new ink would take (a white block of the
            // font has white and black, its ink on white)
            b[8] = b[9] = b[10] = b[11] = 0xFF;
            b[12] = b[13] = b[14] = b[15] = 0;
        }
}

bool Unused(int c) { return (c >= 1 && c < 0x20) || (c >= 0x7F && c < 0xA0); }

// the six letters into one size of the font; false leaves it as it was
bool AddLetters(Font& f) {
    DecodeAlpha(f);
    struct New {
        int byte, base;
        Img img;
    };
    std::vector<New> add;
    double c = 0;
    std::vector<Px> m;
    m = Accent(f, 'N', 0xD1, true, &c);
    add.push_back({0xD0, 'G', Put(f, 'G', Breve(m), c, true)});  // Ğ
    m = Accent(f, 'n', 0xF1, true, &c);
    add.push_back({0xF0, 'g', Put(f, 'g', Breve(m), c, true)});  // ğ
    m = Accent(f, 'I', 0xCF, true, &c);
    add.push_back({0xDD, 'I', Put(f, 'I', OneDot(m), c, true)});  // İ
    m = Accent(f, 'i', 0xEF, true, &c);
    add.push_back({'i', 'i', Put(f, 'i', OneDot(m), c, true)});  // i, dotted; ı is the font's i
    std::memcpy(f.Glyph(0xFD), f.Glyph('i'), 22);
    m = Accent(f, 'C', 0xC7, false, &c);
    add.push_back({0xDE, 'S', Put(f, 'S', m, c, false)});  // Ş
    m = Accent(f, 'c', 0xE7, false, &c);
    add.push_back({0xFE, 's', Put(f, 's', m, c, false)});  // ş

    // over the boxes from character 1 on, left to right in its row
    Img first = Crop(f, f.Get(1));
    int x = first.x0 + 1, y = first.y0, row = 0;
    std::vector<int> at;
    for (const New& n : add) {
        at.push_back(x);
        x += n.img.w + 2;
        row = std::max(row, n.img.h);
    }
    int x0 = first.x0, x1 = x, y1 = y + row;
    if (x1 > f.w || y1 > f.h) return false;
    for (int ch = 1; ch < 256; ch++) {  // only never shown characters there
        Rect r = f.Get(ch);
        bool apart = r.u1 <= x0 || r.u0 >= x1 || r.v1 <= y || r.v0 >= y1;
        if (!apart && !Unused(ch)) return false;
    }
    for (int yy = y; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++) f.a[size_t(yy) * f.w + xx] = 0;
    for (size_t k = 0; k < add.size(); k++) {
        const New& n = add[k];
        int dx = at[k] - n.img.x0, dy = y - n.img.y0;
        for (int yy = 0; yy < n.img.h; yy++)
            for (int xx = 0; xx < n.img.w; xx++)
                f.a[size_t(y + yy) * f.w + at[k] + xx] = n.img.Get(xx, yy);
        Rect r = f.Get(n.base);
        f.Set(n.byte, {r.u0 + dx, r.v0 + dy, r.u1 + dx, r.v1 + dy});
        std::memcpy(f.Glyph(n.byte) + 16, f.Glyph(n.base) + 16, 6);  // the base letter's metrics
    }
    EncodeAlpha(f, x0, y, x1, y1);
    return true;
}

// the font file with the six letters in each size; false when it is not the font file this knows
bool PatchFont(std::vector<uint8_t>& file) {
    int sizes = 0;
    const size_t name = sizeof(kFontName);  // with its zero
    for (size_t i = 0; i + name + 32 <= file.size(); i++) {
        if (std::memcmp(&file[i], kFontName, name) != 0) continue;
        uint8_t* n = &file[i + name];
        uint32_t w, h, size;
        std::memcpy(&w, n + 20, 4);
        std::memcpy(&h, n + 24, 4);
        std::memcpy(&size, n + 28, 4);
        Font f;
        f.w = int(w);
        f.h = int(h);
        f.data = n + 32;
        f.table = f.data + size + 12;
        if (w < 64 || h < 64 || w > 4096 || h > 4096 || size != w * h ||
            size_t(f.table - file.data()) + 255 * 24 > file.size())
            return false;
        Rect r = f.Get('A');
        if (!(r.u0 >= 0 && r.u1 > r.u0 && r.u1 <= f.w && r.v1 > r.v0 && r.v1 <= f.h)) return false;
        if (!AddLetters(f)) return false;
        sizes++;
        i = size_t(f.table - file.data()) + 255 * 24 - 1;
    }
    return sizes > 0;
}

// ---- where things are

// the path the game names under the disc (D:) or the Z: cache, lower case: "interfc\\indy.mbf"; empty elsewhere
std::string GamePath(const std::string& device) {
    std::string low = device;
    std::replace(low.begin(), low.end(), '/', '\\');
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    for (const char* dev : {"\\device\\cdrom0\\", "\\device\\harddisk0\\partition5\\"}) {
        size_t n = std::strlen(dev);
        if (low.compare(0, n, dev) == 0) return low.substr(n);
    }
    return {};
}

uint64_t Fnv(const std::vector<uint8_t>& data) {
    uint64_t h = 14695981039346656037ull;
    for (uint8_t b : data) h = (h ^ b) * 1099511628211ull;
    return h;
}

// the translation's text in the game's encoding, made again when the translation is newer
std::string MadeText(const fs::path& out, const fs::path& from) {
    if (Fresh(out, from)) return out.string();
    std::vector<uint8_t> data;
    if (!ReadAll(from, data) || !WriteAll(out, Encode(data))) return {};
    LOGR("translation: made %s", out.string().c_str());
    return out.string();
}

// the font with the letters it lacks, one per font file the game has (the USA and the Europe files differ)
std::string MadeFont(const fs::path& dir, const std::string& device, const std::string& host) {
    std::vector<uint8_t> data;
    if (host.empty() ? !kernel::ReadGameFile(device, data) : !ReadAll(host, data)) return {};
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx", (unsigned long long)Fnv(data));
    fs::path out = dir / name / "indy.mbf";
    std::error_code ec;
    if (fs::is_regular_file(out, ec)) return out.string();
    if (!PatchFont(data)) {
        LOGR("translation: %s is not the font this knows, left as it is", device.c_str());
        return {};
    }
    if (!WriteAll(out, data)) return {};
    LOGR("translation: made %s", out.string().c_str());
    return out.string();
}

// the font inside a level's archive (pak\\res_*.pak, each holds a copy of interfc\\indy.mbf): the bytes the patch
// changes, as spans of the file
std::shared_ptr<const app::ReadPatch> MakePakPatch(const std::string& device, const std::string& host) {
    std::vector<uint8_t> data;
    if (host.empty() ? !kernel::ReadGameFile(device, data) : !ReadAll(host, data)) return nullptr;
    const uint8_t* name = reinterpret_cast<const uint8_t*>(kFontName);
    auto at = std::search(data.begin(), data.end(), std::boyer_moore_horspool_searcher(name, name + sizeof(kFontName)));
    if (at == data.end()) return nullptr;
    // the five sizes follow each other, 1.5 MB in all
    size_t from = size_t(at - data.begin()), to = std::min(data.size(), from + (4u << 20));
    std::vector<uint8_t> font(data.begin() + from, data.begin() + to);
    if (!PatchFont(font)) {
        LOGR("translation: the font in %s is not the one this knows, left as it is", device.c_str());
        return nullptr;
    }
    auto patch = std::make_shared<app::ReadPatch>();
    for (size_t i = 0; i < font.size();) {
        if (font[i] == data[from + i]) {
            i++;
            continue;
        }
        size_t e = i + 1, same = 0;  // a span runs on over short stretches of unchanged bytes
        for (size_t j = e; j < font.size() && same < 32; j++) {
            if (font[j] != data[from + j]) e = j + 1, same = 0;
            else same++;
        }
        patch->push_back({from + i, std::vector<uint8_t>(font.begin() + i, font.begin() + e)});
        i = e;
    }
    size_t bytes = 0;
    for (auto& sp : *patch) bytes += sp.second.size();
    LOGR("translation: the font in %s, %zu bytes in %zu places", device.c_str(), bytes, patch->size());
    return patch;
}

}  // namespace

// GameInfo::read_patch: the font's new letters in the archives the game reads it from
std::shared_ptr<const app::ReadPatch> ReadPatch(const std::string& device, const std::string& host) {
    if (g_translation != "tr") return nullptr;
    std::string rel = GamePath(device);
    if (rel.size() < 4 || rel.compare(0, 4, "pak\\") != 0 || rel.compare(rel.size() - 4, 4, ".pak") != 0) return nullptr;
    std::lock_guard l(g_lock);
    static std::map<std::string, std::shared_ptr<const app::ReadPatch>> made;  // one per archive and run
    auto it = made.find(rel);
    if (it == made.end()) it = made.emplace(rel, MakePakPatch(device, host)).first;
    return it->second;
}

// GameInfo::overlay: the file the game reads in place of one on the disc or the Z: cache
std::string Overlay(const std::string& device, const std::string& host) {
    if (g_translation.empty()) return {};
    std::string rel = GamePath(device);
    if (rel.empty()) return {};
    std::lock_guard l(g_lock);
    // made once into the hard disk folder (a new kMade makes them all again)
    fs::path made = app::ExeDir() / "hdd" / "translation" / kMade / g_translation;
    if (rel == "interfc\\indy.mbf") return g_translation == "tr" ? MadeFont(made / "font", device, host) : std::string();
    // other languages' files have names of their own (strings_fra.str), so a name is the English file
    fs::path text = app::ExeDir() / "translations" / g_translation / rel;
    std::error_code ec;
    if (!fs::is_regular_file(text, ec)) return {};
    return MadeText(made / "text" / rel, text);
}

}  // namespace game
