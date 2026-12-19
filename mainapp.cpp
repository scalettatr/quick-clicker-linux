// Quick Clicker v1.0 - Linux (X11) sürümü
// C++17 / Xlib + evdev + uinput + Cairo + Pango. Windows sürümüyle aynı arayüz ve özellikler.
//
// Gerekli paketler (Arch / CachyOS):
//   sudo pacman -S --needed base-devel libx11 cairo pango
// Derleme (bash):
//   g++ -O2 -std=c++17 mainapp.cpp -o QuickClicker $(pkg-config --cflags --libs x11 cairo pangocairo) -lpthread
// Girişler /dev/input'tan okunur, tıklamalar /dev/uinput ile gönderilir (X11 ve Wayland).
// Bunun için kullanıcının bu aygıtlara erişim izni olmalıdır.
// Yoğun sistemde gecikmemesi için her derlemeden sonra:
//   sudo setcap cap_sys_nice,cap_ipc_lock+ep ./QuickClicker
// Hepsi tek komutta: bash calistir.sh

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <cairo/cairo.h>
#include <cairo/cairo-xlib.h>
#include <pango/pangocairo.h>

#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <malloc.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

extern char** environ;

// ---------------------------------------------------------------------------
// SÜRÜM & SABİTLER
// ---------------------------------------------------------------------------
static constexpr const wchar_t* APP_NAME = L"Quick Clicker";
static constexpr const wchar_t* APP_FOLDER_NAME = L"Quick Clicker";
static constexpr const wchar_t* APP_VERSION = L"v1.0";
static constexpr const wchar_t* DONATE_URL = L"https://donate.bynogame.com/scaletta74123";
static constexpr const wchar_t* OFFICIAL_URL = L"https://quick-clicker.turkomen74.workers.dev/";

static constexpr int MAX_CPS = 200;
static constexpr int MIN_CPS = 1;
static constexpr int MAX_ACCEL = 100;
static constexpr int MIN_ACCEL = 1;

using COLORREF = uint32_t;
static constexpr COLORREF RGB(int r, int g, int b) { return (COLORREF)(r | (g << 8) | (b << 16)); }

static constexpr COLORREF COL_BG = RGB(8, 8, 8);
static constexpr COLORREF COL_CARD = RGB(18, 18, 18);
static constexpr COLORREF COL_BTN_DARK = RGB(26, 26, 26);
static constexpr COLORREF COL_BTN_HOVER = RGB(37, 37, 37);
static constexpr COLORREF COL_CANCEL_BG = RGB(24, 24, 24);
static constexpr COLORREF COL_CANCEL_HOV = RGB(34, 34, 34);
static constexpr COLORREF COL_TRACK_BG = RGB(74, 77, 80);
static constexpr COLORREF COL_BORDER_DARK = RGB(42, 42, 42);
static constexpr COLORREF COL_MENU_BG = RGB(13, 13, 13);
static constexpr COLORREF COL_MENU_HOV = RGB(28, 28, 28);
static constexpr COLORREF COL_MENU_SEP = RGB(36, 36, 36);
static constexpr COLORREF COL_SOCIAL_BG = RGB(11, 11, 11);
static constexpr COLORREF COL_SOCIAL_BDR = RGB(30, 30, 30);
static constexpr COLORREF COL_SOCIAL_HOV = RGB(16, 16, 16);
static constexpr COLORREF COL_ICON_BOX = RGB(20, 20, 20);
static constexpr COLORREF COL_ACCENT = RGB(58, 58, 255);
static constexpr COLORREF COL_ACCENT_HOV = RGB(83, 83, 255);
static constexpr COLORREF COL_ACCENT_SOFT = RGB(100, 100, 255);
static constexpr COLORREF COL_ACCENT_TEXT = RGB(109, 109, 255);
static constexpr COLORREF COL_DARK_HOVER = RGB(19, 19, 36);
static constexpr COLORREF COL_WHITE = RGB(255, 255, 255);
static constexpr COLORREF COL_MUTED = RGB(102, 102, 102);
static constexpr COLORREF COL_SUBTLE = RGB(138, 138, 138);
static constexpr COLORREF COL_INACTIVE = RGB(119, 119, 119);
static constexpr COLORREF COL_VERSION = RGB(201, 201, 201);
static constexpr COLORREF COL_DESC = RGB(154, 154, 154);

using Clock = std::chrono::steady_clock;
static uint64_t TickMs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}
static int ClampInt(int v, int lo, int hi) { return (v < lo) ? lo : ((v > hi) ? hi : v); }

// ---------------------------------------------------------------------------
// SÜREÇ OPTİMİZASYONU
// ---------------------------------------------------------------------------
static void TuneProcess() {
    setpriority(PRIO_PROCESS, 0, -5); // yetki yoksa sessizce başarısız olur
}
static void TrimMemory() { malloc_trim(0); }

// ---------------------------------------------------------------------------
// DİL SİSTEMİ (TR / EN)
// ---------------------------------------------------------------------------
enum class Lang { TR = 0, EN = 1 };

static Lang DetectSystemLanguage() {
    for (const char* k : { "LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG" }) {
        const char* v = getenv(k);
        if (v && *v) return (v[0] == 't' && v[1] == 'r') ? Lang::TR : Lang::EN;
    }
    return Lang::EN;
}

struct StrPair { const wchar_t* tr; const wchar_t* en; };

static const std::unordered_map<std::string, StrPair>& StringTable() {
    static const std::unordered_map<std::string, StrPair> tbl = {
        { "hold",{ L"BASILI TUT", L"HOLD" } },
        { "toggle",{ L"BAS BIRAK", L"TOGGLE" } },
        { "left_click",{ L"SOL CLICK", L"LEFT CLICK" } },
        { "right_click",{ L"SAG CLICK", L"RIGHT CLICK" } },
        { "left_key_title",{ L"SOL TIK TUSU", L"LEFT CLICK KEY" } },
        { "right_key_title",{ L"SAG TIK TUSU", L"RIGHT CLICK KEY" } },
        { "left_cps",{ L"SOL CPS", L"LEFT CPS" } },
        { "right_cps",{ L"SAG CPS", L"RIGHT CPS" } },
        { "accel",{ L"HIZLANMA", L"ACCELERATION" } },
        { "unset",{ L"ATANMADI", L"NOT SET" } },
        { "press_key",{ L"TUSA BAS...", L"PRESS A KEY..." } },
        { "tray_back",{ L"Aray\u00fcze D\u00f6n", L"Show Window" } },
        { "tray_site",{ L"Resmi Web Siteye Git", L"Visit Official Website" } },
        { "tray_quit",{ L"\u00c7\u0131k", L"Exit" } },
        { "cps_title",{ L"Manuel CPS Giri\u015fi", L"Manual CPS Input" } },
        { "cps_prompt_left",{ L"Sol CPS De\u011feri Girin (1-200)", L"Enter Left CPS Value (1-200)" } },
        { "cps_prompt_right",{ L"Sa\u011f CPS De\u011feri Girin (1-200)", L"Enter Right CPS Value (1-200)" } },
        { "ok",{ L"Tamam", L"OK" } },
        { "cancel",{ L"\u0130ptal", L"Cancel" } },
        { "settings_win",{ L"Ayarlar", L"Settings" } },
        { "settings_title",{ L"AYARLAR", L"SETTINGS" } },
        { "lang_label",{ L"D\u0130L", L"LANGUAGE" } },
        { "file_label",{ L"AYAR DOSYASI", L"SETTINGS FILE" } },
        { "reset_label",{ L"VARSAYILAN AYARLAR", L"DEFAULT SETTINGS" } },
        { "reset_desc",{ L"Bas\u0131l\u0131 Tut \u00b7 Sol F6 \u00b7 Sa\u011f F7 \u00b7 10 CPS", L"Hold \u00b7 Left F6 \u00b7 Right F7 \u00b7 10 CPS" } },
        { "reset_btn",{ L"AYARLARI VARSAYILANA D\u00d6ND\u00dcR", L"RESET SETTINGS TO DEFAULT" } },
        { "reset_done",{ L"Varsay\u0131lan ayarlar uyguland\u0131", L"Default settings applied" } },
        { "social_title",{ L"Sosyal Medyalar", L"Social Media" } },
        { "social_sub",{ L"Sosyal medya hesaplar\u0131m\u0131za ula\u015f.", L"Reach our social media accounts." } },
        { "donate",{ L"\u2665 BA\u011eI\u015e YAP", L"\u2665 DONATE" } },
    };
    return tbl;
}

static std::atomic<int> g_lang{ 0 };

static const wchar_t* T(const char* key) {
    const auto& tbl = StringTable();
    auto it = tbl.find(key);
    if (it == tbl.end()) return L"";
    return (g_lang.load() == static_cast<int>(Lang::EN)) ? it->second.en : it->second.tr;
}

// ---------------------------------------------------------------------------
// METİN YARDIMCILARI (locale'den bağımsız)
// ---------------------------------------------------------------------------
static std::string WToUtf8(const std::wstring& w) {
    std::string o;
    o.reserve(w.size());
    for (wchar_t wc : w) {
        uint32_t c = static_cast<uint32_t>(wc);
        if (c < 0x80) o += static_cast<char>(c);
        else if (c < 0x800) { o += static_cast<char>(0xC0 | (c >> 6)); o += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += static_cast<char>(0xE0 | (c >> 12)); o += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); o += static_cast<char>(0x80 | (c & 0x3F)); }
        else { o += static_cast<char>(0xF0 | (c >> 18)); o += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); o += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); o += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return o;
}

static std::wstring Utf8ToW(const std::string& s) {
    std::wstring o;
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int len = 0;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { ++i; continue; }
        if (i + len > n) break;
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) { ++i; continue; }
        o += static_cast<wchar_t>(cp);
        i += len;
    }
    return o;
}

static bool IsSpaceW(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'\v' || c == L'\f'; }

static std::wstring TrimW(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && IsSpaceW(s[a])) ++a;
    size_t b = s.size();
    while (b > a && IsSpaceW(s[b - 1])) --b;
    return s.substr(a, b - a);
}

static wchar_t LowerCh(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    return c;
}
static wchar_t UpperCh(wchar_t c) {
    if (c >= L'a' && c <= L'z') return c - 32;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    return c;
}
static std::wstring ToLowerW(std::wstring s) { for (auto& ch : s) ch = LowerCh(ch); return s; }
static std::wstring ToUpperW(std::wstring s) { for (auto& ch : s) ch = UpperCh(ch); return s; }

static int ParseIntSafe(const std::wstring& s, int def) {
    if (s.empty()) return def;
    try {
        size_t idx = 0;
        int v = std::stoi(s, &idx);
        return (idx > 0) ? v : def;
    }
    catch (...) {
        return def;
    }
}

// ---------------------------------------------------------------------------
// YOL & DOSYA YARDIMCILARI
// ---------------------------------------------------------------------------
static std::wstring ExeDirectory() {
    char buf[4096] = {};
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return L".";
    std::string p(buf, static_cast<size_t>(n));
    size_t pos = p.find_last_of('/');
    return (pos == std::string::npos) ? L"." : Utf8ToW(p.substr(0, pos));
}

static std::wstring LogoPath(const wchar_t* filename) { return ExeDirectory() + L"/Logos/" + filename; }

