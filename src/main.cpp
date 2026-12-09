#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

#include "natives.h"

namespace {

struct Track {
    std::wstring path;
    std::string title;
    std::string artist;
};

struct Settings {
    std::string station = "Self Radio";
    int keyToggle = VK_END;
    int keyNext = VK_NEXT;
    int keyPrev = VK_PRIOR;
    int keyUp = VK_ADD;
    int keyDown = VK_SUBTRACT;
    float volume = 0.8f;
    bool shuffle = true;
    bool radioOffPlays = false;
    bool rename = true;
    bool showName = false;
    float textY = 0.235f;
    float textGap = 0.0253f;
    float textSize = 0.029f;
    int menuMs = 2600;
};

struct Line {
    int tex = -1;
    float aspect = 1.0f;
};

HMODULE g_module;
std::wstring g_dir;
Settings g_cfg;
ma_engine g_engine;
bool g_engineOk;
ma_sound g_sound;
bool g_loaded;
std::vector<Track> g_tracks;
std::vector<int> g_order;
int g_pos = -1;
bool g_on;
bool g_playing;
bool g_wasOff;
bool g_wasInCar;
bool g_wasOurs;
int g_lastIndex = -2;
int g_prevIdx = -2;
Line g_nameLine;
Line g_titleLine;
Line g_artistLine;
int g_linesFor = -1;
float g_menuAlpha;
DWORD g_menuTick;
std::vector<int> g_menuKeys;
ULONG_PTR g_gdi;
Gdiplus::PrivateFontCollection* g_fonts;
CLSID g_png;
bool g_pngOk;
int g_imageCount;
std::atomic<bool> g_cfgReady{false};
volatile LONG g_pending[5];
DWORD g_lastScan;
size_t g_scanSig;
int g_lastTimer;
DWORD g_timerSeen;
std::mt19937 g_rng{std::random_device{}()};

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
    return w;
}

void log(const std::string& s) {
    logLine(("SelfRadio: " + s).c_str());
}

std::wstring iniPath() { return g_dir + L"settings.ini"; }

std::string readIni(const wchar_t* key, const wchar_t* def) {
    wchar_t buf[512];
    GetPrivateProfileStringW(L"radio", key, def, buf, 512, iniPath().c_str());
    return utf8(buf);
}

int parseKey(std::string s, int def) {
    s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
    std::string l = s;
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (l.empty()) return def;
    if (l.rfind("0x", 0) == 0) return int(strtol(l.c_str(), nullptr, 16));
    if (l.size() == 1 && std::isalnum(static_cast<unsigned char>(l[0]))) return std::toupper(static_cast<unsigned char>(l[0]));
    if (l[0] == 'f' && l.size() <= 3 && std::isdigit(static_cast<unsigned char>(l[1]))) {
        int n = atoi(l.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    struct Named { const char* name; int vk; };
    static const Named names[] = {
        {"insert", VK_INSERT}, {"delete", VK_DELETE}, {"home", VK_HOME}, {"end", VK_END},
        {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT}, {"num+", VK_ADD}, {"num-", VK_SUBTRACT},
        {"num*", VK_MULTIPLY}, {"num/", VK_DIVIDE}, {"num0", VK_NUMPAD0}, {"num1", VK_NUMPAD1},
        {"num2", VK_NUMPAD2}, {"num3", VK_NUMPAD3}, {"num4", VK_NUMPAD4}, {"num5", VK_NUMPAD5},
        {"num6", VK_NUMPAD6}, {"num7", VK_NUMPAD7}, {"num8", VK_NUMPAD8}, {"num9", VK_NUMPAD9},
        {"pause", VK_PAUSE}, {"scrolllock", VK_SCROLL}, {"none", 0},
    };
    for (const auto& n : names)
        if (l == n.name) return n.vk;
    return def;
}

void writeDefaultIni() {
    if (GetFileAttributesW(iniPath().c_str()) != INVALID_FILE_ATTRIBUTES) return;
    const char* text =
        "[radio]\r\n"
        "; Put your songs in the music folder next to this file (.mp3, .wav or .flac).\r\n"
        "station = Self Radio\r\n"
        "\r\n"
        "; Self Radio sits in the car radio list. Set this to 1 to also play it when the radio is turned off.\r\n"
        "play_when_radio_off = 0\r\n"
        "\r\n"
        "toggle_key = End\r\n"
        "next_key = PageDown\r\n"
        "previous_key = PageUp\r\n"
        "volume_up_key = Num+\r\n"
        "volume_down_key = Num-\r\n"
        "\r\n"
        "volume = 80\r\n"
        "shuffle = 1\r\n"

        "\r\n"
        "; Where the song name sits under the radio list (0 is the top of the screen, 1 the bottom).\r\n"
        "text_y = 0.235\r\n"
        "text_gap = 0.0253\r\n"
        "text_size = 0.029\r\n"
        "show_station_name = 0\r\n"
;
    FILE* f = _wfopen(iniPath().c_str(), L"wb");
    if (!f) return;
    fwrite(text, 1, strlen(text), f);
    fclose(f);
}

void loadSettings() {
    writeDefaultIni();
    g_cfg.station = readIni(L"station", L"Self Radio");
    g_cfg.radioOffPlays = readIni(L"play_when_radio_off", L"0") != "0";
    g_cfg.rename = readIni(L"rename_station", L"1") != "0";
    g_cfg.keyToggle = parseKey(readIni(L"toggle_key", L"End"), VK_END);
    g_cfg.keyNext = parseKey(readIni(L"next_key", L"PageDown"), VK_NEXT);
    g_cfg.keyPrev = parseKey(readIni(L"previous_key", L"PageUp"), VK_PRIOR);
    g_cfg.keyUp = parseKey(readIni(L"volume_up_key", L"Num+"), VK_ADD);
    g_cfg.keyDown = parseKey(readIni(L"volume_down_key", L"Num-"), VK_SUBTRACT);
    g_cfg.volume = std::clamp(atoi(readIni(L"volume", L"80").c_str()), 0, 100) / 100.0f;
    g_cfg.shuffle = readIni(L"shuffle", L"1") != "0";
    g_cfg.textY = float(atof(readIni(L"text_y", L"0.235").c_str()));
    g_cfg.textGap = float(atof(readIni(L"text_gap", L"0.0253").c_str()));
    g_cfg.textSize = float(atof(readIni(L"text_size", L"0.029").c_str()));
    g_cfg.showName = readIni(L"show_station_name", L"0") != "0";
    g_cfg.menuMs = std::clamp(atoi(readIni(L"radio_list_ms", L"2600").c_str()), 500, 20000);
}

int keyByName(std::string l) {
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    l.erase(std::remove(l.begin(), l.end(), ' '), l.end());
    if (l.empty() || l == "none") return 0;
    if (l.size() == 1 && std::isalnum(static_cast<unsigned char>(l[0]))) return std::toupper(static_cast<unsigned char>(l[0]));
    if (l[0] == 'f' && l.size() <= 3 && std::isdigit(static_cast<unsigned char>(l[1]))) return VK_F1 + atoi(l.c_str() + 1) - 1;
    struct Named { const char* name; int vk; };
    static const Named names[] = {
        {"tab", VK_TAB}, {"shift", VK_SHIFT}, {"ctrl", VK_CONTROL}, {"control", VK_CONTROL}, {"alt", VK_MENU},
        {"space", VK_SPACE}, {"enter", VK_RETURN}, {"capslock", VK_CAPITAL}, {"backspace", VK_BACK},
        {"up", VK_UP}, {"down", VK_DOWN}, {"left", VK_LEFT}, {"right", VK_RIGHT},
        {"mouse1", VK_LBUTTON}, {"mouse2", VK_RBUTTON}, {"mouse3", VK_MBUTTON}, {"mouse4", VK_XBUTTON1}, {"mouse5", VK_XBUTTON2},
    };
    for (const auto& n : names)
        if (l == n.name) return n.vk;
    return 0;
}

void loadMenuKeys() {
    std::string value = readIni(L"radio_menu_keys", L"");
    if (value.empty()) {
        FILE* f = _wfopen((g_dir + L"..\\..\\controls.ini").c_str(), L"rb");
        if (f) {
            char buf[512];
            while (fgets(buf, sizeof(buf), f)) {
                std::string ln = buf;
                size_t eq = ln.find('=');
                if (eq == std::string::npos || ln[0] == ';') continue;
                std::string k = ln.substr(0, eq);
                k.erase(std::remove_if(k.begin(), k.end(), ::isspace), k.end());
                if (k != "radio_wheel" && k != "weapon_wheel" && k != "cover") continue;
                std::string v = ln.substr(eq + 1);
                size_t sc = v.find(';');
                if (sc != std::string::npos) v.resize(sc);
                value += (value.empty() ? "" : ",") + v;
            }
            fclose(f);
        }
    }
    if (value.find_first_not_of(" \t\r\n,") == std::string::npos) value = "Q,E,TAB";
    else value += ",Q,E";
    g_menuKeys.clear();
    size_t start = 0;
    while (start <= value.size()) {
        size_t comma = value.find(',', start);
        if (comma == std::string::npos) comma = value.size();
        std::string part = value.substr(start, comma - start);
        part.erase(std::remove_if(part.begin(), part.end(), [](unsigned char c) { return std::isspace(c); }), part.end());
        if (int vk = keyByName(part)) g_menuKeys.push_back(vk);
        start = comma + 1;
    }
}

void saveVolume() {
    wchar_t buf[16];
    swprintf(buf, 16, L"%d", int(g_cfg.volume * 100.0f + 0.5f));
    WritePrivateProfileStringW(L"radio", L"volume", buf, iniPath().c_str());
}

std::string latin1(const unsigned char* p, size_t n) {
    std::wstring w;
    for (size_t i = 0; i < n; ++i) w += wchar_t(p[i]);
    return utf8(w);
}

std::string decodeText(const unsigned char* p, size_t n) {
    if (n < 1) return {};
    unsigned char enc = p[0];
    ++p;
    --n;
    std::string out;
    if (enc == 0) {
        out = latin1(p, n);
    } else if (enc == 3) {
        out.assign(reinterpret_cast<const char*>(p), n);
    } else {
        bool big = enc == 2;
        size_t i = 0;
        if (enc == 1 && n >= 2) {
            if (p[0] == 0xFE && p[1] == 0xFF) big = true;
            i = 2;
        }
        std::wstring w;
        for (; i + 1 < n; i += 2) w += wchar_t(big ? (p[i] << 8) | p[i + 1] : p[i] | (p[i + 1] << 8));
        out = utf8(w);
    }
    while (!out.empty() && (out.back() == '\0' || out.back() == ' ')) out.pop_back();
    size_t z = out.find('\0');
    if (z != std::string::npos) out.resize(z);
    return out;
}

void readTags(Track& t) {
    FILE* f = _wfopen(t.path.c_str(), L"rb");
    if (f) {
        unsigned char h[10];
        if (fread(h, 1, 10, f) == 10 && h[0] == 'I' && h[1] == 'D' && h[2] == '3' && h[3] >= 2 && h[3] <= 4) {
            const int ver = h[3];
            const size_t size = (h[6] & 0x7F) << 21 | (h[7] & 0x7F) << 14 | (h[8] & 0x7F) << 7 | (h[9] & 0x7F);
            std::vector<unsigned char> tag(std::min<size_t>(size, 1 << 20));
            tag.resize(fread(tag.data(), 1, tag.size(), f));
            size_t i = 0;
            const size_t head = ver == 2 ? 6 : 10;
            while (i + head <= tag.size()) {
                std::string id(reinterpret_cast<char*>(&tag[i]), ver == 2 ? 3 : 4);
                if (id[0] == '\0') break;
                size_t len;
                if (ver == 2) len = tag[i + 3] << 16 | tag[i + 4] << 8 | tag[i + 5];
                else if (ver == 4) len = (tag[i + 4] & 0x7F) << 21 | (tag[i + 5] & 0x7F) << 14 | (tag[i + 6] & 0x7F) << 7 | (tag[i + 7] & 0x7F);
                else len = size_t(tag[i + 4]) << 24 | tag[i + 5] << 16 | tag[i + 6] << 8 | tag[i + 7];
                i += head;
                if (len == 0 || i + len > tag.size()) break;
                if (id == "TIT2" || id == "TT2") t.title = decodeText(&tag[i], len);
                if (id == "TPE1" || id == "TP1") t.artist = decodeText(&tag[i], len);
                i += len;
            }
        }
        fclose(f);
    }
    if (t.title.empty()) {
        std::wstring name = t.path.substr(t.path.find_last_of(L"\\/") + 1);
        name = name.substr(0, name.find_last_of(L'.'));
        size_t dash = name.find(L" - ");
        if (dash != std::wstring::npos) {
            if (t.artist.empty()) t.artist = utf8(name.substr(dash + 3));
            name = name.substr(0, dash);
        }
        t.title = utf8(name);
    }
}

bool audioFile(const std::wstring& name) {
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = name.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
    return ext == L".mp3" || ext == L".wav" || ext == L".flac";
}

void listFiles(const std::wstring& dir, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = d.cFileName;
        if (n == L"." || n == L"..") continue;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) listFiles(dir + n + L"\\", out);
        else if (audioFile(n)) out.push_back(dir + n);
    } while (FindNextFileW(h, &d));
    FindClose(h);
}