static bool FileExistsW(const std::wstring& path) {
    struct stat st;
    return stat(WToUtf8(path).c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

static std::wstring GetAppDataDir() {
    std::string base;
    const char* xdg = getenv("XDG_CONFIG_HOME");
    const char* home = getenv("HOME");
    if (xdg && *xdg) base = xdg;
    else if (home && *home) base = std::string(home) + "/.config";
    else return ExeDirectory();
    mkdir(base.c_str(), 0755);
    std::string dir = base + "/" + WToUtf8(APP_FOLDER_NAME);
    mkdir(dir.c_str(), 0755);
    struct stat st;
    if (stat(dir.c_str(), &st) != 0) return ExeDirectory();
    return Utf8ToW(dir);
}

static void OpenUrlAsync(const wchar_t* url) {
    std::string u = WToUtf8(url);
    std::thread([u]() {
        pid_t pid = 0;
        const char* argv[] = { "xdg-open", u.c_str(), nullptr };
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
        if (posix_spawnp(&pid, "xdg-open", &fa, nullptr, const_cast<char* const*>(argv), environ) == 0) {
            int st = 0;
            waitpid(pid, &st, 0);
        }
        posix_spawn_file_actions_destroy(&fa);
        }).detach();
}

// ---------------------------------------------------------------------------
// AYARLAR (ayarlar.ini) - Windows sürümüyle aynı biçim
// ---------------------------------------------------------------------------
struct AppSettings {
    Lang lang = Lang::TR;
    bool hold_mode = true;
    bool left_enabled = true;
    bool right_enabled = true;
    std::wstring left_key = L"f6";
    std::wstring right_key = L"f7";
    int left_cps = 10;
    int right_cps = 10;
    int left_accel = 100;
    int right_accel = 100;
    bool has_pos = false;
    int win_x = 0;
    int win_y = 0;
};

static void MigrateOldConfig(const std::wstring& config_file) {
    if (FileExistsW(config_file)) return;
    std::vector<std::wstring> candidates;
    const char* xdg = getenv("XDG_CONFIG_HOME");
    const char* home = getenv("HOME");
    std::string base;
    if (xdg && *xdg) base = xdg;
    else if (home && *home) base = std::string(home) + "/.config";
    if (!base.empty()) candidates.push_back(Utf8ToW(base) + L"/turkomen auto clicker/ayarlar.ini");
    candidates.push_back(ExeDirectory() + L"/ayarlar.ini");
    for (const auto& c : candidates) {
        if (FileExistsW(c)) {
            std::ifstream in(WToUtf8(c), std::ios::binary);
            std::ofstream out(WToUtf8(config_file), std::ios::binary | std::ios::trunc);
            if (in && out) out << in.rdbuf();
            return;
        }
    }
}

static bool ReadIniFile(const std::wstring& path, std::unordered_map<std::wstring, std::wstring>& kv) {
    std::ifstream f(WToUtf8(path).c_str(), std::ios::binary);
    if (!f.is_open()) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string raw = ss.str();
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }
    std::wstring content = Utf8ToW(raw);
    std::wstringstream ws(content);
    std::wstring line;
    std::wstring section;
    while (std::getline(ws, line)) {
        line = TrimW(line);
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        if (line.front() == L'[' && line.back() == L']') {
            section = ToLowerW(TrimW(line.substr(1, line.size() - 2)));
            continue;
        }
        if (section != L"ayarlar" && section != L"settings") continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        kv[ToLowerW(TrimW(line.substr(0, eq)))] = TrimW(line.substr(eq + 1));
    }
    return true;
}

static bool WriteIniAtomic(const std::wstring& path, const AppSettings& s) {
    std::wstringstream ws;
    ws << L"[Ayarlar]\n";
    ws << L"surum = " << APP_VERSION << L"\n";
    ws << L"dil = " << (s.lang == Lang::EN ? L"ingilizce" : L"turkce") << L"\n";
    ws << L"mod = " << (s.hold_mode ? L"basili_tut" : L"bas_birak") << L"\n";
    ws << L"sol_aktif = " << (s.left_enabled ? L"aktif" : L"devre_disi") << L"\n";
    ws << L"sag_aktif = " << (s.right_enabled ? L"aktif" : L"devre_disi") << L"\n";
    ws << L"sol_tus = " << s.left_key << L"\n";
    ws << L"sag_tus = " << s.right_key << L"\n";
    ws << L"sol_cps = " << s.left_cps << L"\n";
    ws << L"sag_cps = " << s.right_cps << L"\n";
    ws << L"sol_hizlanma = " << s.left_accel << L"\n";
    ws << L"sag_hizlanma = " << s.right_accel << L"\n";
    ws << L"pencere_x = " << (s.has_pos ? std::to_wstring(s.win_x) : L"") << L"\n";
    ws << L"pencere_y = " << (s.has_pos ? std::to_wstring(s.win_y) : L"") << L"\n";

    std::string utf8 = WToUtf8(ws.str());
    std::string p = WToUtf8(path);
    std::string tmp = p + ".tmp";
    {
        std::ofstream out(tmp.c_str(), std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
        out.flush();
        if (!out.good()) return false;
    }
    if (rename(tmp.c_str(), p.c_str()) != 0) {
        unlink(tmp.c_str());
        std::ofstream out(p.c_str(), std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    }
    return true;
}

static AppSettings LoadAppSettings(const std::wstring& config_file) {
    MigrateOldConfig(config_file);
    AppSettings s;
    std::unordered_map<std::wstring, std::wstring> kv;
    if (!ReadIniFile(config_file, kv)) {
        s.lang = DetectSystemLanguage();
        WriteIniAtomic(config_file, s);
        return s;
    }
    auto get = [&](const wchar_t* k, const wchar_t* def) -> std::wstring {
        auto it = kv.find(k);
        return (it != kv.end()) ? it->second : def;
        };
    std::wstring dl = ToLowerW(get(L"dil", L""));
    if (dl == L"en" || dl == L"english" || dl == L"ingilizce") s.lang = Lang::EN;
    else if (dl == L"tr" || dl == L"turkce" || dl == L"t\u00fcrk\u00e7e" || dl == L"turkish") s.lang = Lang::TR;
    else s.lang = DetectSystemLanguage();

    std::wstring md = ToLowerW(get(L"mod", L"basili_tut"));
    s.hold_mode = (md == L"basili_tut" || md == L"hold");
    std::wstring la = ToLowerW(get(L"sol_aktif", L"aktif"));
    s.left_enabled = (la == L"aktif" || la == L"true");
    std::wstring ra = ToLowerW(get(L"sag_aktif", L"aktif"));
    s.right_enabled = (ra == L"aktif" || ra == L"true");

    s.left_key = ToLowerW(TrimW(get(L"sol_tus", L"f6")));
    s.right_key = ToLowerW(TrimW(get(L"sag_tus", L"f7")));

    s.left_cps = ClampInt(ParseIntSafe(get(L"sol_cps", L"10"), 10), MIN_CPS, MAX_CPS);
    s.right_cps = ClampInt(ParseIntSafe(get(L"sag_cps", L"10"), 10), MIN_CPS, MAX_CPS);
    s.left_accel = ClampInt(ParseIntSafe(get(L"sol_hizlanma", L"100"), 100), MIN_ACCEL, MAX_ACCEL);
    s.right_accel = ClampInt(ParseIntSafe(get(L"sag_hizlanma", L"100"), 100), MIN_ACCEL, MAX_ACCEL);

    std::wstring px = TrimW(get(L"pencere_x", L""));
    std::wstring py = TrimW(get(L"pencere_y", L""));
    if (!px.empty() && !py.empty()) {
        int x = ParseIntSafe(px, INT32_MIN);
        int y = ParseIntSafe(py, INT32_MIN);
        if (x != INT32_MIN && y != INT32_MIN) {
            s.has_pos = true;
            s.win_x = x;
            s.win_y = y;
        }
    }
    if (get(L"surum", L"") != APP_VERSION) WriteIniAtomic(config_file, s);
    return s;
}

// ---------------------------------------------------------------------------
// TUŞ ADI DÖNÜŞÜMLERİ (klavye + fare) - kayıt edilen adlar Windows sürümüyle aynı
// ---------------------------------------------------------------------------
static std::wstring KeycodeToName(Display* d, unsigned kc) {
    switch (static_cast<int>(kc) - 8) { // evdev tarama kodu: yerleşimden bağımsız konum
    case 55: return L"num*";  case 71: return L"num7"; case 72: return L"num8"; case 73: return L"num9";
    case 74: return L"num-";  case 75: return L"num4"; case 76: return L"num5"; case 77: return L"num6";
    case 78: return L"num+";  case 79: return L"num1"; case 80: return L"num2"; case 81: return L"num3";
    case 82: return L"num0";  case 83: return L"num.";  case 98: return L"num/"; case 96: return L"enter";
    case 41: return L"`";  case 12: return L"-";  case 13: return L"=";  case 26: return L"[";
    case 27: return L"]";  case 43: return L"\\"; case 39: return L";";  case 40: return L"'";
    case 51: return L",";  case 52: return L".";  case 53: return L"/";
    default: break;
    }
    KeySym ks = XkbKeycodeToKeysym(d, static_cast<KeyCode>(kc), 0, 0);
    if (ks >= XK_F1 && ks <= XK_F24) return L"f" + std::to_wstring(static_cast<int>(ks - XK_F1) + 1);
    if (ks >= XK_a && ks <= XK_z) return std::wstring(1, static_cast<wchar_t>(L'a' + (ks - XK_a)));
    if (ks >= XK_A && ks <= XK_Z) return std::wstring(1, static_cast<wchar_t>(L'a' + (ks - XK_A)));
    if (ks >= XK_0 && ks <= XK_9) return std::wstring(1, static_cast<wchar_t>(L'0' + (ks - XK_0)));
    switch (ks) {
    case XK_Escape:      return L"esc";
    case XK_space:       return L"space";
    case XK_Return:      return L"enter";
    case XK_Tab:
    case XK_ISO_Left_Tab:return L"tab";
    case XK_BackSpace:   return L"backspace";
    case XK_Caps_Lock:   return L"caps_lock";
    case XK_Shift_L:     return L"shift";
    case XK_Shift_R:     return L"shift_r";
    case XK_Control_L:   return L"ctrl_l";
    case XK_Control_R:   return L"ctrl_r";
    case XK_Alt_L:       return L"alt_l";
    case XK_Alt_R:
    case XK_ISO_Level3_Shift: return L"alt_r";
    case XK_Insert:      return L"insert";
    case XK_Delete:      return L"delete";
    case XK_Home:        return L"home";
    case XK_End:         return L"end";
    case XK_Prior:       return L"page_up";
    case XK_Next:        return L"page_down";
    case XK_Up:          return L"up";
    case XK_Down:        return L"down";
    case XK_Left:        return L"arrow_left";
    case XK_Right:       return L"arrow_right";
    default: break;
    }
    return L"vk_" + std::to_wstring(kc);
}

// Teşhis çıktısı: QC_DEBUG=1 ile açılır
static bool DebugOn() {
    static const bool on = getenv("QC_DEBUG") != nullptr;
    return on;
}

// ---------------------------------------------------------------------------
// HASSAS BEKLEYİCİ & TIKLAMA MOTORU
// ---------------------------------------------------------------------------
static void TryRaiseThreadPriority() {
    sched_param sp{};
    sp.sched_priority = 1;
    static std::atomic<bool> warned{ false };
    // yetki ister: calistir.sh bunu setcap ile verir
    if (sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &sp) != 0) {
        if (!warned.exchange(true))
            fprintf(stderr, "Quick Clicker: yuksek oncelik ALINAMADI (setcap gerekli).\n");
    }
    else if (DebugOn()) fprintf(stderr, "[QC] yuksek oncelik acik\n");
}

class PreciseWaiter {
public:
    void WaitSeconds(double seconds) {
        if (seconds <= 0.0) return;
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        long long ns = static_cast<long long>(seconds * 1e9);
        ts.tv_sec += ns / 1000000000LL;
        ts.tv_nsec += ns % 1000000000LL;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {}
    }
};

// Sanal fare: çekirdek düzeyinde tıklama, her pencere sisteminde geçerli
static const char* VIRTUAL_NAME = "Quick Clicker Virtual Mouse";
static int g_uinput = -1;
static std::mutex g_uinput_mtx;

static void Emit(int type, int code, int value) {
    input_event e{};
    e.type = static_cast<uint16_t>(type);
    e.code = static_cast<uint16_t>(code);
    e.value = value;
    if (write(g_uinput, &e, sizeof(e)) != static_cast<ssize_t>(sizeof(e))) perror("Quick Clicker: uinput");
}

static bool OpenVirtualMouse() {
    g_uinput = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_uinput < 0) return false;
    bool ok = ioctl(g_uinput, UI_SET_EVBIT, EV_KEY) == 0 && ioctl(g_uinput, UI_SET_EVBIT, EV_REL) == 0;
    for (int b : { BTN_LEFT, BTN_RIGHT, BTN_MIDDLE }) ok = ok && ioctl(g_uinput, UI_SET_KEYBIT, b) == 0;
    for (int r : { REL_X, REL_Y }) ok = ok && ioctl(g_uinput, UI_SET_RELBIT, r) == 0;
    uinput_setup us{};
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1234;
    us.id.product = 0x5678;
    snprintf(us.name, sizeof(us.name), "%s", VIRTUAL_NAME);
    ok = ok && ioctl(g_uinput, UI_DEV_SETUP, &us) == 0 && ioctl(g_uinput, UI_DEV_CREATE) == 0;
    if (!ok) { close(g_uinput); g_uinput = -1; }
    return ok;
}

// Ham /dev/input'ta masaüstünün uyguladığı temas sekmesi süzgeci yoktur.
// Bırakma HOLD_MS bekletilir; bu sürede aynı tuş yine basılırsa ikisi de yok sayılır.
// Zamanlar çekirdek olay zamanıdır, sistem yoğunken de doğru kalır.
class ReleaseFilter {
public:
    static constexpr uint64_t HOLD_MS = 100;
    // false: kisa kopmaydi, basma iletilmesin
    bool Press(unsigned code) { return pending_.erase(code) == 0; }
    void Release(unsigned code, uint64_t when) { pending_[code] = when + HOLD_MS; }
    // suresi dolan birakmalar
    std::vector<unsigned> Due(uint64_t now) {
        std::vector<unsigned> out;
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (it->second <= now) { out.push_back(it->first); it = pending_.erase(it); }
            else ++it;
        }
        return out;
    }
    int Timeout(uint64_t now, int longest) const {
        for (const auto& kv : pending_) {
            int left = kv.second > now ? static_cast<int>(kv.second - now) : 0;
            longest = std::min(longest, left);
        }
        return longest;
    }
private:
    std::map<unsigned, uint64_t> pending_;
};

class ClickEngine {
public:
    ClickEngine(bool is_right, std::atomic<int>& cps_ref, std::atomic<int>& accel_ref)
        : is_right_(is_right), cps_(cps_ref), accel_(accel_ref) {
        thread_ = std::thread(&ClickEngine::Run, this);
    }
    ~ClickEngine() { Stop(); }

    void SetActive(bool on) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (on) { ramp_reset_ = true; active_ = true; }
            else { active_ = false; }
            wake_flag_ = true;
        }
        cv_.notify_one();
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            stopped_ = true;
            active_ = false;
            wake_flag_ = true;
        }
        cv_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

private:
    double RampSeconds() const {
        int a = ClampInt(accel_.load(std::memory_order_relaxed), MIN_ACCEL, MAX_ACCEL);
        if (a >= 100) return 0.0;
        return (100 - a) / 99.0 * 5.0;
    }

    static double CurrentCps(double target, double elapsed, double ramp_sec) {
        if (ramp_sec <= 0.0 || elapsed >= ramp_sec) return target;
        if (target <= 1.0) return target;
        return 1.0 + (target - 1.0) * (elapsed / ramp_sec);
    }

    void SendClick(double interval) {
        if (g_uinput < 0) return;
        int btn = is_right_ ? BTN_RIGHT : BTN_LEFT;
        // Oyunların kaçırmaması için düğme kısa süre basılı kalır
        useconds_t hold_us = static_cast<useconds_t>(std::min(0.040, interval * 0.5) * 1e6);
        { std::lock_guard<std::mutex> lk(g_uinput_mtx); Emit(EV_KEY, btn, 1); Emit(EV_SYN, SYN_REPORT, 0); }
        usleep(hold_us);
        { std::lock_guard<std::mutex> lk(g_uinput_mtx); Emit(EV_KEY, btn, 0); Emit(EV_SYN, SYN_REPORT, 0); }
    }

    void Run() {
        TryRaiseThreadPriority();
        prctl(PR_SET_TIMERSLACK, 1UL); // uyku sonrasi gecikme payi ~50 us -> ~0
        PreciseWaiter waiter;

        constexpr double COARSE_WAIT = 0.05;
        double last_interval = 0.0;
        Clock::time_point next_due{};
        Clock::time_point ramp_start{};
        bool ramping = false;
        Clock::time_point last_click{};
        double click_interval = 0.0;
        Clock::time_point stat_start{};
        int stat_count = 0;

        while (true) {
            bool act = false;
            {
                std::unique_lock<std::mutex> lk(mtx_);
                while (!active_ && !stopped_) {
                    ramping = false;
                    last_interval = 0.0;
                    last_click = {}; stat_start = {};
                    cv_.wait(lk);
                }
                if (stopped_) break;
                if (ramp_reset_) {
                    ramp_reset_ = false;
                    last_click = {}; stat_start = {};
                    ramping = false;
                    last_interval = 0.0;
                }
                wake_flag_ = false;
                act = active_;
            }
            if (!act) continue;

            double target = static_cast<double>(ClampInt(cps_.load(std::memory_order_relaxed), MIN_CPS, MAX_CPS));
            auto now = Clock::now();
            if (!ramping) {
                ramping = true;
                ramp_start = now;
                last_interval = 0.0;
            }
            double elapsed = std::chrono::duration<double>(now - ramp_start).count();
            double cur_cps = CurrentCps(target, elapsed, RampSeconds());
            double interval = 1.0 / cur_cps;

            if (interval != last_interval) {
                if (last_interval == 0.0) {
                    next_due = now;
                }
                else {
                    double rem_cur = std::chrono::duration<double>(next_due - now).count();
                    if (rem_cur > interval) {
                        next_due = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(interval));
                    }
                }
                last_interval = interval;
            }

            double remaining = std::chrono::duration<double>(next_due - Clock::now()).count();
            if (remaining > 0.0) {
                waiter.WaitSeconds(remaining > COARSE_WAIT ? COARSE_WAIT : remaining);
                continue;
            }

            auto click_at = Clock::now();
            if (last_click != Clock::time_point{}) {
                double gap = std::chrono::duration<double>(click_at - last_click).count();
                if (gap > std::max(interval, click_interval) + 0.1)
                    fprintf(stderr, "[QC %llu] GECIKME: %s tiklama %d ms gecikti\n",
                        static_cast<unsigned long long>(TickMs() % 10000000), is_right_ ? "sag" : "sol",
                        static_cast<int>((gap - interval) * 1000));
            }
            last_click = click_at;
            click_interval = interval;
            SendClick(interval);
            if (DebugOn()) { // saniyede gercekte kac tik gittigi
                if (stat_start == Clock::time_point{}) { stat_start = click_at; stat_count = 0; }
                else {
                    ++stat_count;
                    double el = std::chrono::duration<double>(click_at - stat_start).count();
                    if (el >= 1.0) {
                        fprintf(stderr, "[QC %llu] %s: hedef=%d gercek=%.1f tik/sn\n",
                            static_cast<unsigned long long>(TickMs() % 10000000), is_right_ ? "sag" : "sol",
                            static_cast<int>(target), stat_count / el);
                        stat_start = click_at; stat_count = 0;
                    }
                }
            }
            next_due += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(interval));

            now = Clock::now();
            if (std::chrono::duration<double>(now - next_due).count() > interval) next_due = now;
        }
    }

    bool is_right_;
    std::atomic<int>& cps_;
    std::atomic<int>& accel_;

    std::mutex mtx_;
    std::condition_variable cv_;
    bool active_ = false;
    bool stopped_ = false;
    bool ramp_reset_ = false;
    bool wake_flag_ = false;
    std::thread thread_;
};

// ---------------------------------------------------------------------------
// ÇİZİM KATMANI (Cairo + Pango) - GDI+ karşılıkları
// ---------------------------------------------------------------------------
struct PointF { float X, Y; };
struct RectF {
    float X, Y, Width, Height;
    bool Contains(PointF p) const { return p.X >= X && p.X < X + Width && p.Y >= Y && p.Y < Y + Height; }
};
enum Align { AL_NEAR = 0, AL_CENTER = 1, AL_FAR = 2 };

static const char* FONT_UI = "Segoe UI,Selawik,Noto Sans,Open Sans,Ubuntu,Cantarell,DejaVu Sans,Sans";
static const char* FONT_SYM = "Segoe UI Symbol,Noto Sans Symbols 2,Noto Sans Symbols,DejaVu Sans,Sans";
static constexpr int W_REGULAR = 400, W_SEMIBOLD = 600, W_BOLD = 700;

static void SetCol(cairo_t* c, COLORREF col, double a = 1.0) {
    cairo_set_source_rgba(c, (col & 255) / 255.0, ((col >> 8) & 255) / 255.0, ((col >> 16) & 255) / 255.0, a);
}

static void RoundPath(cairo_t* c, RectF r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    cairo_new_path(c);
    if (d <= 0.0f) { cairo_rectangle(c, r.X, r.Y, r.Width, r.Height); return; }
    double rr = d / 2.0;
    cairo_new_sub_path(c);
    cairo_arc(c, r.X + rr, r.Y + rr, rr, M_PI, 1.5 * M_PI);
    cairo_arc(c, r.X + r.Width - rr, r.Y + rr, rr, 1.5 * M_PI, 2.0 * M_PI);
    cairo_arc(c, r.X + r.Width - rr, r.Y + r.Height - rr, rr, 0.0, 0.5 * M_PI);
    cairo_arc(c, r.X + rr, r.Y + r.Height - rr, rr, 0.5 * M_PI, M_PI);
    cairo_close_path(c);
}
static void FillRR(cairo_t* c, RectF r, float rad, COLORREF col) { RoundPath(c, r, rad); SetCol(c, col); cairo_fill(c); }
static void StrokeRR(cairo_t* c, RectF r, float rad, COLORREF col, float w = 1.0f) {
    RoundPath(c, r, rad); SetCol(c, col); cairo_set_line_width(c, w); cairo_stroke(c);
}
static void FillRectC(cairo_t* c, float x, float y, float w, float h, COLORREF col) {
    cairo_new_path(c); cairo_rectangle(c, x, y, w, h); SetCol(c, col); cairo_fill(c);
}
static void EllipsePath(cairo_t* c, float x, float y, float w, float h) {
    cairo_new_path(c);
    cairo_save(c);
    cairo_translate(c, x + w / 2.0, y + h / 2.0);
    cairo_scale(c, w / 2.0, h / 2.0);
    cairo_arc(c, 0, 0, 1.0, 0, 2.0 * M_PI);
    cairo_restore(c);
}
static void FillEllipse(cairo_t* c, float x, float y, float w, float h, COLORREF col) {
    EllipsePath(c, x, y, w, h); SetCol(c, col); cairo_fill(c);
}

static double g_dpi = 96.0;
static double PT(double pt) { return pt * g_dpi / 72.0; } // GDI+ UnitPoint -> piksel