void reshuffle(int keepFirst) {
    g_order.resize(g_tracks.size());
    for (size_t i = 0; i < g_order.size(); ++i) g_order[i] = int(i);
    if (g_cfg.shuffle) std::shuffle(g_order.begin(), g_order.end(), g_rng);
    if (keepFirst >= 0) {
        auto it = std::find(g_order.begin(), g_order.end(), keepFirst);
        if (it != g_order.end()) std::iter_swap(g_order.begin(), it);
    }
}

void scanMusic(bool force) {
    DWORD now = GetTickCount();
    if (!force && now - g_lastScan < 5000) return;
    g_lastScan = now;
    std::vector<std::wstring> files;
    listFiles(g_dir + L"music\\", files);
    std::sort(files.begin(), files.end());
    size_t sig = files.size();
    for (const auto& f : files) sig = sig * 131 + std::hash<std::wstring>{}(f);
    if (!force && sig == g_scanSig) return;
    g_scanSig = sig;
    std::wstring current = g_pos >= 0 && g_pos < int(g_order.size()) ? g_tracks[g_order[g_pos]].path : L"";
    g_tracks.clear();
    for (const auto& f : files) {
        Track t;
        t.path = f;
        readTags(t);
        g_tracks.push_back(t);
    }
    int keep = -1;
    for (size_t i = 0; i < g_tracks.size(); ++i)
        if (g_tracks[i].path == current) keep = int(i);
    reshuffle(keep);
    g_pos = keep >= 0 ? 0 : -1;
    if (keep < 0 && g_loaded) {
        ma_sound_uninit(&g_sound);
        g_loaded = false;
    }
    log(std::to_string(g_tracks.size()) + " songs in the music folder");
}

std::string upper(const std::string& s) {
    std::wstring w = wide(s);
    CharUpperBuffW(w.data(), DWORD(w.size()));
    return utf8(w);
}

bool openTrack(int pos) {
    if (g_tracks.empty()) return false;
    if (g_loaded) {
        ma_sound_uninit(&g_sound);
        g_loaded = false;
    }
    for (size_t tries = 0; tries < g_tracks.size(); ++tries) {
        if (pos >= int(g_order.size())) {
            reshuffle(-1);
            pos = 0;
        }
        if (pos < 0) pos = int(g_order.size()) - 1;
        const Track& t = g_tracks[g_order[pos]];
        ma_result r = ma_sound_init_from_file_w(&g_engine, t.path.c_str(), MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, nullptr, &g_sound);
        if (r == MA_SUCCESS) {
            g_loaded = true;
            g_pos = pos;
            ma_sound_set_volume(&g_sound, g_cfg.volume);
            return true;
        }
        log("could not open " + utf8(t.path));
        ++pos;
    }
    return false;
}

float g_fade;
bool g_started;

void applyFade(float target, float ms) {
    if (!g_loaded) return;
    ma_sound_set_fade_in_milliseconds(&g_sound, -1.0f, target, ma_uint64(ms));
    g_fade = target;
}

void startAt(int pos, bool randomPoint) {
    if (!openTrack(pos)) return;
    ma_sound_set_fade_in_milliseconds(&g_sound, g_fade, g_fade, 1);
    if (randomPoint) {
        ma_uint64 len = 0;
        if (ma_sound_get_length_in_pcm_frames(&g_sound, &len) == MA_SUCCESS && len > 0)
            ma_sound_seek_to_pcm_frame(&g_sound, ma_uint64(std::uniform_real_distribution<double>(0.05, 0.7)(g_rng) * double(len)));
    }
    if (g_playing) ma_sound_start(&g_sound);
}

void setRunning(bool run) {
    if (!g_engineOk || run == g_playing) return;
    g_playing = run;
    if (run) {
        if (!g_loaded) {
            startAt(g_pos < 0 ? 0 : g_pos, !g_started);
            g_started = true;
        } else {
            ma_sound_start(&g_sound);
        }
    } else if (g_loaded) {
        ma_sound_stop(&g_sound);
    }
}

void step(int dir) {
    if (g_tracks.empty()) return;
    startAt(g_pos < 0 ? 0 : g_pos + dir, false);
}

void setVolume(float v) {
    g_cfg.volume = std::clamp(v, 0.0f, 1.0f);
    if (g_loaded) ma_sound_set_volume(&g_sound, g_cfg.volume);
    saveVolume();
    showNotification((g_cfg.station + " volume " + std::to_string(int(g_cfg.volume * 100.0f + 0.5f)) + "%").c_str());
}