static PangoLayout* NewLayout(cairo_t* c, const char* fam, double px, int weight) {
    PangoLayout* L = pango_cairo_create_layout(c);
    static cairo_font_options_t* fo = nullptr;
    if (!fo) { fo = cairo_font_options_create(); cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY); }
    pango_cairo_context_set_font_options(pango_layout_get_context(L), fo);
    PangoFontDescription* fd = pango_font_description_new();
    pango_font_description_set_family(fd, fam);
    pango_font_description_set_weight(fd, static_cast<PangoWeight>(weight));
    pango_font_description_set_absolute_size(fd, px * PANGO_SCALE);
    pango_layout_set_font_description(L, fd);
    pango_font_description_free(fd);
    return L;
}

static double MeasureW(cairo_t* c, const std::wstring& t, const char* fam, double px, int weight) {
    PangoLayout* L = NewLayout(c, fam, px, weight);
    std::string u = WToUtf8(t);
    pango_layout_set_text(L, u.c_str(), -1);
    PangoRectangle ink, lg;
    pango_layout_get_extents(L, &ink, &lg);
    g_object_unref(L);
    return lg.width / static_cast<double>(PANGO_SCALE);
}

static double LineHeight(cairo_t* c, const char* fam, double px, int weight) {
    PangoLayout* L = NewLayout(c, fam, px, weight);
    pango_layout_set_text(L, "Ag", -1);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(L, &w, &h);
    g_object_unref(L);
    return h;
}

static void DrawTextAt(cairo_t* c, const std::wstring& t, float x, float y, const char* fam, double px, int weight, COLORREF col) {
    PangoLayout* L = NewLayout(c, fam, px, weight);
    std::string u = WToUtf8(t);
    pango_layout_set_text(L, u.c_str(), -1);
    SetCol(c, col);
    cairo_move_to(c, x, y);
    pango_cairo_show_layout(c, L);
    g_object_unref(L);
}

static void DrawText(cairo_t* c, const std::wstring& t, RectF r, const char* fam, double px, int weight,
    COLORREF col, Align h, Align v) {
    PangoLayout* L = NewLayout(c, fam, px, weight);
    std::string u = WToUtf8(t);
    pango_layout_set_text(L, u.c_str(), -1);
    pango_layout_set_width(L, static_cast<int>(r.Width * PANGO_SCALE));
    pango_layout_set_height(L, static_cast<int>(r.Height * PANGO_SCALE));
    pango_layout_set_ellipsize(L, PANGO_ELLIPSIZE_END);
    pango_layout_set_wrap(L, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_alignment(L, h == AL_NEAR ? PANGO_ALIGN_LEFT : (h == AL_CENTER ? PANGO_ALIGN_CENTER : PANGO_ALIGN_RIGHT));
    int tw = 0, th = 0;
    pango_layout_get_pixel_size(L, &tw, &th);
    double y = r.Y;
    if (v == AL_CENTER) y = r.Y + (r.Height - th) / 2.0;
    else if (v == AL_FAR) y = r.Y + r.Height - th;
    SetCol(c, col);
    cairo_move_to(c, r.X, y);
    pango_cairo_show_layout(c, L);
    g_object_unref(L);
}

// ---------------------------------------------------------------------------
// X11 ALTYAPISI: global durum, pencere kaydı, olay döngüsü
// ---------------------------------------------------------------------------
struct XGlobals {
    Display* dpy = nullptr;
    int scr = 0;
    Window root = 0;
    Visual* vis = nullptr;
    Atom WM_DELETE, WM_PROTOCOLS, NET_WM_NAME, UTF8, NET_WM_ICON, NET_WM_STATE, NET_STATE_MODAL, NET_STATE_HIDDEN,
        NET_WM_TYPE, TYPE_DIALOG, TYPE_NORMAL, MOTIF, GTK_VARIANT, NET_FRAME_EXTENTS, NET_ACTIVE, WM_STATE,
        XEMBED_INFO, TRAY_OPCODE, TRAY_SEL;
    Cursor hand = 0;
    int dpi = 96;
    int wakefd = -1;
} G;

static std::atomic<bool> g_sigquit{ false };
static void OnSignal(int) { g_sigquit.store(true); if (G.wakefd >= 0) { uint64_t v = 1; ssize_t r = write(G.wakefd, &v, 8); (void)r; } }

static void Wake() {
    if (G.wakefd >= 0) { uint64_t v = 1; ssize_t r = write(G.wakefd, &v, 8); (void)r; }
}

static int S(int px) { return static_cast<int>(std::floor(px * g_dpi / 96.0 + 0.5)); }

static unsigned long PixelOf(COLORREF c) { return ((c & 255) << 16) | (((c >> 8) & 255) << 8) | ((c >> 16) & 255); }

class XWin {
public:
    virtual ~XWin() {}
    virtual void OnEvent(XEvent& e) = 0;
    virtual void Paint(cairo_t* c) = 0;
    virtual bool Deadline(Clock::time_point&) { return false; }
    virtual void OnTimer() {}
    virtual bool Overlay() const { return false; }

    void Invalidate() { dirty.store(true); Wake(); }
    void DoPaint() {
        if (!win || w <= 0 || h <= 0) return;
        cairo_surface_t* s = cairo_xlib_surface_create(G.dpy, win, G.vis, w, h);
        cairo_t* c = cairo_create(s);
        if (Overlay()) XClearWindow(G.dpy, win);
        cairo_push_group(c);
        Paint(c);
        cairo_pop_group_to_source(c);
        cairo_set_operator(c, Overlay() ? CAIRO_OPERATOR_OVER : CAIRO_OPERATOR_SOURCE);
        cairo_paint(c);
        cairo_destroy(c);
        cairo_surface_flush(s);
        cairo_surface_destroy(s);
        XFlush(G.dpy);
    }

    Window win = 0;
    int w = 0, h = 0;
    std::atomic<bool> dirty{ false };
};

static std::map<Window, XWin*> g_wins;
static void RegisterWin(XWin* x) { g_wins[x->win] = x; }
static void UnregisterWin(XWin* x) { if (x->win) g_wins.erase(x->win); }

static void PumpOnce() {
    // 1) kirli pencereleri çiz
    std::vector<Window> ids;
    for (auto& kv : g_wins) ids.push_back(kv.first);
    for (Window id : ids) {
        auto it = g_wins.find(id);
        if (it != g_wins.end() && it->second->dirty.exchange(false)) it->second->DoPaint();
    }
    // 2) bekleme süresi
    int timeout = 1000;
    auto now = Clock::now();
    for (auto& kv : g_wins) {
        Clock::time_point tp;
        if (kv.second->Deadline(tp)) {
            int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(tp - now).count()) + 1;
            timeout = std::min(timeout, std::max(0, ms));
        }
    }
    if (XPending(G.dpy) > 0) timeout = 0;
    struct pollfd pfd[2];
    pfd[0].fd = ConnectionNumber(G.dpy); pfd[0].events = POLLIN; pfd[0].revents = 0;
    pfd[1].fd = G.wakefd; pfd[1].events = POLLIN; pfd[1].revents = 0;
    poll(pfd, 2, timeout);
    if (pfd[1].revents & POLLIN) { uint64_t v; ssize_t r = read(G.wakefd, &v, 8); (void)r; }
    // 3) olaylar
    while (XPending(G.dpy) > 0) {
        XEvent e;
        XNextEvent(G.dpy, &e);
        auto it = g_wins.find(e.xany.window);
        if (it != g_wins.end()) it->second->OnEvent(e);
    }
    // 4) zamanlayıcılar
    now = Clock::now();
    ids.clear();
    for (auto& kv : g_wins) ids.push_back(kv.first);
    for (Window id : ids) {
        auto it = g_wins.find(id);
        if (it == g_wins.end()) continue;
        XWin* x = it->second;
        Clock::time_point tp;
        if (x->Deadline(tp) && tp <= now) x->OnTimer();
    }
}

// Pencere yardımcıları ------------------------------------------------------
enum WinKind { K_MAIN = 0, K_DIALOG = 1, K_POPUP = 2 };

static void SetTitle(Window win, const std::wstring& title) {
    std::string u = WToUtf8(title);
    XChangeProperty(G.dpy, win, G.NET_WM_NAME, G.UTF8, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(u.c_str()), static_cast<int>(u.size()));
    XChangeProperty(G.dpy, win, XA_WM_NAME, G.UTF8, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(u.c_str()), static_cast<int>(u.size()));
}

static Window CreateXWindow(int kind, int x, int y, int w, int h, const std::wstring& title, Window parent) {
    XSetWindowAttributes a{};
    a.background_pixel = PixelOf(COL_BG);
    a.border_pixel = 0;
    a.event_mask = ExposureMask | PointerMotionMask | ButtonPressMask | ButtonReleaseMask | LeaveWindowMask |
        StructureNotifyMask | PropertyChangeMask | KeyPressMask | FocusChangeMask;
    unsigned long vm = CWBackPixel | CWBorderPixel | CWEventMask;
    if (kind == K_POPUP) { a.override_redirect = True; vm |= CWOverrideRedirect; }
    Window win = XCreateWindow(G.dpy, G.root, x, y, w, h, 0, CopyFromParent, InputOutput, CopyFromParent, vm, &a);
    if (kind != K_POPUP) {
        XSizeHints sh{};
        sh.flags = PMinSize | PMaxSize | PPosition | USPosition;
        sh.min_width = sh.max_width = w;
        sh.min_height = sh.max_height = h;
        sh.x = x; sh.y = y;
        XSetWMNormalHints(G.dpy, win, &sh);
        XClassHint ch{ const_cast<char*>("quickclicker"), const_cast<char*>("Quick Clicker") };
        XSetClassHint(G.dpy, win, &ch);
        XWMHints wmh{};
        wmh.flags = InputHint;
        wmh.input = True;
        XSetWMHints(G.dpy, win, &wmh);
        Atom protos[1] = { G.WM_DELETE };
        XSetWMProtocols(G.dpy, win, protos, 1);
        SetTitle(win, title);
        // Maksimize/yeniden boyutlandırma yok (WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU[|MINIMIZEBOX] karşılığı)
        long mh[5] = { 1 | 2, 0, 0, 0, 0 };
        if (kind == K_MAIN) { mh[1] = 4 | 8 | 32; mh[2] = 2 | 8 | 16 | 32; }
        else { mh[1] = 4 | 32; mh[2] = 2 | 8 | 16; }
        XChangeProperty(G.dpy, win, G.MOTIF, G.MOTIF, 32, PropModeReplace, reinterpret_cast<unsigned char*>(mh), 5);
        const char* dark = "dark"; // koyu başlık çubuğu (DwmSetWindowAttribute karşılığı)
        XChangeProperty(G.dpy, win, G.GTK_VARIANT, G.UTF8, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(dark), 4);
        Atom type = (kind == K_DIALOG) ? G.TYPE_DIALOG : G.TYPE_NORMAL;
        XChangeProperty(G.dpy, win, G.NET_WM_TYPE, XA_ATOM, 32, PropModeReplace, reinterpret_cast<unsigned char*>(&type), 1);
        if (kind == K_DIALOG && parent) {
            XSetTransientForHint(G.dpy, win, parent);
            Atom st = G.NET_STATE_MODAL;
            XChangeProperty(G.dpy, win, G.NET_WM_STATE, XA_ATOM, 32, PropModeReplace, reinterpret_cast<unsigned char*>(&st), 1);
        }
    }
    return win;
}

static bool ReadFrameExtents(Window win, int& l, int& r, int& t, int& b) {
    Atom type; int fmt; unsigned long n = 0, after = 0; unsigned char* data = nullptr;
    bool ok = false;
    if (XGetWindowProperty(G.dpy, win, G.NET_FRAME_EXTENTS, 0, 4, False, XA_CARDINAL, &type, &fmt, &n, &after, &data) == Success && data) {
        if (n == 4 && fmt == 32) {
            long* v = reinterpret_cast<long*>(data);
            l = static_cast<int>(v[0]); r = static_cast<int>(v[1]); t = static_cast<int>(v[2]); b = static_cast<int>(v[3]);
            ok = true;
        }
        XFree(data);
    }
    return ok;
}

struct FrameRect { int left, top, right, bottom; };
static FrameRect GetFrameRect(Window win) {
    XWindowAttributes wa{};
    XGetWindowAttributes(G.dpy, win, &wa);
    int cx = 0, cy = 0; Window ch;
    XTranslateCoordinates(G.dpy, win, G.root, 0, 0, &cx, &cy, &ch);
    int l = 0, r = 0, t = 0, b = 0;
    ReadFrameExtents(win, l, r, t, b);
    return { cx - l, cy - t, cx + wa.width + r, cy + wa.height + b };
}

static void SetCursorHand(Window win, bool hand, bool& state) {
    if (hand == state) return;
    state = hand;
    if (hand) XDefineCursor(G.dpy, win, G.hand); else XUndefineCursor(G.dpy, win);
}

static void SendActivate(Window win) {
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = win;
    ev.xclient.message_type = G.NET_ACTIVE;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 1;
    ev.xclient.data.l[1] = CurrentTime;
    XSendEvent(G.dpy, G.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
}

static int g_modal_depth = 0;
struct ModalScope { ModalScope() { ++g_modal_depth; } ~ModalScope() { --g_modal_depth; } };

// ---------------------------------------------------------------------------
// GÖRSEL HAZIRLAMA: PNG/ICO yükleme, şeffaf kenar kırpma, ikonlar
// ---------------------------------------------------------------------------
static cairo_surface_t* ToArgb(cairo_surface_t* src) {
    if (!src || cairo_surface_status(src) != CAIRO_STATUS_SUCCESS) return nullptr;
    int w = cairo_image_surface_get_width(src), h = cairo_image_surface_get_height(src);
    if (w <= 0 || h <= 0) return nullptr;
    cairo_surface_t* d = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* c = cairo_create(d);
    cairo_set_source_surface(c, src, 0, 0);
    cairo_paint(c);
    cairo_destroy(c);
    return d;
}

static cairo_surface_t* CropTransparentEdges(cairo_surface_t* src) {
    if (!src) return nullptr;
    cairo_surface_flush(src);
    int w = cairo_image_surface_get_width(src), h = cairo_image_surface_get_height(src);
    int stride = cairo_image_surface_get_stride(src);
    const unsigned char* base = cairo_image_surface_get_data(src);
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(base + static_cast<size_t>(y) * stride);
        for (int x = 0; x < w; ++x) {
            unsigned alpha = (row[x] >> 24) & 0xFF;
            if (alpha > 6) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY) { minX = 0; minY = 0; maxX = w - 1; maxY = h - 1; }
    else {
        int pad = std::max(2, static_cast<int>(std::round(std::max(w, h) * 0.01)));
        minX = std::max(0, minX - pad);
        minY = std::max(0, minY - pad);
        maxX = std::min(w - 1, maxX + pad);
        maxY = std::min(h - 1, maxY + pad);
    }
    cairo_surface_t* d = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, maxX - minX + 1, maxY - minY + 1);
    cairo_t* c = cairo_create(d);
    cairo_set_source_surface(c, src, -minX, -minY);
    cairo_paint(c);
    cairo_destroy(c);
    return d;
}

struct MemStream { const unsigned char* p; size_t n; size_t pos; };
static cairo_status_t MemRead(void* closure, unsigned char* data, unsigned int length) {
    MemStream* m = static_cast<MemStream*>(closure);
    if (m->pos + length > m->n) return CAIRO_STATUS_READ_ERROR;
    memcpy(data, m->p + m->pos, length);
    m->pos += length;
    return CAIRO_STATUS_SUCCESS;
}

static cairo_surface_t* LoadPngFile(const std::wstring& path) {
    cairo_surface_t* raw = cairo_image_surface_create_from_png(WToUtf8(path).c_str());
    cairo_surface_t* d = ToArgb(raw);
    if (raw) cairo_surface_destroy(raw);
    return d;
}

static cairo_surface_t* LoadIcoFile(const std::wstring& path) {
    std::ifstream f(WToUtf8(path), std::ios::binary);
    if (!f) return nullptr;
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u16 = [&](size_t o) -> unsigned { return o + 2 <= b.size() ? (b[o] | (b[o + 1] << 8)) : 0u; };
    auto u32 = [&](size_t o) -> unsigned { return o + 4 <= b.size() ? (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<unsigned>(b[o + 3]) << 24)) : 0u; };
    if (b.size() < 22 || u16(0) != 0 || u16(2) != 1) return nullptr;
    unsigned count = u16(4);
    struct Ent { int w; unsigned size, off; };
    std::vector<Ent> ents;
    for (unsigned i = 0; i < count && 6 + 16 * (i + 1) <= b.size(); ++i) {
        size_t o = 6 + 16 * i;
        int w = b[o] ? b[o] : 256;
        ents.push_back({ w, u32(o + 8), u32(o + 12) });
    }
    std::sort(ents.begin(), ents.end(), [](const Ent& a, const Ent& c) { return a.w > c.w; });
    for (const auto& e : ents) {
        if (e.off + e.size > b.size() || e.size < 16) continue;
        static const unsigned char PNGSIG[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        if (memcmp(&b[e.off], PNGSIG, 8) == 0) {
            MemStream ms{ &b[e.off], e.size, 0 };
            cairo_surface_t* raw = cairo_image_surface_create_from_png_stream(MemRead, &ms);
            cairo_surface_t* d = ToArgb(raw);
            if (raw) cairo_surface_destroy(raw);
            if (d) return d;
        }
        else if (u32(e.off) == 40 && u16(e.off + 14) == 32) {
            int w = static_cast<int>(u32(e.off + 4));
            int h = static_cast<int>(u32(e.off + 8)) / 2;
            if (w <= 0 || h <= 0 || e.off + 40 + static_cast<size_t>(w) * h * 4 > b.size()) continue;
            cairo_surface_t* d = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
            unsigned char* dst = cairo_image_surface_get_data(d);
            int stride = cairo_image_surface_get_stride(d);
            const unsigned char* px = &b[e.off + 40];
            for (int y = 0; y < h; ++y) {
                uint32_t* row = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * stride);
                const unsigned char* srow = px + static_cast<size_t>(h - 1 - y) * w * 4;
                for (int x = 0; x < w; ++x) {
                    unsigned bl = srow[x * 4], gr = srow[x * 4 + 1], rd = srow[x * 4 + 2], al = srow[x * 4 + 3];
                    row[x] = (al << 24) | ((rd * al / 255) << 16) | ((gr * al / 255) << 8) | (bl * al / 255);
                }
            }
            cairo_surface_mark_dirty(d);
            return d;
        }
    }
    return nullptr;
}

static void SetWmIcons(Window win, cairo_surface_t* icon) {
    std::vector<unsigned long> data;
    for (int sz : { 16, 32, 48 }) {
        cairo_surface_t* d = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sz, sz);
        cairo_t* c = cairo_create(d);
        if (icon) {
            int iw = cairo_image_surface_get_width(icon), ih = cairo_image_surface_get_height(icon);
            cairo_scale(c, static_cast<double>(sz) / iw, static_cast<double>(sz) / ih);
            cairo_set_source_surface(c, icon, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(c), CAIRO_FILTER_BEST);
        }
        else SetCol(c, COL_ACCENT);
        cairo_paint(c);
        cairo_destroy(c);
        cairo_surface_flush(d);
        data.push_back(sz); data.push_back(sz);
        const uint32_t* px = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(d));
        int stride = cairo_image_surface_get_stride(d) / 4;
        for (int y = 0; y < sz; ++y) for (int x = 0; x < sz; ++x) data.push_back(px[y * stride + x]);
        cairo_surface_destroy(d);
    }
    XChangeProperty(G.dpy, win, G.NET_WM_ICON, XA_CARDINAL, 32, PropModeReplace,
        reinterpret_cast<unsigned char*>(data.data()), static_cast<int>(data.size()));
}

class QuickClickerApp;
static QuickClickerApp* g_app = nullptr;

// ---------------------------------------------------------------------------
// ÖZEL DİALOGLAR: Manuel CPS
// ---------------------------------------------------------------------------
class CpsDialog : public XWin {
public:
    static bool Show(Window parent, const wchar_t* prompt, int currentVal, int& outVal) {
        CpsDialog dlg(prompt, currentVal);
        return dlg.Run(parent, outVal);
    }

private:
    CpsDialog(const wchar_t* prompt, int cur) : prompt_(prompt), cur_val_(cur) {
        text_ = std::to_string(cur);
        caret_ = static_cast<int>(text_.size());
        sel_all_ = true;
    }

    RectF RectOk() const { return { (float)S(62), (float)S(126), (float)S(100), (float)S(35) }; }
    RectF RectCancel() const { return { (float)S(178), (float)S(126), (float)S(100), (float)S(35) }; }
    int HitButton(int x, int y) const {
        PointF p{ (float)x, (float)y };
        if (RectOk().Contains(p)) return 1;
        if (RectCancel().Contains(p)) return 2;
        return 0;
    }

    bool Deadline(Clock::time_point& tp) override { tp = blink_due_; return true; }
    void OnTimer() override {
        caret_on_ = !caret_on_;
        blink_due_ = Clock::now() + std::chrono::milliseconds(530);
        Invalidate();
    }

    void ResetBlink() { caret_on_ = true; blink_due_ = Clock::now() + std::chrono::milliseconds(530); Invalidate(); }

    void Accept() {
        int v = ParseIntSafe(Utf8ToW(text_), -1);
        if (v >= MIN_CPS && v <= MAX_CPS) { result_ = v; accepted_ = true; }
        else if (v > MAX_CPS) { result_ = MAX_CPS; accepted_ = true; }
        else if (v >= 0 && v < MIN_CPS) { result_ = MIN_CPS; accepted_ = true; }
        done_ = true;
    }
    void Cancel() { accepted_ = false; done_ = true; }

    void OnKey(XKeyEvent& ke) {
        char buf[16] = {};
        KeySym ks = NoSymbol;
        int n = XLookupString(&ke, buf, sizeof(buf) - 1, &ks, nullptr);
        bool ctrl = (ke.state & ControlMask) != 0;
        if (ks == XK_Return || ks == XK_KP_Enter) { Accept(); return; }
        if (ks == XK_Escape) { Cancel(); return; }
        if (ctrl && (ks == XK_a || ks == XK_A)) { sel_all_ = !text_.empty(); caret_ = static_cast<int>(text_.size()); ResetBlink(); return; }
        if (ks == XK_BackSpace) {
            if (sel_all_) { text_.clear(); caret_ = 0; sel_all_ = false; }
            else if (caret_ > 0) { text_.erase(caret_ - 1, 1); --caret_; }
        }
        else if (ks == XK_Delete) {
            if (sel_all_) { text_.clear(); caret_ = 0; sel_all_ = false; }
            else if (caret_ < static_cast<int>(text_.size())) text_.erase(caret_, 1);
        }
        else if (ks == XK_Left) { if (sel_all_) { sel_all_ = false; caret_ = 0; } else if (caret_ > 0) --caret_; }
        else if (ks == XK_Right) { if (sel_all_) { sel_all_ = false; caret_ = static_cast<int>(text_.size()); } else if (caret_ < static_cast<int>(text_.size())) ++caret_; }
        else if (ks == XK_Home) { sel_all_ = false; caret_ = 0; }
        else if (ks == XK_End) { sel_all_ = false; caret_ = static_cast<int>(text_.size()); }
        else if (!ctrl && n == 1 && buf[0] >= '0' && buf[0] <= '9') {
            if (sel_all_) { text_.clear(); caret_ = 0; sel_all_ = false; }
            if (text_.size() < 4) { text_.insert(static_cast<size_t>(caret_), 1, buf[0]); ++caret_; }
        }
        ResetBlink();
    }

    void OnEvent(XEvent& e) override {
        switch (e.type) {
        case Expose: if (e.xexpose.count == 0) dirty.store(true); break;
        case MotionNotify: {
            int hv = HitButton(e.xmotion.x, e.xmotion.y);
            if (hv != hover_) { hover_ = hv; Invalidate(); }
            SetCursorHand(win, hv != 0, hand_);
            break;
        }
        case LeaveNotify:
            if (hover_ != 0) { hover_ = 0; Invalidate(); }
            SetCursorHand(win, false, hand_);
            break;
        case ButtonPress:
            if (e.xbutton.button == Button1) {
                int b = HitButton(e.xbutton.x, e.xbutton.y);
                if (b == 1) Accept(); else if (b == 2) Cancel();
            }
            break;
        case KeyPress: OnKey(e.xkey); break;
        case ClientMessage:
            if (static_cast<Atom>(e.xclient.data.l[0]) == G.WM_DELETE) Cancel();
            break;
        }
    }

    void Paint(cairo_t* c) override {
        SetCol(c, COL_BG); cairo_paint(c);
        DrawText(c, prompt_, { (float)S(16), (float)S(20), (float)S(308), (float)S(30) },
            FONT_UI, PT(11.5), W_BOLD, COL_WHITE, AL_CENTER, AL_CENTER);

        RectF er{ (float)S(60), (float)S(66), (float)S(220), (float)S(40) };
        FillRR(c, er, (float)S(6), COL_CARD);
        StrokeRR(c, er, (float)S(6), COL_ACCENT, 1.5f);

        // Düzenleme alanı (ES_CENTER | ES_NUMBER | 4 karakter)
        {
            double px = S(19);
            RectF ed{ (float)S(68), (float)S(74), (float)S(204), (float)S(26) };
            double tw = MeasureW(c, Utf8ToW(text_), FONT_UI, px, W_SEMIBOLD);
            double lh = LineHeight(c, FONT_UI, px, W_SEMIBOLD);
            float sx = static_cast<float>(ed.X + (ed.Width - tw) / 2.0);
            float ty = static_cast<float>(ed.Y + (ed.Height - lh) / 2.0);
            if (sel_all_ && !text_.empty()) FillRectC(c, sx, ty, static_cast<float>(tw), static_cast<float>(lh), RGB(0, 120, 215));
            DrawTextAt(c, Utf8ToW(text_), sx, ty, FONT_UI, px, W_SEMIBOLD, COL_WHITE);
            if (!sel_all_ && caret_on_) {
                double cw = MeasureW(c, Utf8ToW(text_.substr(0, static_cast<size_t>(caret_))), FONT_UI, px, W_SEMIBOLD);
                FillRectC(c, static_cast<float>(sx + cw), ty, std::max(1.0f, (float)S(1)), static_cast<float>(lh), COL_WHITE);
            }
        }

        RectF b1 = RectOk();
        FillRR(c, b1, (float)S(6), hover_ == 1 ? COL_ACCENT_SOFT : COL_ACCENT);
        DrawText(c, T("ok"), b1, FONT_UI, PT(10.5), W_BOLD, COL_WHITE, AL_CENTER, AL_CENTER);
        RectF b2 = RectCancel();
        FillRR(c, b2, (float)S(6), hover_ == 2 ? COL_CANCEL_HOV : COL_CANCEL_BG);
        DrawText(c, T("cancel"), b2, FONT_UI, PT(10.5), W_BOLD, RGB(170, 170, 170), AL_CENTER, AL_CENTER);
    }

    bool Run(Window parent, int& outVal);

    std::wstring prompt_;
    int cur_val_ = 10, result_ = 10;
    std::string text_;
    int caret_ = 0;
    bool sel_all_ = true, caret_on_ = true;
    bool accepted_ = false, done_ = false, hand_ = false;
    int hover_ = 0;
    Clock::time_point blink_due_ = Clock::now() + std::chrono::milliseconds(530);
};

// ---------------------------------------------------------------------------
// AYARLAR PENCERESİ
// ---------------------------------------------------------------------------
struct SocialItem { const wchar_t* kind; const wchar_t* name; const wchar_t* handle; const wchar_t* url; };

static const SocialItem SOCIAL_LINKS[4] = {
    { L"tiktok",    L"TikTok",    L"@scalettatr74",   L"https://www.tiktok.com/@scalettatr74" },
    { L"instagram", L"Instagram", L"@scalettatr",     L"https://www.instagram.com/scalettatr/" },
    { L"youtube",   L"YouTube",   L"@scalettatr74",   L"https://www.youtube.com/@scalettatr74" },
    { L"diagram",   L"Diagram",   L"vitoscalettatr",  L"https://diagramm.lovable.app/u/vitoscalettatr" },
};

class SettingsDialog : public XWin {
public:
    static void Show(Window parent, QuickClickerApp* app, const std::wstring& cfgPath);

private:
    SettingsDialog(QuickClickerApp* app, const std::wstring& cfg) : app_(app), cfg_path_(cfg) {}

    RectF RLangTr() const { return { (float)S(39), (float)S(120), (float)S(198), (float)S(34) }; }
    RectF RLangEn() const { return { (float)S(243), (float)S(120), (float)S(198), (float)S(34) }; }
    RectF RReset() const { return { (float)S(36), (float)S(304), (float)S(408), (float)S(40) }; }
    RectF RSocial(int idx) const {
        int row = idx / 2, col = idx % 2;
        return { (float)S(22 + col * 223), (float)S(458 + row * 72), (float)S(213), (float)S(62) };
    }

    int HitTest(int x, int y) const {
        PointF p{ (float)x, (float)y };
        if (RLangTr().Contains(p)) return 1;
        if (RLangEn().Contains(p)) return 2;
        if (RReset().Contains(p)) return 3;
        for (int i = 0; i < 4; ++i) if (RSocial(i).Contains(p)) return 10 + i;
        return 0;
    }

    static void DrawSocialIcon(cairo_t* c, int idx, RectF box) {
        float cx = box.X + box.Width * 0.5f;
        float cy = box.Y + box.Height * 0.5f;
        float sc = box.Width / 38.0f;
        const COLORREF ic = RGB(244, 244, 244);
        cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
        cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);

        if (idx == 0) { // TikTok
            FillEllipse(c, cx - 7.5f * sc, cy + 2.0f * sc, 7.5f * sc, 7.0f * sc, ic);
            FillRectC(c, cx - 1.5f * sc, cy - 9.0f * sc, 2.5f * sc, 13.0f * sc, ic);
            // GDI+ DrawCurve (kardinal eğri, gerilim 0.5) -> Bezier
            PointF p[3] = { { cx, cy - 8.5f * sc }, { cx + 4.0f * sc, cy - 7.0f * sc }, { cx + 7.0f * sc, cy - 3.5f * sc } };
            const float k = 0.5f / 3.0f;
            auto tang = [&](int i) -> PointF {
                int a = std::max(0, i - 1), b = std::min(2, i + 1);
                return { (p[b].X - p[a].X) * 0.5f, (p[b].Y - p[a].Y) * 0.5f };
                };
            cairo_new_path(c);
            cairo_move_to(c, p[0].X, p[0].Y);
            for (int i = 0; i < 2; ++i) {
                PointF t0 = tang(i), t1 = tang(i + 1);
                cairo_curve_to(c, p[i].X + t0.X * (k * 2), p[i].Y + t0.Y * (k * 2),
                    p[i + 1].X - t1.X * (k * 2), p[i + 1].Y - t1.Y * (k * 2), p[i + 1].X, p[i + 1].Y);
            }
            SetCol(c, ic); cairo_set_line_width(c, 2.2f * sc); cairo_stroke(c);
        }
        else if (idx == 1) { // Instagram
            StrokeRR(c, { cx - 9 * sc, cy - 9 * sc, 18 * sc, 18 * sc }, 5 * sc, ic, 2.0f * sc);
            EllipsePath(c, cx - 4 * sc, cy - 4 * sc, 8 * sc, 8 * sc);
            SetCol(c, ic); cairo_set_line_width(c, 2.2f * sc); cairo_stroke(c);
            FillEllipse(c, cx + 3.5f * sc, cy - 6.5f * sc, 2.6f * sc, 2.6f * sc, ic);
        }
        else if (idx == 2) { // YouTube
            StrokeRR(c, { cx - 10 * sc, cy - 7 * sc, 20 * sc, 14 * sc }, 4 * sc, ic, 2.0f * sc);
            cairo_new_path(c);
            cairo_move_to(c, cx - 2.5f * sc, cy - 3.8f * sc);
            cairo_line_to(c, cx - 2.5f * sc, cy + 3.8f * sc);
            cairo_line_to(c, cx + 4.5f * sc, cy);
            cairo_close_path(c);
            SetCol(c, ic); cairo_fill(c);
        }
        else { // Diagram
            StrokeRR(c, { cx - 9 * sc, cy - 9 * sc, 7.5f * sc, 7.5f * sc }, 2 * sc, ic, 1.9f * sc);
            StrokeRR(c, { cx + 1.5f * sc, cy + 1.5f * sc, 7.5f * sc, 7.5f * sc }, 2 * sc, ic, 1.9f * sc);
            cairo_new_path(c);
            cairo_move_to(c, cx - 5.2f * sc, cy - 1.5f * sc);
            cairo_line_to(c, cx - 5.2f * sc, cy + 5.2f * sc);
            cairo_line_to(c, cx + 1.5f * sc, cy + 5.2f * sc);
            SetCol(c, ic); cairo_set_line_width(c, 2.2f * sc); cairo_stroke(c);
        }
    }

    void OnEvent(XEvent& e) override;
    void Paint(cairo_t* c) override;
    bool Run(Window parent);

    QuickClickerApp* app_;
    std::wstring cfg_path_;
    int hover_ = 0;
    bool reset_done_ = false, done_ = false, hand_ = false;
    uint64_t last_link_tick_ = 0;
};

// ---------------------------------------------------------------------------
// SİSTEM TEPSİSİ KOYU MENÜSÜ
// ---------------------------------------------------------------------------
class TrayMenuPopup : public XWin {
public:
    static int Show(int cursorX, int cursorY) {
        TrayMenuPopup m;
        return m.Run(cursorX, cursorY);
    }

private:
    int HitItem(int x, int y) const {
        if (x < S(1) || x >= w - S(1)) return 0;
        if (y >= S(4) && y < S(40)) return 1;
        if (y >= S(40) && y < S(76)) return 2;
        if (y >= S(85) && y < S(121)) return 3;
        return 0;
    }

    bool Deadline(Clock::time_point& tp) override { tp = close_due_; return leaving_; }
    void OnTimer() override { done_ = true; }