bool gameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

bool gamePaused() {
    int t = MISC::GET_GAME_TIMER();
    DWORD now = GetTickCount();
    if (t != g_lastTimer) {
        g_lastTimer = t;
        g_timerSeen = now;
        return false;
    }
    return now - g_timerSeen > 300;
}

const uint32_t kStationKey = 0x9615CE53;
std::atomic<int> g_unlock{0};

bool readSelf(const void* at, void* out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), at, out, n, &got) && got == n;
}

bool writeSelf(void* at, const void* data, size_t n) {
    DWORD old = 0;
    if (!VirtualProtect(at, n, PAGE_READWRITE, &old)) return false;
    SIZE_T put = 0;
    BOOL ok = WriteProcessMemory(GetCurrentProcess(), at, data, n, &put);
    DWORD back = 0;
    VirtualProtect(at, n, old, &back);
    return ok && put == n;
}

unsigned char* g_imageBase;
size_t g_imageSize;

bool inside(const unsigned char* p, const unsigned char* base, size_t n) {
    return base && p + 32 > base && p < base + n;
}

template <typename F>
void scanMemory(const std::vector<unsigned char>& pat, F&& hit) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    unsigned char* p = static_cast<unsigned char*>(si.lpMinimumApplicationAddress);
    unsigned char* end = static_cast<unsigned char*>(si.lpMaximumApplicationAddress);
    std::vector<unsigned char> buf;
    const size_t chunk = 8u << 20;
    std::boyer_moore_horspool_searcher<std::vector<unsigned char>::const_iterator> searcher(pat.begin(), pat.end());
    MEMORY_BASIC_INFORMATION mbi;
    while (p < end && VirtualQuery(p, &mbi, sizeof(mbi)) == sizeof(mbi)) {
        unsigned char* base = static_cast<unsigned char*>(mbi.BaseAddress);
        unsigned char* next = base + mbi.RegionSize;
        const DWORD prot = mbi.Protect & 0xFF;
        const bool readable = mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
                              !(mbi.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE)) &&
                              (prot == PAGE_READWRITE || prot == PAGE_READONLY || prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READWRITE);
        if (readable) {
            for (unsigned char* at = base; at < next; at += chunk) {
                size_t n = std::min<size_t>(chunk + pat.size() - 1, size_t(next - at));
                buf.resize(n);
                if (!readSelf(at, buf.data(), n)) continue;
                auto it = buf.cbegin();
                while ((it = std::search(it, buf.cend(), searcher)) != buf.cend()) {
                    unsigned char* found = at + (it - buf.cbegin());
                    if (!inside(found, buf.data(), buf.capacity()) && !inside(found, pat.data(), pat.size()) &&
                        !inside(found, g_imageBase, g_imageSize))
                        hit(found);
                    ++it;
                }
            }
        }
        p = next;
    }
}

int renameStation();

DWORD WINAPI unlockStation(LPVOID) {
    const unsigned char mixed[] = {0x45, 0x45, 0xF5, 0xFF, 0xFF, 0x55, 0x55, 0x55, 0x06, 0x9B, 0x40, 0xC3, 0xA5, 0x00, 0x55, 0x55};
    std::vector<unsigned char> pat;
    for (size_t i = 2; i < sizeof(mixed); ++i) pat.push_back(mixed[i] ^ 0x55);
    while (!g_cfgReady.load()) Sleep(250);
    const DWORD began = GetTickCount();
    for (int tries = 0; tries < 300 && g_unlock.load() == 0; ++tries) {
        int found = 0;
        scanMemory(pat, [&](unsigned char* at) {
            unsigned char head[2];
            if (!readSelf(at - 2, head, 2) || head[0] != 0x10) return;
            if (head[1] == 0x00) {
                ++found;
                return;
            }
            if (head[1] != 0x10) return;
            const unsigned char flag = 0x00;
            if (writeSelf(at - 1, &flag, 1)) ++found;
        });
        if (found > 0) {
            g_unlock = 1;
            log("station unlocked in " + std::to_string(found) + " place(s) after " + std::to_string((GetTickCount() - began) / 1000) + " s");
            break;
        }
        Sleep(2000);
    }
    if (g_unlock.load() == 0) {
        g_unlock = -1;
        log("the game's hidden station was not found in memory");
        return 0;
    }
    if (!g_cfg.rename) return 0;
    for (int tries = 0; tries < 40; ++tries) {
        if (renameStation() > 0) break;
        Sleep(15000);
    }
    return 0;
}