    void OnEvent(XEvent& e) override {
        switch (e.type) {
        case Expose: if (e.xexpose.count == 0) dirty.store(true); break;
        case MotionNotify: {
            leaving_ = e.xmotion.x < 0 || e.xmotion.y < 0 || e.xmotion.x >= w || e.xmotion.y >= h;
            if (leaving_) close_due_ = Clock::now() + std::chrono::milliseconds(1500);
            int hv = HitItem(e.xmotion.x, e.xmotion.y);
            if (hv != hover_) { hover_ = hv; Invalidate(); }
            break;
        }
        case LeaveNotify:
            leaving_ = true;
            close_due_ = Clock::now() + std::chrono::milliseconds(1500);
            if (hover_ != 0) { hover_ = 0; Invalidate(); }
            break;
        case ButtonPress: {
            bool inside = e.xbutton.x >= 0 && e.xbutton.y >= 0 && e.xbutton.x < w && e.xbutton.y < h;
            if (!inside) done_ = true; // pencere dışı tıklama = etkinlik kaybı
            break;
        }
        case ButtonRelease:
            if (e.xbutton.button == Button1) {
                int hh = HitItem(e.xbutton.x, e.xbutton.y);
                if (hh != 0) choice_ = hh;
                done_ = true;
            }
            else if (!(e.xbutton.x >= 0 && e.xbutton.y >= 0 && e.xbutton.x < w && e.xbutton.y < h)) done_ = true;
            break;
        case KeyPress: {
            KeySym ks = XLookupKeysym(&e.xkey, 0);
            if (ks == XK_Escape) done_ = true;
            break;
        }
        }
    }

    void Paint(cairo_t* c) override {
        SetCol(c, COL_BORDER_DARK); cairo_paint(c);
        FillRectC(c, (float)S(1), (float)S(1), (float)(w - S(2)), (float)(h - S(2)), COL_MENU_BG);

        auto drawRow = [&](int id, int y, const wchar_t* text, bool danger) {
            if (hover_ == id) {
                FillRectC(c, (float)S(1), (float)y, (float)(w - S(2)), (float)S(36), danger ? COL_DARK_HOVER : COL_MENU_HOV);
            }
            DrawText(c, text, { (float)S(16), (float)y, (float)(w - S(32)), (float)S(36) },
                FONT_UI, PT(10.0), W_REGULAR, danger ? COL_ACCENT_TEXT : RGB(232, 232, 232), AL_NEAR, AL_CENTER);
            };
        drawRow(1, S(4), T("tray_back"), false);
        drawRow(2, S(40), T("tray_site"), false);
        FillRectC(c, (float)S(10), (float)S(80), (float)(w - S(20)), (float)S(1), COL_MENU_SEP);
        drawRow(3, S(85), T("tray_quit"), true);
    }

    int Run(int cx, int cy) {
        ModalScope ms;
        w = S(215);
        h = S(126);
        int sw = DisplayWidth(G.dpy, G.scr), sh = DisplayHeight(G.dpy, G.scr);
        int x = std::max(0, std::min<int>(cx - w, sw - w));
        int y = std::max(0, std::min<int>(cy - h - S(10), sh - h));
        win = CreateXWindow(K_POPUP, x, y, w, h, L"", 0);
        XSelectInput(G.dpy, win, ExposureMask | PointerMotionMask | ButtonPressMask | ButtonReleaseMask | LeaveWindowMask | KeyPressMask);
        XDefineCursor(G.dpy, win, G.hand);
        RegisterWin(this);
        XMapRaised(G.dpy, win);
        XSync(G.dpy, False);
        for (int i = 0; i < 20; ++i) {
            if (XGrabPointer(G.dpy, win, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask,
                GrabModeAsync, GrabModeAsync, None, G.hand, CurrentTime) == GrabSuccess) { grabbed_ = true; break; }
            usleep(10000);
        }
        XGrabKeyboard(G.dpy, win, False, GrabModeAsync, GrabModeAsync, CurrentTime);
        Invalidate();
        while (!done_ && !g_sigquit.load()) PumpOnce();
        XUngrabPointer(G.dpy, CurrentTime);
        XUngrabKeyboard(G.dpy, CurrentTime);
        UnregisterWin(this);
        XDestroyWindow(G.dpy, win);
        XFlush(G.dpy);
        return choice_;
    }

    int hover_ = 0, choice_ = 0;
    bool done_ = false, grabbed_ = false, leaving_ = false;
    Clock::time_point close_due_{};
};

// ---------------------------------------------------------------------------
// TEPSİ SİMGESİ (XEmbed / _NET_SYSTEM_TRAY)
// ---------------------------------------------------------------------------
class TrayIcon : public XWin {
public:
    static TrayIcon* Create(QuickClickerApp* app, cairo_surface_t* icon);
    ~TrayIcon() { UnregisterWin(this); if (win) { XDestroyWindow(G.dpy, win); XFlush(G.dpy); } }

    void OnEvent(XEvent& e) override;
    void Paint(cairo_t* c) override {
        if (!icon_) { SetCol(c, COL_ACCENT); cairo_paint(c); return; }
        int iw = cairo_image_surface_get_width(icon_), ih = cairo_image_surface_get_height(icon_);
        cairo_scale(c, static_cast<double>(w) / iw, static_cast<double>(h) / ih);
        cairo_set_source_surface(c, icon_, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(c), CAIRO_FILTER_BEST);
        cairo_paint(c);
    }
    bool Overlay() const override { return true; }

private:
    QuickClickerApp* app_ = nullptr;
    cairo_surface_t* icon_ = nullptr;
    uint64_t last_release_ = 0;
    friend class QuickClickerApp;
};

// ---------------------------------------------------------------------------
// ANA UYGULAMA SINIFI
// ---------------------------------------------------------------------------
class QuickClickerApp : public XWin {
public:
    static constexpr int BASE_W = 480;
    static constexpr int BASE_H = 738;

    bool Init() {
        config_dir_ = GetAppDataDir();
        config_file_ = config_dir_ + L"/ayarlar.ini";
        settings_ = LoadAppSettings(config_file_);
        g_lang.store(static_cast<int>(settings_.lang));

        left_cps_.store(settings_.left_cps);
        right_cps_.store(settings_.right_cps);
        left_accel_.store(settings_.left_accel);
        right_accel_.store(settings_.right_accel);

        LoadAssets();
        ComputeLayoutAndMouseSize();

        w = S(BASE_W);
        h = S(content_h_logical_);
        int posX = 0, posY = 0;
        ComputeInitialPosition(w, h, posX, posY);

        win = CreateXWindow(K_MAIN, posX, posY, w, h, APP_NAME, 0);
        SetWmIcons(win, icon_src_);
        RegisterWin(this);
        if (settings_.has_pos) {
            want_valid_ = true;
            want_x_ = settings_.win_x;
            want_y_ = settings_.win_y;
        }
        XMapWindow(G.dpy, win);
        XFlush(G.dpy);

        StartBackend();
        std::thread([]() { std::this_thread::sleep_for(std::chrono::seconds(2)); TrimMemory(); mlockall(MCL_CURRENT | MCL_ONFAULT); }).detach();
        return true;
    }

    int MessageLoop() {
        while (!quit_ && !g_sigquit.load()) PumpOnce();
        if (g_sigquit.load() && !quit_) { RememberPosition(); FlushSettingsNow(); }
        return 0;
    }

    Lang GetLanguage() const { return settings_.lang; }

    void SetLanguage(Lang l) {
        if (settings_.lang == l) return;
        settings_.lang = l;
        g_lang.store(static_cast<int>(l));
        Invalidate();
        ScheduleSaveSettings();
    }

    void ResetToDefaults() {
        listen_side_.store(0);
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            settings_.left_key = L"f6";
            settings_.right_key = L"f7";
            settings_.hold_mode = true;
            settings_.left_enabled = true;
            settings_.right_enabled = true;
            settings_.left_cps = 10;
            settings_.right_cps = 10;
            settings_.left_accel = 100;
            settings_.right_accel = 100;
        }
        left_cps_.store(10);
        right_cps_.store(10);
        left_accel_.store(100);
        right_accel_.store(100);
        SetLeftClicking(false);
        SetRightClicking(false);
        Invalidate();
        FlushSettingsNow();
    }

    cairo_surface_t* IconSurface() const { return icon_src_; }

    ~QuickClickerApp() { Shutdown(); }

    // Tepsi olayları
    void TrayAt(int x, int y) { tray_x_ = x; tray_y_ = y; }
    void TrayDoubleClick() { tray_due_set_ = false; RestoreFromTray(); }
    void TraySingleClick() { tray_due_ = Clock::now() + std::chrono::milliseconds(230); tray_due_set_ = true; }
    void TrayRightClick() { tray_due_set_ = false; ShowTrayMenu(); }