int renameStation() {
    if (g_cfg.station.empty() || g_cfg.station.size() > 12) return -1;
    const char mixed[] = {0x18, 0x30, 0x31, 0x3C, 0x34, 0x75, 0x05, 0x39, 0x34, 0x2C, 0x30, 0x27};
    std::vector<unsigned char> pat;
    for (char c : mixed) pat.push_back(static_cast<unsigned char>(c ^ 0x55));
    pat.push_back(0);
    std::vector<unsigned char> to(13, 0);
    std::copy(g_cfg.station.begin(), g_cfg.station.end(), to.begin());
    int n = 0;
    scanMemory(pat, [&](unsigned char* at) {
        if (writeSelf(at, to.data(), to.size())) ++n;
    });
    if (n > 0) log("renamed the station in " + std::to_string(n) + " place(s)");
    return n;
}

bool radioIsOff(int idx) {
    if (idx < 0 || idx == 255) return true;
    int n = AUDIO::GET_NUM_UNLOCKED_RADIO_STATIONS();
    return n > 0 && idx >= n;
}

typedef BOOL (*PadFn)(VhPad*);

HWND g_window;

BOOL CALLBACK pickWindow(HWND h, LPARAM best) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    RECT r;
    if (!GetClientRect(h, &r)) return TRUE;
    auto* b = reinterpret_cast<std::pair<HWND, long>*>(best);
    long area = (r.right - r.left) * (r.bottom - r.top);
    if (area > b->second) *b = {h, area};
    return TRUE;
}

float windowAspect() {
    static DWORD at;
    static float aspect = 16.0f / 9.0f;
    DWORD now = GetTickCount();
    if (at == 0 || now - at > 2000) {
        at = now;
        std::pair<HWND, long> best{nullptr, 0};
        EnumWindows(pickWindow, reinterpret_cast<LPARAM>(&best));
        RECT r;
        if (best.first && GetClientRect(best.first, &r) && r.bottom > 0) aspect = float(r.right) / float(r.bottom);
    }
    return aspect;
}

void startText() {
    Gdiplus::GdiplusStartupInput in;
    if (Gdiplus::GdiplusStartup(&g_gdi, &in, nullptr) != Gdiplus::Ok) return;
    UINT n = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&n, &size);
    if (size) {
        std::vector<unsigned char> buf(size);
        auto* list = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
        Gdiplus::GetImageEncoders(n, size, list);
        for (UINT i = 0; i < n; ++i)
            if (wcscmp(list[i].MimeType, L"image/png") == 0) {
                g_png = list[i].Clsid;
                g_pngOk = true;
            }
    }
    g_fonts = new Gdiplus::PrivateFontCollection();
    g_fonts->AddFontFile((g_dir + L"font.ttf").c_str());
    std::wstring cache = g_dir + L"cache\\";
    CreateDirectoryW(cache.c_str(), nullptr);
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((cache + L"*.png").c_str(), &d);
    if (h != INVALID_HANDLE_VALUE) {
        do DeleteFileW((cache + d.cFileName).c_str());
        while (FindNextFileW(h, &d));
        FindClose(h);
    }
}