private:
    enum HitId {
        HIT_NONE = 0, HIT_DONATE, HIT_SETTINGS, HIT_HOLD, HIT_TOGGLE, HIT_SW_LEFT, HIT_SW_RIGHT,
        HIT_KEY_LEFT, HIT_KEY_RIGHT, HIT_CPS_VAL_LEFT, HIT_CPS_VAL_RIGHT,
        HIT_SLIDER_CPS_LEFT, HIT_SLIDER_CPS_RIGHT, HIT_SLIDER_ACCEL_LEFT, HIT_SLIDER_ACCEL_RIGHT,
    };

    void LoadAssets() {
        std::wstring ico = LogoPath(L"mouse.ico");
        std::wstring png = LogoPath(L"mouse.png");
        if (FileExistsW(ico)) icon_src_ = LoadIcoFile(ico);
        if (FileExistsW(png)) {
            cairo_surface_t* raw = LoadPngFile(png);
            if (raw) {
                mouse_bmp_ = CropTransparentEdges(raw);
                if (!icon_src_) icon_src_ = raw; else cairo_surface_destroy(raw);
            }
        }
    }

    void ComputeLayoutAndMouseSize() {
        int maxH = 220;
        int screenH = DisplayHeight(G.dpy, G.scr);
        int baseOtherH = 510;
        int availLogical = static_cast<int>((screenH - S(84)) * 96.0 / g_dpi);
        if (availLogical > 0 && baseOtherH + maxH > availLogical) maxH = std::max(150, availLogical - baseOtherH);

        if (mouse_bmp_) {
            int bw = cairo_image_surface_get_width(mouse_bmp_), bh = cairo_image_surface_get_height(mouse_bmp_);
            double fw = 300.0 / bw;
            double fh = static_cast<double>(maxH) / bh;
            double f = std::min(fw, fh);
            mouse_disp_w_ = std::max(1, static_cast<int>(std::round(bw * f)));
            mouse_disp_h_ = std::max(1, static_cast<int>(std::round(bh * f)));
        }
        else {
            mouse_disp_w_ = static_cast<int>(std::round(maxH * 0.58));
            mouse_disp_h_ = maxH;
        }
        mouse_y_ = 228;
        keys_y_ = mouse_y_ + mouse_disp_h_ + 20;
        cps_y_ = keys_y_ + 104;
        content_h_logical_ = cps_y_ + 178 + 20;
    }

    void ComputeInitialPosition(int fullW, int fullH, int& outX, int& outY) {
        int vw = DisplayWidth(G.dpy, G.scr), vh = DisplayHeight(G.dpy, G.scr);
        if (settings_.has_pos) {
            int x = settings_.win_x, y = settings_.win_y;
            if (x + fullW > 40 && x < vw - 40 && y + 30 >= 0 && y < vh - 30) { outX = x; outY = y; return; }
            settings_.has_pos = false;
        }
        outX = std::max(0, (vw - fullW) / 2);
        outY = std::max(0, (vh - fullH) / 2);
    }

    // Yerleşim dikdörtgenleri
    RectF RDonate() const { return { (float)S(337), (float)S(27), (float)S(76), (float)S(34) }; }
    RectF RSettings() const { return { (float)S(419), (float)S(27), (float)S(34), (float)S(34) }; }
    RectF RHold() const { return { (float)S(33),  (float)S(102), (float)S(205), (float)S(42) }; }
    RectF RToggle() const { return { (float)S(242), (float)S(102), (float)S(205), (float)S(42) }; }
    RectF RSwLeft() const { return { (float)S(45),  (float)S(168), (float)S(136), (float)S(26) }; }
    RectF RSwRight() const { return { (float)S(299), (float)S(168), (float)S(136), (float)S(26) }; }
    RectF RKeyLeft() const { return { (float)S(48),  (float)S(keys_y_ + 36), (float)S(180), (float)S(40) }; }
    RectF RKeyRight() const { return { (float)S(252), (float)S(keys_y_ + 36), (float)S(180), (float)S(40) }; }
    RectF RCpsValL() const { return { (float)S(75),  (float)S(cps_y_ + 28), (float)S(126), (float)S(36) }; }
    RectF RCpsValR() const { return { (float)S(279), (float)S(cps_y_ + 28), (float)S(126), (float)S(36) }; }
    RectF RSldCpsL() const { return { (float)S(50),  (float)S(cps_y_ + 70), (float)S(176), (float)S(22) }; }
    RectF RSldCpsR() const { return { (float)S(254), (float)S(cps_y_ + 70), (float)S(176), (float)S(22) }; }
    RectF RSldAccL() const { return { (float)S(50),  (float)S(cps_y_ + 124), (float)S(176), (float)S(22) }; }
    RectF RSldAccR() const { return { (float)S(254), (float)S(cps_y_ + 124), (float)S(176), (float)S(22) }; }

    HitId HitTest(int x, int y) const {
        PointF p{ (float)x, (float)y };
        if (RDonate().Contains(p))   return HIT_DONATE;
        if (RSettings().Contains(p)) return HIT_SETTINGS;
        if (RHold().Contains(p))     return HIT_HOLD;
        if (RToggle().Contains(p))   return HIT_TOGGLE;
        if (RSwLeft().Contains(p))   return HIT_SW_LEFT;
        if (RSwRight().Contains(p))  return HIT_SW_RIGHT;
        if (RKeyLeft().Contains(p))  return HIT_KEY_LEFT;
        if (RKeyRight().Contains(p)) return HIT_KEY_RIGHT;
        if (RCpsValL().Contains(p))  return HIT_CPS_VAL_LEFT;
        if (RCpsValR().Contains(p))  return HIT_CPS_VAL_RIGHT;
        if (RSldCpsL().Contains(p))  return HIT_SLIDER_CPS_LEFT;
        if (RSldCpsR().Contains(p))  return HIT_SLIDER_CPS_RIGHT;
        if (RSldAccL().Contains(p))  return HIT_SLIDER_ACCEL_LEFT;
        if (RSldAccR().Contains(p))  return HIT_SLIDER_ACCEL_RIGHT;
        return HIT_NONE;
    }

    static int SnapSliderValue(const RectF& r, int x, int minV, int maxV) {
        float pad = r.Height * 0.35f;
        float trackX = r.X + pad;
        float trackW = std::max(1.0f, r.Width - 2.0f * pad);
        double ratio = (x - trackX) / trackW;
        if (ratio <= 0.0) ratio = 0.0;
        if (ratio >= 1.0) ratio = 1.0;
        return ClampInt(static_cast<int>(std::round(minV + ratio * (maxV - minV))), minV, maxV);
    }

    void ApplySliderDrag(HitId id, int x) {
        bool cps = (id == HIT_SLIDER_CPS_LEFT || id == HIT_SLIDER_CPS_RIGHT);
        bool left = (id == HIT_SLIDER_CPS_LEFT || id == HIT_SLIDER_ACCEL_LEFT);
        RectF r = cps ? (left ? RSldCpsL() : RSldCpsR()) : (left ? RSldAccL() : RSldAccR());
        int v = cps ? SnapSliderValue(r, x, MIN_CPS, MAX_CPS) : SnapSliderValue(r, x, MIN_ACCEL, MAX_ACCEL);
        std::atomic<int>& at = cps ? (left ? left_cps_ : right_cps_) : (left ? left_accel_ : right_accel_);
        if (v == at.load()) return;
        at.store(v);
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            if (cps) (left ? settings_.left_cps : settings_.right_cps) = v;
            else (left ? settings_.left_accel : settings_.right_accel) = v;
        }
        Invalidate();
        ScheduleSaveSettings();
    }

    void DrawSlider(cairo_t* c, const RectF& r, int val, int minV, int maxV, bool hovered) {
        float pad = r.Height * 0.35f;
        float trackX = r.X + pad;
        float trackW = std::max(1.0f, r.Width - 2.0f * pad);
        float cy = r.Y + r.Height * 0.5f;
        float th = static_cast<float>(S(6));
        float ratio = static_cast<float>(val - minV) / static_cast<float>(maxV - minV);
        float knobX = trackX + ratio * trackW;

        FillRR(c, { trackX, cy - th * 0.5f, trackW, th }, th * 0.5f, COL_TRACK_BG);
        if (knobX > trackX) FillRR(c, { trackX, cy - th * 0.5f, knobX - trackX, th }, th * 0.5f, COL_ACCENT);
        float kr = static_cast<float>(S(8));
        FillEllipse(c, knobX - kr, cy - kr, kr * 2.0f, kr * 2.0f, hovered ? COL_ACCENT_SOFT : COL_ACCENT);
    }

    void DrawSwitch(cairo_t* c, const RectF& r, bool on, const wchar_t* label, bool hovered) {
        float swW = static_cast<float>(S(36));
        float swH = static_cast<float>(S(18));
        float swY = r.Y + (r.Height - swH) * 0.5f;
        FillRR(c, { r.X, swY, swW, swH }, swH * 0.5f, on ? COL_ACCENT : COL_TRACK_BG);
        float pad = static_cast<float>(S(3));
        float kr = (swH - pad * 2.0f);
        float kx = on ? (r.X + swW - pad - kr) : (r.X + pad);
        FillEllipse(c, kx, swY + pad, kr, kr, hovered ? RGB(221, 221, 221) : COL_WHITE);
        DrawText(c, label, { r.X + swW + static_cast<float>(S(8)), r.Y, r.Width - swW - static_cast<float>(S(8)), r.Height },
            FONT_UI, PT(9.5), W_BOLD, COL_WHITE, AL_NEAR, AL_CENTER);
    }

    void Paint(cairo_t* c) override {
        double rc_right = w;
        SetCol(c, COL_BG); cairo_paint(c);

        AppSettings snap;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            snap = settings_;
        }

        // Başlık: "QUICK CLICKER" tam ortalı
        {
            double px = PT(16.5);
            double w1 = MeasureW(c, L"QUICK ", FONT_UI, px, W_BOLD);
            double w2 = MeasureW(c, L"CLICKER", FONT_UI, px, W_BOLD);
            float startX = static_cast<float>((rc_right - (w1 + w2)) * 0.5);
            float y = static_cast<float>(S(25));
            DrawTextAt(c, L"QUICK ", startX, y, FONT_UI, px, W_BOLD, COL_ACCENT);
            DrawTextAt(c, L"CLICKER", static_cast<float>(startX + w1), y, FONT_UI, px, W_BOLD, COL_WHITE);
        }

        // Bağış butonu + Ayarlar dişlisi
        {
            RectF rd = RDonate();
            FillRR(c, rd, (float)S(8), hover_ == HIT_DONATE ? COL_ACCENT_HOV : COL_ACCENT);
            DrawText(c, T("donate"), rd, FONT_UI, PT(8.0), W_BOLD, COL_WHITE, AL_CENTER, AL_CENTER);

            RectF rs = RSettings();
            FillRR(c, rs, (float)S(8), hover_ == HIT_SETTINGS ? RGB(31, 31, 31) : COL_CARD);
            StrokeRR(c, rs, (float)S(8), COL_BORDER_DARK, 1.0f);
            DrawText(c, L"\u2699", rs, FONT_SYM, PT(13.0), W_REGULAR, COL_ACCENT, AL_CENTER, AL_CENTER);
        }

        // Sürüm
        DrawText(c, APP_VERSION, { 0.0f, (float)S(62), (float)w, (float)S(24) },
            FONT_UI, PT(10.0), W_BOLD, COL_VERSION, AL_CENTER, AL_CENTER);

        // Mod seçimi
        FillRR(c, { (float)S(30), (float)S(99), (float)S(420), (float)S(48) }, (float)S(8), COL_CARD);
        {
            RectF rh = RHold();
            if (snap.hold_mode) FillRR(c, rh, (float)S(6), hover_ == HIT_HOLD ? COL_ACCENT_HOV : COL_ACCENT);
            else if (hover_ == HIT_HOLD) FillRR(c, rh, (float)S(6), COL_BTN_DARK);
            DrawText(c, T("hold"), rh, FONT_UI, PT(9.5), W_BOLD, snap.hold_mode ? COL_WHITE : COL_INACTIVE, AL_CENTER, AL_CENTER);

            RectF rt = RToggle();
            if (!snap.hold_mode) FillRR(c, rt, (float)S(6), hover_ == HIT_TOGGLE ? COL_ACCENT_HOV : COL_ACCENT);
            else if (hover_ == HIT_TOGGLE) FillRR(c, rt, (float)S(6), COL_BTN_DARK);
            DrawText(c, T("toggle"), rt, FONT_UI, PT(9.5), W_BOLD, !snap.hold_mode ? COL_WHITE : COL_INACTIVE, AL_CENTER, AL_CENTER);
        }

        // Switch'ler
        DrawSwitch(c, RSwLeft(), snap.left_enabled, T("left_click"), hover_ == HIT_SW_LEFT);
        DrawSwitch(c, RSwRight(), snap.right_enabled, T("right_click"), hover_ == HIT_SW_RIGHT);

        // Ortadaki fare görseli
        if (mouse_bmp_) {
            int dw = S(mouse_disp_w_), dh = S(mouse_disp_h_);
            int dx = (w - dw) / 2, dy = S(mouse_y_);
            int bw = cairo_image_surface_get_width(mouse_bmp_), bh = cairo_image_surface_get_height(mouse_bmp_);
            cairo_save(c);
            cairo_translate(c, dx, dy);
            cairo_scale(c, static_cast<double>(dw) / bw, static_cast<double>(dh) / bh);
            cairo_set_source_surface(c, mouse_bmp_, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(c), CAIRO_FILTER_BEST);
            cairo_pattern_set_extend(cairo_get_source(c), CAIRO_EXTEND_PAD);
            cairo_rectangle(c, 0, 0, bw, bh);
            cairo_fill(c);
            cairo_restore(c);
        }

        // Tuş atama kartları
        FillRR(c, { (float)S(36), (float)S(keys_y_), (float)S(204), (float)S(86) }, (float)S(8), COL_CARD);
        FillRR(c, { (float)S(240), (float)S(keys_y_), (float)S(204), (float)S(86) }, (float)S(8), COL_CARD);

        DrawText(c, T("left_key_title"), { (float)S(36), (float)S(keys_y_ + 8), (float)S(204), (float)S(22) },
            FONT_UI, PT(8.5), W_BOLD, COL_MUTED, AL_CENTER, AL_CENTER);
        DrawText(c, T("right_key_title"), { (float)S(240), (float)S(keys_y_ + 8), (float)S(204), (float)S(22) },
            FONT_UI, PT(8.5), W_BOLD, COL_MUTED, AL_CENTER, AL_CENTER);

        {
            bool lListen = listen_side_.load() == 1;
            std::wstring lTxt = lListen ? T("press_key") : (snap.left_key.empty() ? T("unset") : ToUpperW(snap.left_key));
            FillRR(c, RKeyLeft(), (float)S(6), lListen ? COL_ACCENT : (hover_ == HIT_KEY_LEFT ? COL_BTN_HOVER : COL_BTN_DARK));
            DrawText(c, lTxt, RKeyLeft(), FONT_UI, PT(10.0), W_BOLD, COL_WHITE, AL_CENTER, AL_CENTER);

            bool rListen = listen_side_.load() == 2;
            std::wstring rTxt = rListen ? T("press_key") : (snap.right_key.empty() ? T("unset") : ToUpperW(snap.right_key));
            FillRR(c, RKeyRight(), (float)S(6), rListen ? COL_ACCENT : (hover_ == HIT_KEY_RIGHT ? COL_BTN_HOVER : COL_BTN_DARK));
            DrawText(c, rTxt, RKeyRight(), FONT_UI, PT(10.0), W_BOLD, COL_WHITE, AL_CENTER, AL_CENTER);
        }

        // CPS & hızlanma kartları
        FillRR(c, { (float)S(36), (float)S(cps_y_), (float)S(204), (float)S(158) }, (float)S(8), COL_CARD);
        FillRR(c, { (float)S(240), (float)S(cps_y_), (float)S(204), (float)S(158) }, (float)S(8), COL_CARD);

        DrawText(c, T("left_cps"), { (float)S(36), (float)S(cps_y_ + 8), (float)S(204), (float)S(20) },
            FONT_UI, PT(8.5), W_BOLD, COL_MUTED, AL_CENTER, AL_CENTER);
        DrawText(c, T("right_cps"), { (float)S(240), (float)S(cps_y_ + 8), (float)S(204), (float)S(20) },
            FONT_UI, PT(8.5), W_BOLD, COL_MUTED, AL_CENTER, AL_CENTER);

        DrawText(c, std::to_wstring(snap.left_cps), RCpsValL(), FONT_UI, PT(17.5), W_BOLD, COL_ACCENT, AL_CENTER, AL_CENTER);
        DrawText(c, std::to_wstring(snap.right_cps), RCpsValR(), FONT_UI, PT(17.5), W_BOLD, COL_ACCENT, AL_CENTER, AL_CENTER);

        DrawSlider(c, RSldCpsL(), snap.left_cps, MIN_CPS, MAX_CPS, hover_ == HIT_SLIDER_CPS_LEFT || drag_id_ == HIT_SLIDER_CPS_LEFT);
        DrawSlider(c, RSldCpsR(), snap.right_cps, MIN_CPS, MAX_CPS, hover_ == HIT_SLIDER_CPS_RIGHT || drag_id_ == HIT_SLIDER_CPS_RIGHT);

        // Hızlanma satırları
        DrawText(c, T("accel"), { (float)S(50), (float)S(cps_y_ + 100), (float)S(130), (float)S(20) },
            FONT_UI, PT(7.8), W_BOLD, COL_MUTED, AL_NEAR, AL_CENTER);
        DrawText(c, L"%" + std::to_wstring(snap.left_accel), { (float)S(170), (float)S(cps_y_ + 100), (float)S(56), (float)S(20) },
            FONT_UI, PT(7.8), W_BOLD, COL_ACCENT, AL_FAR, AL_CENTER);
        DrawText(c, T("accel"), { (float)S(254), (float)S(cps_y_ + 100), (float)S(130), (float)S(20) },
            FONT_UI, PT(7.8), W_BOLD, COL_MUTED, AL_NEAR, AL_CENTER);
        DrawText(c, L"%" + std::to_wstring(snap.right_accel), { (float)S(374), (float)S(cps_y_ + 100), (float)S(56), (float)S(20) },
            FONT_UI, PT(7.8), W_BOLD, COL_ACCENT, AL_FAR, AL_CENTER);

        DrawSlider(c, RSldAccL(), snap.left_accel, MIN_ACCEL, MAX_ACCEL, hover_ == HIT_SLIDER_ACCEL_LEFT || drag_id_ == HIT_SLIDER_ACCEL_LEFT);
        DrawSlider(c, RSldAccR(), snap.right_accel, MIN_ACCEL, MAX_ACCEL, hover_ == HIT_SLIDER_ACCEL_RIGHT || drag_id_ == HIT_SLIDER_ACCEL_RIGHT);
    }

    bool Deadline(Clock::time_point& tp) override {
        bool has = false;
        if (tray_due_set_) { tp = tray_due_; has = true; }
        if (posfix_set_) { if (!has || posfix_due_ < tp) tp = posfix_due_; has = true; }
        return has;
    }
    void OnTimer() override {
        auto now = Clock::now();
        if (tray_due_set_ && tray_due_ <= now) { tray_due_set_ = false; ShowTrayMenu(); }
        if (posfix_set_ && posfix_due_ <= now) { posfix_set_ = false; ApplyDesiredPosition(); }
    }

    bool IsIconicNow() {
        Atom type; int fmt; unsigned long n = 0, after = 0; unsigned char* data = nullptr;
        bool iconic = false;
        if (XGetWindowProperty(G.dpy, win, G.WM_STATE, 0, 2, False, G.WM_STATE, &type, &fmt, &n, &after, &data) == Success && data) {
            if (n >= 1 && *reinterpret_cast<long*>(data) == IconicState) iconic = true;
            XFree(data);
        }
        if (!iconic && XGetWindowProperty(G.dpy, win, G.NET_WM_STATE, 0, 32, False, XA_ATOM, &type, &fmt, &n, &after, &data) == Success && data) {
            Atom* at = reinterpret_cast<Atom*>(data);
            for (unsigned long i = 0; i < n; ++i) if (at[i] == G.NET_STATE_HIDDEN) iconic = true;
            XFree(data);
        }
        return iconic;
    }

    void OnEvent(XEvent& e) override {
        switch (e.type) {
        case Expose:
            if (e.xexpose.count == 0) dirty.store(true);
            break;
        case MotionNotify: {
            if (g_modal_depth > 0) break;
            int x = e.xmotion.x, y = e.xmotion.y;
            if (drag_id_ != HIT_NONE) { ApplySliderDrag(drag_id_, x); break; }
            HitId hv = HitTest(x, y);
            if (hv != hover_) { hover_ = hv; Invalidate(); }
            SetCursorHand(win, hv != HIT_NONE, hand_);
            break;
        }
        case LeaveNotify:
            if (drag_id_ == HIT_NONE && hover_ != HIT_NONE) { hover_ = HIT_NONE; Invalidate(); }
            if (drag_id_ == HIT_NONE) SetCursorHand(win, false, hand_);
            break;
        case ButtonPress: {
            if (g_modal_depth > 0 || e.xbutton.button != Button1) break;
            if (left_clicking_.load()) break; // kendi urettigimiz tiklamalar
            int x = e.xbutton.x, y = e.xbutton.y;
            HitId hv = HitTest(x, y);
            if (hv == HIT_SLIDER_CPS_LEFT || hv == HIT_SLIDER_CPS_RIGHT || hv == HIT_SLIDER_ACCEL_LEFT || hv == HIT_SLIDER_ACCEL_RIGHT) {
                drag_id_ = hv;
                ApplySliderDrag(hv, x);
                Invalidate();
                break;
            }
            HandleClick(hv);
            break;
        }
        case ButtonRelease:
            if (e.xbutton.button == Button1 && drag_id_ != HIT_NONE) { drag_id_ = HIT_NONE; Invalidate(); }
            else if (e.xbutton.button == Button1 && g_modal_depth == 0 && !left_clicking_.load()) {
                HitId up = HitTest(e.xbutton.x, e.xbutton.y);
                if (up == HIT_KEY_LEFT) { StartListening(1); Invalidate(); }
                if (up == HIT_KEY_RIGHT) { StartListening(2); Invalidate(); }
            }
            break;
        case ConfigureNotify:
            RememberPosition();
            break;
        case MapNotify:
            mapped_ = true;
            minimized_ = false;
            Invalidate();
            if (want_valid_) { posfix_due_ = Clock::now() + std::chrono::milliseconds(150); posfix_set_ = true; }
            break;
        case UnmapNotify:
            mapped_ = false;
            break;
        case PropertyNotify:
            if ((e.xproperty.atom == G.WM_STATE || e.xproperty.atom == G.NET_WM_STATE) && !minimized_ && g_modal_depth == 0) {
                if (IsIconicNow()) { minimized_ = true; MinimizeToTray(); }
            }
            break;
        case ClientMessage:
            if (static_cast<Atom>(e.xclient.data.l[0]) == G.WM_DELETE && e.xclient.message_type == G.WM_PROTOCOLS) {
                if (g_modal_depth == 0) CloseWindow();
            }
            break;
        }
    }

    void CloseWindow() {
        RememberPosition();
        FlushSettingsNow();
        RemoveTrayIcon();
        quit_ = true;
    }

    void HandleClick(HitId hv) {
        switch (hv) {
        case HIT_DONATE:
            OpenUrlAsync(DONATE_URL);
            break;
        case HIT_SETTINGS:
            SettingsDialog::Show(win, this, config_file_);
            break;
        case HIT_HOLD:
        case HIT_TOGGLE: {
            bool hm = (hv == HIT_HOLD);
            {
                std::lock_guard<std::mutex> lk(state_mtx_);
                if (settings_.hold_mode == hm) return;
                settings_.hold_mode = hm;
            }
            SetLeftClicking(false);
            SetRightClicking(false);
            Invalidate();
            ScheduleSaveSettings();
            break;
        }
        case HIT_SW_LEFT: {
            bool on = false;
            {
                std::lock_guard<std::mutex> lk(state_mtx_);
                settings_.left_enabled = !settings_.left_enabled;
                on = settings_.left_enabled;
            }
            if (!on) SetLeftClicking(false);
            Invalidate();
            ScheduleSaveSettings();
            break;
        }
        case HIT_SW_RIGHT: {
            bool on = false;
            {
                std::lock_guard<std::mutex> lk(state_mtx_);
                settings_.right_enabled = !settings_.right_enabled;
                on = settings_.right_enabled;
            }
            if (!on) SetRightClicking(false);
            Invalidate();
            ScheduleSaveSettings();
            break;
        }
        case HIT_KEY_LEFT:
            Invalidate();
            break;
        case HIT_KEY_RIGHT:
            Invalidate();
            break;
        case HIT_CPS_VAL_LEFT: {
            int out = 0;
            if (CpsDialog::Show(win, T("cps_prompt_left"), left_cps_.load(), out)) {
                left_cps_.store(out);
                { std::lock_guard<std::mutex> lk(state_mtx_); settings_.left_cps = out; }
                Invalidate();
                ScheduleSaveSettings();
            }
            break;
        }
        case HIT_CPS_VAL_RIGHT: {
            int out = 0;
            if (CpsDialog::Show(win, T("cps_prompt_right"), right_cps_.load(), out)) {
                right_cps_.store(out);
                { std::lock_guard<std::mutex> lk(state_mtx_); settings_.right_cps = out; }
                Invalidate();
                ScheduleSaveSettings();
            }
            break;
        }
        default: break;
        }
    }

    // -- Tepsi ---------------------------------------------------------------
    void MinimizeToTray() {
        RememberPosition();
        ScheduleSaveSettings();
        if (!tray_) tray_ = TrayIcon::Create(this, icon_src_);
        if (tray_) {
            XWithdrawWindow(G.dpy, win, G.scr);
            XFlush(G.dpy);
            mapped_ = false;
            std::thread([]() { std::this_thread::sleep_for(std::chrono::milliseconds(400)); TrimMemory(); }).detach();
        }
        // Tepsi yoksa pencere normal şekilde simge durumunda kalır (görev çubuğu)
    }

    void RemoveTrayIcon() {
        if (!tray_) return;
        delete tray_;
        tray_ = nullptr;
    }

    void RestoreFromTray() {
        RemoveTrayIcon();
        if (settings_.has_pos) {
            want_valid_ = true;
            want_x_ = settings_.win_x;
            want_y_ = settings_.win_y;
            XMoveWindow(G.dpy, win, want_x_ + ext_l_, want_y_ + ext_t_);
        }
        minimized_ = false;
        XMapRaised(G.dpy, win);
        SendActivate(win);
        XFlush(G.dpy);
    }

    void ShowTrayMenu() {
        if (g_modal_depth > 0) return;
        // Wayland'de imlec konumu sorgulanamaz; simgeye gelen tiklamanin konumu kullanilir
        int rx = tray_x_, ry = tray_y_;
        int sw = DisplayWidth(G.dpy, G.scr), sh = DisplayHeight(G.dpy, G.scr);
        bool at_panel = (ry > sh - 100 && ry <= sh) || (ry > 0 && ry < 100);
        if (!at_panel) { rx = sw - S(10); ry = sh - S(48); } // guvenli yer: sag alt
        if (DebugOn()) fprintf(stderr, "[QC] tepsi tiklama=%d,%d ekran=%dx%d menu=%d,%d\n", tray_x_, tray_y_, sw, sh, rx, ry);
        int ch = TrayMenuPopup::Show(rx, ry);
        if (ch == 1) RestoreFromTray();
        else if (ch == 2) OpenUrlAsync(OFFICIAL_URL);
        else if (ch == 3) {
            RemoveTrayIcon();
            FlushSettingsNow();
            quit_ = true;
        }
    }

    // -- Konum & ayar kaydetme -----------------------------------------------
    void RememberPosition() {
        if (!win || !mapped_ || minimized_) return;
        int l = 0, r = 0, t = 0, b = 0;
        if (ReadFrameExtents(win, l, r, t, b)) { ext_l_ = l; ext_t_ = t; }
        if (want_valid_) return; // konum düzeltmesi bitmeden kaydetme
        int cx = 0, cy = 0; Window ch;
        XTranslateCoordinates(G.dpy, win, G.root, 0, 0, &cx, &cy, &ch);
        std::lock_guard<std::mutex> lk(state_mtx_);
        settings_.has_pos = true;
        settings_.win_x = cx - ext_l_;
        settings_.win_y = cy - ext_t_;
    }

    void ApplyDesiredPosition() {
        if (!want_valid_) return;
        int l = 0, r = 0, t = 0, b = 0;
        if (ReadFrameExtents(win, l, r, t, b)) { ext_l_ = l; ext_t_ = t; }
        int cx = 0, cy = 0; Window ch;
        XTranslateCoordinates(G.dpy, win, G.root, 0, 0, &cx, &cy, &ch);
        int tx = want_x_ + ext_l_, ty = want_y_ + ext_t_;
        want_valid_ = false;
        if (cx != tx || cy != ty) XMoveWindow(G.dpy, win, tx, ty);
        XFlush(G.dpy);
    }

    void ScheduleSaveSettings() {
        {
            std::lock_guard<std::mutex> lk(save_mtx_);
            save_dirty_ = true;
        }
        save_cv_.notify_one();
    }

    void FlushSettingsNow() {
        AppSettings snap;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            snap = settings_;
        }
        {
            std::lock_guard<std::mutex> lk(save_mtx_);
            save_dirty_ = false;
        }
        std::lock_guard<std::mutex> wlk(write_mtx_);
        WriteIniAtomic(config_file_, snap);
    }

    void SaveThreadProc() {
        while (true) {
            std::unique_lock<std::mutex> lk(save_mtx_);
            save_cv_.wait(lk, [&]() { return save_dirty_ || save_stop_; });
            if (save_stop_) break;
            save_dirty_ = false;
            lk.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            std::lock_guard<std::mutex> wlk(write_mtx_);
            AppSettings snap;
            {
                std::lock_guard<std::mutex> slk(state_mtx_);
                snap = settings_;
            }
            WriteIniAtomic(config_file_, snap);
        }
    }

    // -- Tıklama durumu & global giriş dinleme ----------------------------------
    void SetLeftClicking(bool v) {
        std::lock_guard<std::mutex> click_lk(click_mtx_);
        bool en = false;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            en = settings_.left_enabled;
        }
        bool target = v && en;
        bool prev = left_clicking_.exchange(target);
        if (prev == target) return;
        if (DebugOn()) fprintf(stderr, "[QC %llu] sol tiklama %s\n", static_cast<unsigned long long>(TickMs() % 10000000), target ? "BASLADI" : "DURDU");
        if (left_engine_) left_engine_->SetActive(target);
    }

    void SetRightClicking(bool v) {
        std::lock_guard<std::mutex> click_lk(click_mtx_);
        bool en = false;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            en = settings_.right_enabled;
        }
        bool target = v && en;
        bool prev = right_clicking_.exchange(target);
        if (prev == target) return;
        if (DebugOn()) fprintf(stderr, "[QC %llu] sag tiklama %s\n", static_cast<unsigned long long>(TickMs() % 10000000), target ? "BASLADI" : "DURDU");
        if (right_engine_) right_engine_->SetActive(target);
    }

    void Toggle(bool left) {
        uint64_t now = TickMs();
        uint64_t& last = last_toggle_[left ? 0 : 1];
        if (now - last < 50) return;
        last = now;
        if (left) SetLeftClicking(!left_clicking_.load());
        else SetRightClicking(!right_clicking_.load());
    }

    void StartBackend() {
        left_engine_ = new ClickEngine(false, left_cps_, left_accel_);
        right_engine_ = new ClickEngine(true, right_cps_, right_accel_);
        save_thread_ = std::thread(&QuickClickerApp::SaveThreadProc, this);
        hook_thread_ = std::thread(&QuickClickerApp::HookThreadProc, this);
    }

    void Shutdown() {
        if (shut_down_) return;
        shut_down_ = true;

        hook_stop_.store(true);
        if (hook_thread_.joinable()) hook_thread_.join();

        delete left_engine_;  left_engine_ = nullptr;
        delete right_engine_; right_engine_ = nullptr;

        {
            std::lock_guard<std::mutex> lk(save_mtx_);
            save_stop_ = true;
        }
        save_cv_.notify_one();
        if (save_thread_.joinable()) save_thread_.join();

        RemoveTrayIcon();
        UnregisterWin(this);
        if (win) { XDestroyWindow(G.dpy, win); XFlush(G.dpy); win = 0; }
        if (mouse_bmp_) { cairo_surface_destroy(mouse_bmp_); mouse_bmp_ = nullptr; }
        if (icon_src_) { cairo_surface_destroy(icon_src_); icon_src_ = nullptr; }
    }

    // Dinlenen tarafi alir: 1 = sol, 2 = sag, 0 = dinlenmiyor
    int TakeListening() { return listen_side_.exchange(0); }

    void StartListening(int side) {
        if (left_press_bound_.load()) return; // bu tiklama az once tus olarak atandi
        listen_side_.store(side);
    }

    void Bind(bool isLeft, const std::wstring& name) {
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            (isLeft ? settings_.left_key : settings_.right_key) = name;
        }
        if (isLeft) SetLeftClicking(false);
        else SetRightClicking(false);
        if (DebugOn()) fprintf(stderr, "[QC] atandi: %s=%s\n", isLeft ? "sol" : "sag", WToUtf8(name).c_str());
        ScheduleSaveSettings();
        Invalidate();
    }

    void LogInput(const char* kind, unsigned code, const std::wstring& name, bool pressed) {
        if (!DebugOn()) return;
        std::string l, r;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            l = WToUtf8(settings_.left_key);
            r = WToUtf8(settings_.right_key);
            // yazdiklarin loga girmesin
            if (name != settings_.left_key && name != settings_.right_key) return;
        }
        fprintf(stderr, "[QC %llu] %s kod=%u ad=%s %s | sol=%s sag=%s\n",
            static_cast<unsigned long long>(TickMs() % 10000000), kind, code, WToUtf8(name).c_str(),
            pressed ? "BASILDI" : "birakildi", l.c_str(), r.c_str());
    }

    void OnMouseHookEvent(const std::wstring& btn, bool pressed) {
        LogInput("fare", 0, btn, pressed);
        if (pressed) {
            int side = TakeListening();
            if (btn == L"left") left_press_bound_.store(side > 0);
            if (side > 0) { Bind(side == 1, btn); return; }
        }

        bool hold = true, lEn = false, rEn = false;
        std::wstring lkStr, rkStr;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            hold = settings_.hold_mode;
            lEn = settings_.left_enabled;
            rEn = settings_.right_enabled;
            lkStr = settings_.left_key;
            rkStr = settings_.right_key;
        }
        if (hold) {
            if (btn == lkStr && lEn) { SetLeftClicking(pressed); }
            if (btn == rkStr && rEn) { SetRightClicking(pressed); }
        }
        else if (pressed) {
            if (btn == lkStr && lEn) { Toggle(true); }
            if (btn == rkStr && rEn) { Toggle(false); }
        }
    }

    void OnKeyHookEvent(unsigned kc, const std::wstring& kName, bool pressed) {
        LogInput("klavye", kc, kName, pressed);
        if (!pressed) {
            {
                std::lock_guard<std::mutex> lk(rep_mtx_);
                key_repeat_.erase(kName);
            }
            bool hold = false;
            std::wstring lkStr, rkStr;
            {
                std::lock_guard<std::mutex> lk(state_mtx_);
                hold = settings_.hold_mode;
                lkStr = settings_.left_key;
                rkStr = settings_.right_key;
            }
            if (hold) {
                if (!kName.empty() && kName == lkStr) SetLeftClicking(false);
                if (!kName.empty() && kName == rkStr) SetRightClicking(false);
            }
            return;
        }

        // Atama: birakma olaylari yukarida islendi, burada yalnizca basma var
        {
            int side = TakeListening();
            if (side > 0) { Bind(side == 1, (kName == L"esc") ? L"" : kName); return; }
        }

        // Auto-repeat filtresi (300 ms)
        {
            uint64_t now = TickMs();
            std::lock_guard<std::mutex> lk(rep_mtx_);
            auto it = key_repeat_.find(kName);
            if (it != key_repeat_.end() && (now - it->second) < 300) {
                it->second = now;
                return;
            }
            key_repeat_[kName] = now;
        }

        bool hold = true, lEn = false, rEn = false;
        std::wstring lkStr, rkStr;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            hold = settings_.hold_mode;
            lEn = settings_.left_enabled;
            rEn = settings_.right_enabled;
            lkStr = settings_.left_key;
            rkStr = settings_.right_key;
        }

        if (kName == lkStr && lEn) {
            if (hold) SetLeftClicking(true);
            else Toggle(true);
        }
        if (kName == rkStr && rEn) {
            if (hold) SetRightClicking(true);
            else Toggle(false);
        }
    }

    // /dev/input üzerinden sistem genelinde klavye + fare dinleme
    static bool HasKeys(int fd) {
        unsigned long bits = 0;
        return ioctl(fd, EVIOCGBIT(0, sizeof(bits)), &bits) >= 0 && (bits & (1UL << EV_KEY));
    }

    // Çekirdek yalnızca tuş olaylarını göndersin: fare hareketi tamponu taşırmaz
    static void ConfigureDevice(int fd) {
        unsigned char types[(EV_CNT + 7) / 8] = {};
        types[EV_SYN / 8] |= 1 << (EV_SYN % 8);
        types[EV_KEY / 8] |= 1 << (EV_KEY % 8);
        input_mask m{};
        m.type = 0; // olay turu maskesi
        m.codes_size = sizeof(types);
        m.codes_ptr = reinterpret_cast<uintptr_t>(types);
        ioctl(fd, EVIOCSMASK, &m);
        int clk = CLOCK_MONOTONIC;
        ioctl(fd, EVIOCSCLOCKID, &clk);
    }

    void HookThreadProc() {
        TryRaiseThreadPriority();
        Display* d = XOpenDisplay(nullptr); // yalnızca tuş adları için
        if (!d) return;
        std::map<std::string, int> devs;
        std::map<int, std::set<unsigned>> held; // aygit -> basili tus kodlari
        ReleaseFilter filter;
        uint64_t next_scan = 0;
        bool warned = false;
        std::vector<pollfd> fds;

        bool started = false;

        auto deliver_due = [&](uint64_t now) {
            for (unsigned code : filter.Due(now)) HandleInput(d, code, false);
        };
        auto feed = [&](std::set<unsigned>& down, unsigned code, bool pressed, uint64_t when) {
            deliver_due(when);
            if (pressed) {
                down.insert(code);
                if (filter.Press(code)) HandleInput(d, code, true);
                else if (DebugOn()) fprintf(stderr, "[QC] kisa kopma yok sayildi, kod=%u\n", code);
            }
            else {
                down.erase(code);
                filter.Release(code, when);
            }
        };

        // cekirdegin bildirdigi gercek durum ile bizimkini esitle
        auto resync = [&](int fd, std::set<unsigned>& down) {
            unsigned char keys[KEY_MAX / 8 + 1] = {};
            if (ioctl(fd, EVIOCGKEY(sizeof(keys)), keys) < 0) return;
            for (unsigned code = 1; code < KEY_MAX; ++code) {
                bool is_down = (keys[code / 8] & (1 << (code % 8))) != 0;
                if (is_down != (down.count(code) > 0)) feed(down, code, is_down, TickMs());
            }
        };

        while (!hook_stop_.load()) {
            if (TickMs() >= next_scan) { // sonradan takılan aygıtlar
                next_scan = TickMs() + 2000;
                for (int i = 0; i < 64; ++i) {
                    std::string path = "/dev/input/event" + std::to_string(i);
                    if (devs.count(path)) continue;
                    int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
                    if (fd < 0) continue;
                    char name[256] = {};
                    ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
                    if (!HasKeys(fd) || strcmp(name, VIRTUAL_NAME) == 0) { close(fd); continue; }
                    ConfigureDevice(fd);
                    devs[path] = fd;
                    if (started) resync(fd, held[fd]);
                    if (DebugOn()) fprintf(stderr, "[QC] aygit: %s (%s)\n", name, path.c_str());
                }
                if (devs.empty() && !warned) {
                    warned = true;
                    fprintf(stderr, "Quick Clicker: /dev/input okunamiyor (izin gerekli).\n");
                }
            }

            started = true;

            fds.clear();
            for (auto& kv : devs) fds.push_back({ kv.second, POLLIN, 0 });
            poll(fds.data(), fds.size(), filter.Timeout(TickMs(), 50));

            for (auto it = devs.begin(); it != devs.end();) {
                const int fd = it->second;
                std::set<unsigned>& down = held[fd];
                input_event ev;
                ssize_t n;
                while ((n = read(fd, &ev, sizeof(ev))) == static_cast<ssize_t>(sizeof(ev))) {
                    uint64_t now = TickMs();
                    uint64_t when = static_cast<uint64_t>(ev.input_event_sec) * 1000u + ev.input_event_usec / 1000;
                    if (when > now + 1000 || when + 10000 < now) when = now;
                    if (ev.type == EV_SYN && ev.code == SYN_DROPPED) { resync(fd, down); continue; }
                    if (ev.type != EV_KEY || ev.value == 2) continue; // 2 = otomatik tekrar
                    feed(down, ev.code, ev.value == 1, when);
                }
                if (n < 0 && errno != EAGAIN && errno != EINTR) { // aygıt çıkarıldı
                    if (DebugOn()) fprintf(stderr, "[QC] aygit KOPTU: %s\n", it->first.c_str());
                    for (unsigned code : down) filter.Release(code, TickMs());
                    held.erase(fd);
                    close(fd);
                    it = devs.erase(it);
                    next_scan = TickMs() + 100;
                }
                else ++it;
            }
            deliver_due(TickMs());
        }
        for (auto& kv : devs) close(kv.second);
        XCloseDisplay(d);
    }

    void HandleInput(Display* d, unsigned code, bool pressed) {
        if (code >= BTN_MISC && code < KEY_OK) { // düğmeler
            const wchar_t* nm = nullptr;
            switch (code) {
            case BTN_LEFT:    nm = L"left"; break;
            case BTN_RIGHT:   nm = L"right"; break;
            case BTN_MIDDLE:  nm = L"middle"; break;
            case BTN_SIDE:    nm = L"x1"; break;
            case BTN_EXTRA:   nm = L"x2"; break;
            case BTN_FORWARD: nm = L"mouse10"; break;
            case BTN_BACK:    nm = L"mouse11"; break;
            case BTN_TASK:    nm = L"mouse12"; break;
            default: break;
            }
            if (nm) OnMouseHookEvent(nm, pressed);
            return;
        }
        unsigned kc = code + 8; // X tuş kodu
        std::wstring name = kc < 256 ? KeycodeToName(d, kc) : L"vk_" + std::to_wstring(kc);
        OnKeyHookEvent(kc, name, pressed);
    }

    // Durum
    int content_h_logical_ = BASE_H;
    int mouse_disp_w_ = 160, mouse_disp_h_ = 220, mouse_y_ = 228, keys_y_ = 468, cps_y_ = 572;

    std::wstring config_dir_, config_file_;
    AppSettings settings_;
    std::mutex state_mtx_;

    std::atomic<int> left_cps_{ 10 }, right_cps_{ 10 }, left_accel_{ 100 }, right_accel_{ 100 };
    std::atomic<bool> left_clicking_{ false }, right_clicking_{ false };
    std::atomic<int> listen_side_{ 0 };
    std::atomic<bool> left_press_bound_{ false };
    uint64_t last_toggle_[2] = { 0, 0 }; // yalnizca dinleme is parcacigi
    std::mutex click_mtx_, write_mtx_;

    HitId hover_ = HIT_NONE;
    HitId drag_id_ = HIT_NONE;
    bool hand_ = false;
    bool shut_down_ = false;
    bool quit_ = false;
    bool mapped_ = false, minimized_ = false;

    int tray_x_ = 0, tray_y_ = 0;
    bool tray_due_set_ = false;
    Clock::time_point tray_due_{};
    bool posfix_set_ = false;
    Clock::time_point posfix_due_{};
    bool want_valid_ = false;
    int want_x_ = 0, want_y_ = 0;
    int ext_l_ = 0, ext_t_ = 0;

    cairo_surface_t* icon_src_ = nullptr;
    cairo_surface_t* mouse_bmp_ = nullptr;
    TrayIcon* tray_ = nullptr;

    ClickEngine* left_engine_ = nullptr;
    ClickEngine* right_engine_ = nullptr;

    std::mutex save_mtx_;
    std::condition_variable save_cv_;
    bool save_dirty_ = false, save_stop_ = false;
    std::thread save_thread_;

    std::atomic<bool> hook_stop_{ false };
    std::thread hook_thread_;

    std::mutex rep_mtx_;
    std::unordered_map<std::wstring, uint64_t> key_repeat_;
};

// ---------------------------------------------------------------------------
// TrayIcon uygulaması
// ---------------------------------------------------------------------------
TrayIcon* TrayIcon::Create(QuickClickerApp* app, cairo_surface_t* icon) {
    Window owner = XGetSelectionOwner(G.dpy, G.TRAY_SEL);
    if (owner == None) return nullptr; // sistem tepsisi yok: pencere normal simge durumuna iner
    TrayIcon* t = new TrayIcon();
    t->app_ = app;
    t->icon_ = icon;
    t->w = t->h = 24;
    XSetWindowAttributes a{};
    a.background_pixmap = ParentRelative;
    a.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | StructureNotifyMask;
    t->win = XCreateWindow(G.dpy, G.root, 0, 0, 24, 24, 0, CopyFromParent, InputOutput, CopyFromParent,
        CWBackPixmap | CWEventMask, &a);
    std::wstring tip = std::wstring(L"Quick Clicker ") + APP_VERSION;
    SetTitle(t->win, tip);
    unsigned long info[2] = { 0, 1 }; // XEMBED sürüm 0, XEMBED_MAPPED
    XChangeProperty(G.dpy, t->win, G.XEMBED_INFO, G.XEMBED_INFO, 32, PropModeReplace, reinterpret_cast<unsigned char*>(info), 2);
    RegisterWin(t);

    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = owner;
    ev.xclient.message_type = G.TRAY_OPCODE;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = CurrentTime;
    ev.xclient.data.l[1] = 0; // SYSTEM_TRAY_REQUEST_DOCK
    ev.xclient.data.l[2] = static_cast<long>(t->win);
    XSendEvent(G.dpy, owner, False, NoEventMask, &ev);
    XSync(G.dpy, False);
    t->Invalidate();
    return t;
}