Line makeLine(const std::string& text, float px) {
    Line out;
    if (text.empty() || !g_pngOk) return out;
    std::wstring w = wide(text);
    std::unique_ptr<Gdiplus::Font> font;
    Gdiplus::FontFamily family;
    int found = 0;
    if (g_fonts && g_fonts->GetFamilyCount() > 0) g_fonts->GetFamilies(1, &family, &found);
    if (found) font = std::make_unique<Gdiplus::Font>(&family, px, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    else font = std::make_unique<Gdiplus::Font>(L"Arial Narrow", px, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
    fmt.SetFormatFlags(fmt.GetFormatFlags() | Gdiplus::StringFormatFlagsMeasureTrailingSpaces | Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::Bitmap probe(1, 1, PixelFormat32bppARGB);
    Gdiplus::Graphics pg(&probe);
    pg.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    Gdiplus::RectF box;
    pg.MeasureString(w.c_str(), -1, font.get(), Gdiplus::PointF(0, 0), &fmt, &box);
    const int pad = int(px * 0.3f);
    const int width = std::max(1, int(box.Width + 0.999f) + pad * 2);
    const int height = int(px * 1.3f) + pad;
    Gdiplus::Bitmap bmp(width, height, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    const float top = (height - box.Height) * 0.5f;
    const float drop = px * 0.05f;
    Gdiplus::SolidBrush shade(Gdiplus::Color(150, 0, 0, 0));
    Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
    g.DrawString(w.c_str(), -1, font.get(), Gdiplus::PointF(float(pad) + drop, top + drop), &fmt, &shade);
    g.DrawString(w.c_str(), -1, font.get(), Gdiplus::PointF(float(pad), top), &fmt, &white);
    std::wstring file = g_dir + L"cache\\" + std::to_wstring(++g_imageCount) + L".png";
    if (bmp.Save(file.c_str(), &g_png, nullptr) != Gdiplus::Ok) return out;
    out.tex = createTexture(utf8(file).c_str());
    out.aspect = float(width) / float(height);
    return out;
}

void buildLines() {
    if (g_linesFor == g_pos) return;
    g_linesFor = g_pos;
    if (g_pos < 0 || g_pos >= int(g_order.size())) {
        g_titleLine = g_artistLine = Line();
        return;
    }
    const Track& t = g_tracks[g_order[g_pos]];
    g_titleLine = makeLine(upper(t.title), 72.0f);
    g_artistLine = makeLine(upper(t.artist), 72.0f);
    if (g_cfg.showName && g_nameLine.tex < 0) g_nameLine = makeLine(upper(g_cfg.station), 72.0f);
}

void drawLine(const Line& l, float centerY, float h, float alpha) {
    if (l.tex < 0) return;
    const float w = h * l.aspect / windowAspect();
    drawImage(l.tex, 0.5f - w * 0.5f, centerY - h * 0.5f, w, h, alpha);
}

DWORD g_lastRadioInput;
DWORD g_closeAsked;
WORD g_lastPad;
std::vector<bool> g_keyWas;
bool g_closeKeyWas;

bool menuShowing() {
    return g_lastRadioInput && GetTickCount() - g_lastRadioInput < DWORD(g_cfg.menuMs);
}

void watchRadioInput(bool stationChanged) {
    static PadFn pad = reinterpret_cast<PadFn>(GetProcAddress(GetModuleHandleW(L"ViceHook.dll"), "getPadState"));
    const DWORD now = GetTickCount();
    bool pressed = false;
    bool closing = false;
    if (pad) {
        VhPad p{};
        WORD b = pad(&p) ? p.buttons : 0;
        const WORD fresh = b & ~g_lastPad;
        if (fresh & (0x0004 | 0x0100 | 0x0200)) pressed = true;
        if (fresh & 0x2000) closing = true;
        g_lastPad = b;
    }
    g_keyWas.resize(g_menuKeys.size());
    const bool focused = gameFocused();
    for (size_t i = 0; i < g_menuKeys.size(); ++i) {
        const bool down = focused && (GetAsyncKeyState(g_menuKeys[i]) & 0x8000);
        if (down && !g_keyWas[i]) pressed = true;
        g_keyWas[i] = down;
    }
    const bool closeKey = focused && ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) || (GetAsyncKeyState(VK_BACK) & 0x8000));
    if (closeKey && !g_closeKeyWas) closing = true;
    g_closeKeyWas = closeKey;

    if (stationChanged) {
        g_lastRadioInput = now;
        g_closeAsked = 0;
        return;
    }
    if (closing) {
        g_lastRadioInput = 0;
        g_closeAsked = 0;
        return;
    }
    if (pressed) {
        if (menuShowing()) g_closeAsked = now;
        else g_lastRadioInput = now;
    }
    if (g_closeAsked && now - g_closeAsked > 250) {
        g_lastRadioInput = 0;
        g_closeAsked = 0;
    }
}

void drawSongText(bool show) {
    DWORD now = GetTickCount();
    float dt = g_menuTick ? float(now - g_menuTick) : 0.0f;
    g_menuTick = now;
    if (show) g_menuAlpha = std::min(1.0f, g_menuAlpha + dt / 150.0f);
    else g_menuAlpha = std::max(0.0f, g_menuAlpha - dt / 100.0f);
    if (g_menuAlpha <= 0.0f) return;
    buildLines();
    const float h = g_cfg.textSize * 1.3f;
    float y = g_cfg.textY;
    if (g_cfg.showName) drawLine(g_nameLine, y - g_cfg.textGap * 1.2f, h * 1.2f, g_menuAlpha);
    drawLine(g_titleLine, y, h, g_menuAlpha);
    drawLine(g_artistLine, y + g_cfg.textGap, h, g_menuAlpha);
}

void onKey(DWORD key, WORD, BYTE, BOOL, BOOL alt, BOOL wasDown, BOOL isUp) {
    if (isUp || wasDown || alt) return;
    int k = int(key);
    if (k == 0) return;
    if (k == g_cfg.keyToggle) InterlockedIncrement(&g_pending[0]);
    else if (k == g_cfg.keyNext) InterlockedIncrement(&g_pending[1]);
    else if (k == g_cfg.keyPrev) InterlockedIncrement(&g_pending[2]);
    else if (k == g_cfg.keyUp) InterlockedIncrement(&g_pending[3]);
    else if (k == g_cfg.keyDown) InterlockedIncrement(&g_pending[4]);
}

bool take(int i) { return InterlockedExchange(&g_pending[i], 0) > 0; }

void run() {
    loadSettings();
    loadMenuKeys();
    g_cfgReady = true;
    CreateDirectoryW((g_dir + L"music").c_str(), nullptr);
    ma_engine_config ec = ma_engine_config_init();
    g_engineOk = ma_engine_init(&ec, &g_engine) == MA_SUCCESS;
    if (!g_engineOk) log("no audio device");
    startText();
    scanMusic(true);
    log("ready");
    for (;;) {
        WAIT(0);
        scanMusic(false);
        const Ped me = PLAYER::PLAYER_PED_ID();
        const bool inCar = me.valid() && PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) && AUDIO::DOES_PLAYER_VEH_HAVE_RADIO();
        const int idx = inCar ? AUDIO::GET_PLAYER_RADIO_STATION_INDEX() : -1;
        const uint32_t name = idx >= 0 && idx != 255 ? uint32_t(AUDIO::GET_RADIO_STATION_NAME(idx)) : 0;
        if (inCar && idx != g_lastIndex) {
            char hex[16];
            snprintf(hex, sizeof(hex), "%08X", name);
            log("car radio station index " + std::to_string(idx) + " name " + hex);
        }
        g_lastIndex = inCar ? idx : -2;
        const bool ours = inCar && name == kStationKey;
        const bool off = inCar && radioIsOff(idx);
        if (inCar && ours != g_wasOurs) g_on = ours;
        if (inCar && off && !g_wasOff && g_cfg.radioOffPlays) g_on = true;
        if (inCar && !off && !ours && g_wasOff) g_on = false;
        g_wasOff = off;
        g_wasOurs = ours;
        if (!inCar && g_wasInCar) g_on = false;
        g_wasInCar = inCar;

        if (take(0)) {
            if (!inCar) {
                showNotification((g_cfg.station + " plays in vehicles").c_str());
            } else if (g_tracks.empty()) {
                showNotification((g_cfg.station + ": put songs in mods\\SelfRadio\\music").c_str());
            } else {
                g_on = !g_on;
                if (g_on && !off) showNotification("Pick Self Radio in the radio list so the stations don't play over each other");
            }
        }
        if (take(1) && inCar && g_on) step(1);
        if (take(2) && inCar && g_on) step(-1);
        if (take(3)) setVolume(g_cfg.volume + 0.05f);
        if (take(4)) setVolume(g_cfg.volume - 0.05f);

        const bool running = !g_tracks.empty() && gameFocused() && !gamePaused();
        setRunning(running);
        if (running && !g_loaded) startAt(g_pos < 0 ? 0 : g_pos, false);
        const bool audible = running && g_on && inCar && !CAM::IS_SCREEN_FADED_OUT();
        const float target = audible ? 1.0f : 0.0f;
        if (target != g_fade) applyFade(target, audible ? 600.0f : 350.0f);
        if (g_playing && g_loaded && ma_sound_at_end(&g_sound)) step(1);
        watchRadioInput(inCar && idx != g_prevIdx);
        g_prevIdx = inCar ? idx : -2;
        drawSongText(inCar && ours && !g_tracks.empty() && menuShowing());
    }
}

}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        g_imageBase = reinterpret_cast<unsigned char*>(module);
        auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(module);
        g_imageSize = reinterpret_cast<IMAGE_NT_HEADERS*>(g_imageBase + dos->e_lfanew)->OptionalHeader.SizeOfImage;
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(module, path, MAX_PATH);
        std::wstring p = path;
        g_dir = p.substr(0, p.find_last_of(L"\\/") + 1) + L"SelfRadio\\";
        CreateDirectoryW(g_dir.c_str(), nullptr);
        CloseHandle(CreateThread(nullptr, 0, unlockStation, nullptr, 0, nullptr));
        scriptRegister(module, run);
        keyboardHandlerRegister(onKey);
    } else if (reason == DLL_PROCESS_DETACH) {
        keyboardHandlerUnregister(onKey);
        scriptUnregister(module);
    }
    return TRUE;
}