void TrayIcon::OnEvent(XEvent& e) {
    switch (e.type) {
    case Expose:
        if (e.xexpose.count == 0) dirty.store(true);
        break;
    case ConfigureNotify:
        if (e.xconfigure.width > 0 && e.xconfigure.height > 0) { w = e.xconfigure.width; h = e.xconfigure.height; }
        dirty.store(true);
        break;
    case ButtonPress:
        if (e.xbutton.button == Button1 && last_release_ != 0 && TickMs() - last_release_ < 400) {
            last_release_ = 0;
            app_->TrayDoubleClick(); // bu nesneyi siler; sonra dokunma
        }
        break;
    case ButtonRelease:
        app_->TrayAt(e.xbutton.x_root, e.xbutton.y_root);
        if (e.xbutton.button == Button1) { last_release_ = TickMs(); app_->TraySingleClick(); }
        else if (e.xbutton.button == Button3) app_->TrayRightClick();
        break;
    }
}

// ---------------------------------------------------------------------------
// CpsDialog / SettingsDialog çalıştırma
// ---------------------------------------------------------------------------
bool CpsDialog::Run(Window parent, int& outVal) {
    ModalScope ms;
    w = S(340);
    h = S(200);
    FrameRect pr = GetFrameRect(parent);
    int fw = w, fh = h + (pr.bottom - pr.top) - (0);
    (void)fh;
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;
    win = CreateXWindow(K_DIALOG, x, y, w, h, T("cps_title"), parent);
    (void)fw;
    RegisterWin(this);
    XMapRaised(G.dpy, win);
    XSetInputFocus(G.dpy, win, RevertToParent, CurrentTime);
    Invalidate();
    while (!done_ && !g_sigquit.load()) PumpOnce();
    UnregisterWin(this);
    XDestroyWindow(G.dpy, win);
    XFlush(G.dpy);
    SendActivate(parent);
    outVal = result_;
    return accepted_;
}

void SettingsDialog::OnEvent(XEvent& e) {
    switch (e.type) {
    case Expose: if (e.xexpose.count == 0) dirty.store(true); break;
    case MotionNotify: {
        int hv = HitTest(e.xmotion.x, e.xmotion.y);
        if (hv != hover_) { hover_ = hv; Invalidate(); }
        SetCursorHand(win, hv != 0, hand_);
        break;
    }
    case LeaveNotify:
        if (hover_ != 0) { hover_ = 0; Invalidate(); }
        SetCursorHand(win, false, hand_);
        break;
    case ButtonPress: {
        if (e.xbutton.button != Button1) break;
        int hv = HitTest(e.xbutton.x, e.xbutton.y);
        if (hv == 1) {
            app_->SetLanguage(Lang::TR);
            SetTitle(win, T("settings_win"));
            Invalidate();
        }
        else if (hv == 2) {
            app_->SetLanguage(Lang::EN);
            SetTitle(win, T("settings_win"));
            Invalidate();
        }
        else if (hv == 3) {
            app_->ResetToDefaults();
            reset_done_ = true;
            Invalidate();
        }
        else if (hv >= 10 && hv < 14) {
            uint64_t now = TickMs();
            if (now - last_link_tick_ >= 800) {
                last_link_tick_ = now;
                OpenUrlAsync(SOCIAL_LINKS[hv - 10].url);
            }
        }
        break;
    }
    case KeyPress:
        if (XLookupKeysym(&e.xkey, 0) == XK_Escape) done_ = true;
        break;
    case ClientMessage:
        if (static_cast<Atom>(e.xclient.data.l[0]) == G.WM_DELETE) done_ = true;
        break;
    }
}

void SettingsDialog::Paint(cairo_t* c) {
    SetCol(c, COL_BG); cairo_paint(c);

    DrawText(c, T("settings_title"), { (float)S(22), (float)S(20), (float)S(300), (float)S(26) },
        FONT_UI, PT(13.5), W_BOLD, COL_WHITE, AL_NEAR, AL_CENTER);

    // "Quick Clicker v1.0"
    {
        double p1 = PT(8.5), p2 = PT(9.5);
        double b1 = MeasureW(c, L"Quick Clicker ", FONT_UI, p1, W_REGULAR);
        double b2 = MeasureW(c, APP_VERSION, FONT_UI, p2, W_BOLD);
        float sx = static_cast<float>((w - (b1 + b2)) * 0.5);
        DrawTextAt(c, L"Quick Clicker ", sx, (float)S(50), FONT_UI, p1, W_REGULAR, COL_SUBTLE);
        DrawTextAt(c, APP_VERSION, static_cast<float>(sx + b1), (float)S(48), FONT_UI, p2, W_BOLD, COL_ACCENT_TEXT);
    }

    // Dil kutusu
    FillRR(c, { (float)S(22), (float)S(84), (float)S(436), (float)S(84) }, (float)S(8), COL_CARD);
    DrawText(c, T("lang_label"), { (float)S(36), (float)S(92), (float)S(200), (float)S(20) },
        FONT_UI, PT(8.0), W_BOLD, COL_MUTED, AL_NEAR, AL_CENTER);
    FillRR(c, { (float)S(36), (float)S(117), (float)S(408), (float)S(40) }, (float)S(8), COL_MENU_BG);

    bool isTr = (app_->GetLanguage() == Lang::TR);
    {
        RectF r1 = RLangTr();
        if (isTr) FillRR(c, r1, (float)S(6), hover_ == 1 ? COL_ACCENT_HOV : COL_ACCENT);
        else if (hover_ == 1) FillRR(c, r1, (float)S(6), COL_BTN_DARK);
        DrawText(c, L"T\u00fcrk\u00e7e", r1, FONT_UI, PT(9.5), W_BOLD, isTr ? COL_WHITE : COL_INACTIVE, AL_CENTER, AL_CENTER);

        RectF r2 = RLangEn();
        if (!isTr) FillRR(c, r2, (float)S(6), hover_ == 2 ? COL_ACCENT_HOV : COL_ACCENT);
        else if (hover_ == 2) FillRR(c, r2, (float)S(6), COL_BTN_DARK);
        DrawText(c, L"English", r2, FONT_UI, PT(9.5), W_BOLD, !isTr ? COL_WHITE : COL_INACTIVE, AL_CENTER, AL_CENTER);
    }

    // Ayar dosyası kutusu
    FillRR(c, { (float)S(22), (float)S(182), (float)S(436), (float)S(66) }, (float)S(8), COL_CARD);
    DrawText(c, T("file_label"), { (float)S(36), (float)S(190), (float)S(260), (float)S(18) },
        FONT_UI, PT(8.0), W_BOLD, COL_MUTED, AL_NEAR, AL_CENTER);
    DrawText(c, cfg_path_, { (float)S(36), (float)S(210), (float)S(408), (float)S(30) },
        FONT_UI, PT(8.0), W_REGULAR, COL_SUBTLE, AL_NEAR, AL_NEAR);

    // Sıfırlama kutusu
    FillRR(c, { (float)S(22), (float)S(262), (float)S(436), (float)S(120) }, (float)S(8), COL_CARD);
    DrawText(c, T("reset_label"), { (float)S(36), (float)S(268), (float)S(300), (float)S(18) },
        FONT_UI, PT(8.0), W_BOLD, COL_MUTED, AL_NEAR, AL_CENTER);
    DrawText(c, T("reset_desc"), { (float)S(36), (float)S(284), (float)S(400), (float)S(18) },
        FONT_UI, PT(8.5), W_REGULAR, COL_DESC, AL_NEAR, AL_CENTER);
    {
        RectF rr = RReset();
        FillRR(c, rr, (float)S(6), hover_ == 3 ? COL_DARK_HOVER : COL_ICON_BOX);
        StrokeRR(c, rr, (float)S(6), COL_ACCENT, 1.0f);
        DrawText(c, T("reset_btn"), rr, FONT_UI, PT(9.0), W_BOLD, COL_ACCENT_TEXT, AL_CENTER, AL_CENTER);
    }
    if (reset_done_) {
        DrawText(c, T("reset_done"), { (float)S(36), (float)S(350), (float)S(408), (float)S(22) },
            FONT_UI, PT(8.5), W_BOLD, COL_WHITE, AL_CENTER, AL_CENTER);
    }

    // Sosyal medya
    DrawText(c, T("social_title"), { (float)S(22), (float)S(400), (float)S(300), (float)S(24) },
        FONT_UI, PT(13.0), W_BOLD, COL_WHITE, AL_NEAR, AL_CENTER);
    DrawText(c, T("social_sub"), { (float)S(22), (float)S(426), (float)S(400), (float)S(20) },
        FONT_UI, PT(8.5), W_REGULAR, COL_SUBTLE, AL_NEAR, AL_CENTER);

    for (int i = 0; i < 4; ++i) {
        RectF cr = RSocial(i);
        bool on = (hover_ == 10 + i);
        FillRR(c, cr, (float)S(14), on ? COL_SOCIAL_HOV : COL_SOCIAL_BG);
        StrokeRR(c, cr, (float)S(14), on ? COL_ACCENT : COL_SOCIAL_BDR, 1.0f);

        RectF ib{ cr.X + (float)S(12), cr.Y + (float)S(12), (float)S(38), (float)S(38) };
        FillRR(c, ib, (float)S(10), COL_ICON_BOX);
        DrawSocialIcon(c, i, ib);

        DrawText(c, SOCIAL_LINKS[i].name, { cr.X + (float)S(60), cr.Y + (float)S(11), cr.Width - (float)S(68), (float)S(20) },
            FONT_UI, PT(9.5), W_BOLD, COL_WHITE, AL_NEAR, AL_CENTER);
        DrawText(c, SOCIAL_LINKS[i].handle, { cr.X + (float)S(60), cr.Y + (float)S(31), cr.Width - (float)S(68), (float)S(18) },
            FONT_UI, PT(8.0), W_REGULAR, RGB(122, 122, 122), AL_NEAR, AL_CENTER);
    }
}

bool SettingsDialog::Run(Window parent) {
    ModalScope ms;
    w = S(480);
    h = S(616);
    FrameRect pr = GetFrameRect(parent);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;
    x = std::max(0, std::min<int>(x, DisplayWidth(G.dpy, G.scr) - w));
    y = std::max(0, std::min<int>(y, DisplayHeight(G.dpy, G.scr) - h - 40));
    win = CreateXWindow(K_DIALOG, x, y, w, h, T("settings_win"), parent);
    RegisterWin(this);
    XMapRaised(G.dpy, win);
    XSetInputFocus(G.dpy, win, RevertToParent, CurrentTime);
    Invalidate();
    while (!done_ && !g_sigquit.load()) PumpOnce();
    UnregisterWin(this);
    XDestroyWindow(G.dpy, win);
    XFlush(G.dpy);
    SendActivate(parent);
    return true;
}

void SettingsDialog::Show(Window parent, QuickClickerApp* app, const std::wstring& cfgPath) {
    SettingsDialog dlg(app, cfgPath);
    dlg.Run(parent);
}

// ---------------------------------------------------------------------------
// GİRİŞ NOKTASI
// ---------------------------------------------------------------------------
static int XErrorIgnore(Display*, XErrorEvent*) { return 0; }

int main() {
    XInitThreads();
    G.dpy = XOpenDisplay(nullptr);
    if (!G.dpy) {
        fprintf(stderr, "Quick Clicker: X11 ekranina baglanilamadi (DISPLAY ayarli mi? Wayland yerine X11 oturumu gerekir).\n");
        return 1;
    }
    XSetErrorHandler(XErrorIgnore);
    G.scr = DefaultScreen(G.dpy);
    G.root = RootWindow(G.dpy, G.scr);
    G.vis = DefaultVisual(G.dpy, G.scr);
    auto A = [&](const char* n) { return XInternAtom(G.dpy, n, False); };
    G.WM_DELETE = A("WM_DELETE_WINDOW");
    G.WM_PROTOCOLS = A("WM_PROTOCOLS");
    G.NET_WM_NAME = A("_NET_WM_NAME");
    G.UTF8 = A("UTF8_STRING");
    G.NET_WM_ICON = A("_NET_WM_ICON");
    G.NET_WM_STATE = A("_NET_WM_STATE");
    G.NET_STATE_MODAL = A("_NET_WM_STATE_MODAL");
    G.NET_STATE_HIDDEN = A("_NET_WM_STATE_HIDDEN");
    G.NET_WM_TYPE = A("_NET_WM_WINDOW_TYPE");
    G.TYPE_DIALOG = A("_NET_WM_WINDOW_TYPE_DIALOG");
    G.TYPE_NORMAL = A("_NET_WM_WINDOW_TYPE_NORMAL");
    G.MOTIF = A("_MOTIF_WM_HINTS");
    G.GTK_VARIANT = A("_GTK_THEME_VARIANT");
    G.NET_FRAME_EXTENTS = A("_NET_FRAME_EXTENTS");
    G.NET_ACTIVE = A("_NET_ACTIVE_WINDOW");
    G.WM_STATE = A("WM_STATE");
    G.XEMBED_INFO = A("_XEMBED_INFO");
    G.TRAY_OPCODE = A("_NET_SYSTEM_TRAY_OPCODE");
    char selname[64];
    snprintf(selname, sizeof(selname), "_NET_SYSTEM_TRAY_S%d", G.scr);
    G.TRAY_SEL = A(selname);
    G.hand = XCreateFontCursor(G.dpy, XC_hand2);

    // DPI (Xft.dpi): pencere ve yazı ölçekleri Windows sürümündeki 96 DPI mantığıyla aynı
    {
        int dpi = 96;
        if (const char* rm = XResourceManagerString(G.dpy)) {
            if (const char* p = strstr(rm, "Xft.dpi:")) {
                double v = atof(p + 8);
                if (v >= 48.0 && v <= 480.0) dpi = static_cast<int>(std::lround(v));
            }
        }
        G.dpi = dpi;
        g_dpi = dpi;
    }

    G.wakefd = eventfd(0, EFD_NONBLOCK);
    signal(SIGINT, OnSignal);
    signal(SIGTERM, OnSignal);
    signal(SIGPIPE, SIG_IGN);

    if (!OpenVirtualMouse()) {
        fprintf(stderr, "Quick Clicker: /dev/uinput acilamadi (izin gerekli), tiklama gonderilemez.\n");
    }

    TuneProcess();

    int exitCode = 0;
    {
        QuickClickerApp app;
        g_app = &app;
        if (app.Init()) exitCode = app.MessageLoop();
        g_app = nullptr;
    }

    if (g_uinput >= 0) { ioctl(g_uinput, UI_DEV_DESTROY); close(g_uinput); }
    if (G.wakefd >= 0) close(G.wakefd);
    XCloseDisplay(G.dpy);
    return exitCode;
}
