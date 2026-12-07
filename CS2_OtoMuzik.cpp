#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <tlhelp32.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <fstream>
#include <string>
#include <vector>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <cctype>
#include <cwctype>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

// Kontrol ve Menu Kimlikleri
enum ControlID {
    ID_CHK_MEDIA_PAUSE = 101,
    ID_CHK_MUSIC_VOL,
    ID_CHK_BOMB_MODE,
    ID_CHK_WARMUP,
    ID_CHK_FREEZETIME,
    ID_CHK_ROUND_OVER,
    ID_CHK_GAME_VOL,
    ID_BTN_HOTKEY,
    ID_BTN_LANG_TR,
    ID_BTN_LANG_EN,
    ID_BTN_STEAM_CMD,
    ID_BTN_TRAY,
    ID_TRAY_OPEN = 201,
    ID_TRAY_EXIT = 202,
    ID_HOTKEY_TOGGLE = 301
};

enum AppLang {
    LANG_TR = 0,
    LANG_EN = 1
};

enum StatusMsgKind {
    MSG_INIT = 0,
    MSG_READY_GSI,
    MSG_CFG_MISSING,
    MSG_NET_ERR,
    MSG_PORT_BUSY,
    MSG_KEY_BUSY,
    MSG_AUTO_ON,
    MSG_AUTO_OFF,
    MSG_STEAM_COPIED,
    MSG_BOMB_MODE,
    MSG_ROUND_MODE,
    MSG_DEAD_MODE
};

constexpr UINT WM_APP_STATUS = WM_APP + 1;
constexpr UINT WM_APP_TRAY = WM_APP + 2;
constexpr UINT WM_APP_WAKEUP = WM_APP + 3;
constexpr UINT WM_APP_EXIT = WM_APP + 4;
constexpr UINT WM_APP_HOTKEY = WM_APP + 5;
constexpr UINT_PTR IDT_ANIM = 1;

// Renk Paleti (Koyu Gri Uzerine Violet)
const COLORREF COL_BG_DARK = RGB(18, 18, 22);     // #121216 Ana koyu gri arka plan
const COLORREF COL_CARD_BG = RGB(26, 26, 33);     // #1A1A21 Yukseltilmis kart grisi
const COLORREF COL_CARD_HOVER = RGB(33, 33, 42);     // #21212A Satir uzerine gelince
const COLORREF COL_CARD_BORDER = RGB(44, 44, 56);     // #2C2C38 Ince kart cercevesi
const COLORREF COL_STATUS_BG = RGB(22, 22, 28);     // #16161C Alt durum kutusu
const COLORREF COL_VIOLET = RGB(139, 92, 246);   // #8B5CF6 Ana Violet
const COLORREF COL_VIOLET_LIGHT = RGB(167, 139, 250);  // #A78BFA Parlak Violet
const COLORREF COL_VIOLET_DARK = RGB(68, 44, 128);    // #442C80 Pasif/Alt Violet
const COLORREF COL_VIOLET_GLOW = RGB(52, 36, 92);     // #34245C Daire halesi
const COLORREF COL_TRACK_OFF = RGB(46, 46, 58);     // #2E2E3A Kapali anahtar zemini
const COLORREF COL_TEXT_MAIN = RGB(243, 244, 246);  // #F3F4F6 Ana yazi
const COLORREF COL_TEXT_MUTED = RGB(156, 163, 175);  // #9CA3AF Ikincil yazi

// Canli Ayar Degiskenleri
static std::atomic<int>  g_lang{ LANG_TR };
static std::atomic<bool> g_enableMediaPause{ true };
static std::atomic<bool> g_enableMusicVol{ true };
static std::atomic<bool> g_enableBombMode{ true };
static std::atomic<bool> g_allowWarmup{ true };
static std::atomic<bool> g_allowFreezeTime{ true };
static std::atomic<bool> g_allowRoundOver{ true };
static std::atomic<bool> g_enableGameVol{ true };

static std::atomic<int>  g_aliveGameVol{ 100 };
static std::atomic<int>  g_deadGameVol{ 25 };
static std::atomic<int>  g_aliveMusicVol{ 15 };
static std::atomic<int>  g_deadMusicVol{ 100 };

// Kisayol (Klavye + Mouse) ve Genel Aktiflik Durumu
static std::atomic<UINT> g_hotkeyVk{ VK_F9 };
static std::atomic<bool> g_masterActive{ true };
static std::atomic<bool> g_forceResync{ false };
static std::atomic<bool> g_waitingForHotkey{ false };
static HHOOK             g_mouseHook = nullptr;

// Son Durum Bilgisi (Dil Degistiginde Aninda Cevrilebilmesi Icin)
static std::mutex    g_statusMutex;
static StatusMsgKind g_lastStatusKind = MSG_INIT;
static int           g_lastStatusVal1 = 0;
static int           g_lastStatusVal2 = 0;
static int           g_lastReasonCode = 0; // 0: Olu, 1: Isinma, 2: Ara, 3: Raund Sonu, 4: Bekleme

// Mac Durumu ve Olay Tabanli Yumusak Ses Gecisi (Event-Driven Fader)
// -1: Bekleniyor, 0: Olu/Bekleme, 1: Aktif Raund, 2: Bomba Kuruldu (Odak Modu)
static std::atomic<int>   g_currentState{ -1 };
static std::atomic<float> g_targetGameVol{ -1.0f };
static std::atomic<float> g_targetMusicVol{ -1.0f };
static std::atomic<float> g_currentGameVol{ -1.0f };
static std::atomic<float> g_currentMusicVol{ -1.0f };

static std::mutex              g_faderMutex;
static std::condition_variable g_faderCv;
static bool                    g_faderWake = false;

static std::atomic<bool>  g_running{ true };
static SOCKET             g_serverSocket = INVALID_SOCKET;
static std::mutex         g_musicPidMutex;
static std::vector<DWORD> g_trackedMusicPids;

// Pencere, Ikon ve UI Durumlari
static HWND   hMainWnd = nullptr;
static HWND   hStatusLabel = nullptr;
static HICON  hAppIconBig = nullptr;
static HICON  hAppIconSmall = nullptr;
static HFONT  hFontTitle = nullptr;
static HFONT  hFontSub = nullptr;
static HFONT  hFontSection = nullptr;
static HFONT  hFontRegular = nullptr;
static HFONT  hFontBold = nullptr;
static HBRUSH hBgBrush = nullptr;
static HBRUSH hCardBrush = nullptr;
static HBRUSH hStatusBrush = nullptr;
static bool   g_inTray = false;
static bool   g_animTimerRunning = false;

// Animasyon Degiskenleri (Yalnizca Etkilesim Sirasinda Calisir)
static float g_toggleAnim[7] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
static float g_toggleHover[7] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
static float g_sliderHover[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static float g_sliderAnim[4] = { 100.0f, 25.0f, 15.0f, 100.0f };
static float g_btnHover[5] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }; // 0: Hotkey, 1: TR, 2: EN, 3: SteamCmd, 4: Tray
static int   g_draggingSlider = -1;

// 4 Ozel Violet Kaydirici Konumu
static const RECT g_sliderRects[4] = {
    { 34, 410, 446, 432 }, // 0: Hayattayken CS2 Sesi
    { 34, 458, 446, 480 }, // 1: Olunce CS2 Sesi
    { 34, 506, 446, 528 }, // 2: Hayattayken Sarki Sesi
    { 34, 554, 446, 576 }  // 3: Olunce Sarki Sesi
};

// ============================================================================
// COK DILLI METINLER (TR / EN)
// ============================================================================
inline bool isEn() {
    return g_lang.load() == LANG_EN;
}

const wchar_t* trStr(const wchar_t* trText, const wchar_t* enText) {
    return isEn() ? enText : trText;
}

std::wstring getKeyDisplayName(UINT vk) {
    if (vk == VK_MBUTTON)  return L"Mouse 3";
    if (vk == VK_XBUTTON1) return L"Mouse 4";
    if (vk == VK_XBUTTON2) return L"Mouse 5";

    if (vk >= VK_F1 && vk <= VK_F24) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    if (vk == VK_PAUSE)  return L"Pause";
    if (vk == VK_INSERT) return L"Insert";
    if (vk == VK_DELETE) return L"Delete";
    if (vk == VK_HOME)   return L"Home";
    if (vk == VK_END)    return L"End";
    if (vk == VK_PRIOR)  return L"PgUp";
    if (vk == VK_NEXT)   return L"PgDn";

    UINT scanCode = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t name[64] = {};
    if (GetKeyNameTextW(static_cast<LONG>(scanCode << 16), name, 64) > 0) {
        return std::wstring(name);
    }
    return std::wstring(trStr(L"Tuş ", L"Key ")) + std::to_wstring(vk);
}

std::wstring formatStatusText(StatusMsgKind kind, int v1, int v2, int reasonCode) {
    bool en = isEn();
    std::wstring keyName = getKeyDisplayName(g_hotkeyVk.load());

    switch (kind) {
    case MSG_INIT:
        return en ? L"Starting..." : L"Başlatılıyor...";
    case MSG_READY_GSI:
        return en ? L"Ready • Waiting for CS2 (127.0.0.1:3000)" : L"Hazır • CS2 bekleniyor (127.0.0.1:3000)";
    case MSG_CFG_MISSING:
        return en ? L"Warning • CS2 cfg folder not found" : L"Uyarı • CS2 cfg klasörü bulunamadı";
    case MSG_NET_ERR:
        return en ? L"Error • Network service failed" : L"Hata • Ağ servisi başlatılamadı";
    case MSG_PORT_BUSY:
        return en ? L"Error • Port 3000 is in use" : L"Hata • 3000 portu kullanımda";
    case MSG_KEY_BUSY:
        return en ? L"Key is in use by another app!" : L"Bu tuş başka bir programda kullanımda!";
    case MSG_AUTO_ON:
        return en ? (L"Automation ACTIVE (" + keyName + L")") : (L"Otomasyon AKTİF (" + keyName + L")");
    case MSG_AUTO_OFF:
        return en ? (L"Automation PAUSED (" + keyName + L")") : (L"Otomasyon DURAKLATILDI (" + keyName + L")");
    case MSG_STEAM_COPIED:
        return en ? L"Steam command copied! (Paste it)" : L"Steam komutu kopyalandı! (Yapıştırın)";
    case MSG_BOMB_MODE:
        return en ? L"BOMB • Focus Mode (CS2: %100 | Music: %0)" : L"BOMBA • Odak Modu (CS2: %100 | Şarkı: %0)";
    case MSG_ROUND_MODE:
        return en
            ? (L"ROUND • CS2: %" + std::to_wstring(v1) + L" | Music: %" + std::to_wstring(v2))
            : (L"RAUND • CS2: %" + std::to_wstring(v1) + L" | Şarkı: %" + std::to_wstring(v2));
    case MSG_DEAD_MODE: {
        std::wstring reason;
        if (en) {
            reason = L"DEAD";
            if (reasonCode == 1) reason = L"WARMUP";
            else if (reasonCode == 2) reason = L"BREAK";
            else if (reasonCode == 3) reason = L"ROUND END";
            else if (reasonCode == 4) reason = L"FREEZETIME";
            return reason + L" • CS2: %" + std::to_wstring(v1) + L" | Music: %" + std::to_wstring(v2);
        }
        else {
            reason = L"ÖLÜ";
            if (reasonCode == 1) reason = L"ISINMA";
            else if (reasonCode == 2) reason = L"ARA";
            else if (reasonCode == 3) reason = L"RAUND SONU";
            else if (reasonCode == 4) reason = L"BEKLEME";
            return reason + L" • CS2: %" + std::to_wstring(v1) + L" | Şarkı: %" + std::to_wstring(v2);
        }
    }
    }
    return L"";
}

void postStatusKind(StatusMsgKind kind, int v1 = 0, int v2 = 0, int reasonCode = 0) {
    {
        std::lock_guard<std::mutex> lk(g_statusMutex);
        g_lastStatusKind = kind;
        g_lastStatusVal1 = v1;
        g_lastStatusVal2 = v2;
        g_lastReasonCode = reasonCode;
    }

    if (!hMainWnd || !IsWindow(hMainWnd)) return;
    std::wstring formatted = formatStatusText(kind, v1, v2, reasonCode);
    wchar_t* msgCopy = _wcsdup(formatted.c_str());
    if (msgCopy) {
        PostMessageW(hMainWnd, WM_APP_STATUS, 0, reinterpret_cast<LPARAM>(msgCopy));
    }
}

void refreshLocalizedUI(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;

    SetWindowTextW(hWnd, trStr(
        L"CS2 Oto Müzik & Ses Kontrolcüsü",
        L"CS2 Auto Music & Volume Controller"
    ));

    HWND hHkBtn = GetDlgItem(hWnd, ID_BTN_HOTKEY);
    if (hHkBtn) {
        std::wstring hkTxt = g_waitingForHotkey.load()
            ? std::wstring(trStr(L"Tuşa basın...", L"Press a key..."))
            : (std::wstring(trStr(L"Kısayol: ", L"Hotkey: ")) + getKeyDisplayName(g_hotkeyVk.load()));
        SetWindowTextW(hHkBtn, hkTxt.c_str());
    }

    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_MEDIA_PAUSE), trStr(
        L"Şarkıyı otomatik duraklat / başlat",
        L"Auto pause / resume music"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_MUSIC_VOL), trStr(
        L"Şarkı ses seviyesini otomatik ayarla",
        L"Auto adjust music volume"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_BOMB_MODE), trStr(
        L"Bomba kurulunca odak modu (Müziği kıs)",
        L"Bomb focus mode (Lower music)"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_WARMUP), trStr(
        L"Isınma süresinde (Warmup) şarkı çalsın",
        L"Play music during Warmup"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_FREEZETIME), trStr(
        L"Satın alma süresinde (Freezetime) şarkı çalsın",
        L"Play music during Freezetime"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_ROUND_OVER), trStr(
        L"Raund sonunda (CT / T Win) şarkı çalsın",
        L"Play music at Round End (CT / T Win)"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_CHK_GAME_VOL), trStr(
        L"CS2 oyun içi sesini otomatik ayarla",
        L"Auto adjust CS2 in-game volume"
    ));

    SetWindowTextW(GetDlgItem(hWnd, ID_BTN_STEAM_CMD), trStr(
        L"Steam Komutu",
        L"Steam Command"
    ));
    SetWindowTextW(GetDlgItem(hWnd, ID_BTN_TRAY), trStr(
        L"Tepsiye Küçült",
        L"To Tray"
    ));

    StatusMsgKind kind;
    int v1, v2, rc;
    {
        std::lock_guard<std::mutex> lk(g_statusMutex);
        kind = g_lastStatusKind;
        v1 = g_lastStatusVal1;
        v2 = g_lastStatusVal2;
        rc = g_lastReasonCode;
    }
    if (hStatusLabel) {
        SetWindowTextW(hStatusLabel, formatStatusText(kind, v1, v2, rc).c_str());
    }

    if (g_inTray) {
        NOTIFYICONDATAW nid = {};
        nid.cbSize = sizeof(NOTIFYICONDATAW);
        nid.hWnd = hWnd;
        nid.uID = 1;
        nid.uFlags = NIF_TIP;
        wcscpy_s(nid.szTip, trStr(
            L"CS2 Oto Müzik & Ses Kontrolcüsü",
            L"CS2 Auto Music & Volume Controller"
        ));
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    InvalidateRect(hWnd, nullptr, FALSE);
}

inline COLORREF lerpColor(COLORREF c1, COLORREF c2, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    int r = static_cast<int>(GetRValue(c1) + (GetRValue(c2) - GetRValue(c1)) * t);
    int g = static_cast<int>(GetGValue(c1) + (GetGValue(c2) - GetGValue(c1)) * t);
    int b = static_cast<int>(GetBValue(c1) + (GetBValue(c2) - GetBValue(c1)) * t);
    return RGB(r, g, b);
}

void wakeAudioFader() {
    {
        std::lock_guard<std::mutex> lk(g_faderMutex);
        g_faderWake = true;
    }
    g_faderCv.notify_one();
}

void ensureAnimTimer(HWND hWnd) {
    if (!g_inTray && !g_animTimerRunning && hWnd && IsWindow(hWnd)) {
        SetTimer(hWnd, IDT_ANIM, 16, nullptr);
        g_animTimerRunning = true;
    }
}

void stopAnimTimer(HWND hWnd) {
    if (g_animTimerRunning && hWnd && IsWindow(hWnd)) {
        KillTimer(hWnd, IDT_ANIM);
        g_animTimerRunning = false;
    }
}

// ============================================================================
// STEAM %command% PARAMETRESINDEN CS2'YI DOGRUDAN BASLATMA (UNICODE GUVENLI)
// ============================================================================
void launchGameFromCommandLine(LPWSTR lpCmdLine) {
    if (!lpCmdLine) return;

    std::wstring cmd(lpCmdLine);
    size_t first = cmd.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return;
    size_t last = cmd.find_last_not_of(L" \t\r\n");
    cmd = cmd.substr(first, last - first + 1);

    std::wstring cmdLower = cmd;
    std::transform(cmdLower.begin(), cmdLower.end(), cmdLower.begin(),
        [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    if (cmdLower.find(L"cs2.exe") == std::wstring::npos) return;

    STARTUPINFOW si = {};
    si.cb = sizeof(STARTUPINFOW);
    PROCESS_INFORMATION pi = {};

    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');

    if (CreateProcessW(
        nullptr,
        mutableCmd.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &si,
        &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// ============================================================================
// KLAVYE VE MOUSE KISAYOL YONETIMI
// ============================================================================
inline bool isMouseHotkey(UINT vk) {
    return (vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2);
}

LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        UINT clickedVk = 0;
        if (wParam == WM_MBUTTONDOWN) {
            clickedVk = VK_MBUTTON;
        }
        else if (wParam == WM_XBUTTONDOWN) {
            MSLLHOOKSTRUCT* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
            WORD xBtn = HIWORD(ms->mouseData);
            if (xBtn == XBUTTON1) clickedVk = VK_XBUTTON1;
            else if (xBtn == XBUTTON2) clickedVk = VK_XBUTTON2;
        }

        if (clickedVk != 0 && hMainWnd && IsWindow(hMainWnd)) {
            if (g_waitingForHotkey.load()) {
                PostMessageW(hMainWnd, WM_APP_HOTKEY, 1, static_cast<LPARAM>(clickedVk));
                return 1;
            }
            else if (clickedVk == g_hotkeyVk.load()) {
                PostMessageW(hMainWnd, WM_APP_HOTKEY, 0, static_cast<LPARAM>(clickedVk));
            }
        }
    }
    return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
}

void updateMouseHookState() {
    bool needHook = g_waitingForHotkey.load() || isMouseHotkey(g_hotkeyVk.load());
    if (needHook && !g_mouseHook) {
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandleW(nullptr), 0);
    }
    else if (!needHook && g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
}

void playFeedbackTone(bool activated) {
    std::thread([activated]() {
        if (activated) {
            Beep(680, 45);
            Beep(940, 65);
        }
        else {
            Beep(560, 45);
            Beep(390, 65);
        }
        }).detach();
}

// ============================================================================
// OZEL VIOLET UYGULAMA IKONU URETICI (4x4 SUPERSAMPLED ARGB)
// ============================================================================
HICON createCustomVioletIcon(int size) {
    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* pBits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hColorBmp = CreateDIBSection(screenDC, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &pBits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hColorBmp || !pBits) return LoadIconW(nullptr, IDI_APPLICATION);

    uint32_t* pixels = static_cast<uint32_t*>(pBits);
    float s = static_cast<float>(size);
    float half = s * 0.5f;
    float boxHalf = s * 0.45f;
    float cornerR = s * 0.22f;
    float borderW = std::max(1.2f, s * 0.075f);

    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            float accR = 0, accG = 0, accB = 0, accA = 0;

            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    float fx = static_cast<float>(px) + (sx + 0.5f) * 0.25f;
                    float fy = static_cast<float>(py) + (sy + 0.5f) * 0.25f;

                    float dx = std::fabs(fx - half) - (boxHalf - cornerR);
                    float dy = std::fabs(fy - half) - (boxHalf - cornerR);
                    float outside = std::sqrt(std::max(dx, 0.0f) * std::max(dx, 0.0f) +
                        std::max(dy, 0.0f) * std::max(dy, 0.0f));
                    float inside = std::min(std::max(dx, dy), 0.0f);
                    float sdf = outside + inside - cornerR;

                    if (sdf <= 0.0f) {
                        float r = 22.0f, g = 22.0f, b = 30.0f;

                        float distCenter = std::sqrt((fx - half) * (fx - half) + (fy - half) * (fy - half)) / half;
                        float glow = std::max(0.0f, 1.0f - distCenter * 1.15f);
                        r += 38.0f * glow;
                        g += 22.0f * glow;
                        b += 74.0f * glow;

                        if (sdf >= -borderW) {
                            r = 139.0f;
                            g = 92.0f;
                            b = 246.0f;
                        }

                        float nx = (fx - s * 0.42f) / (s * 0.145f);
                        float ny = (fy - s * 0.67f) / (s * 0.105f);
                        float rx = nx * 0.92f - ny * 0.38f;
                        float ry = nx * 0.38f + ny * 0.92f;
                        bool inHead = (rx * rx + ry * ry) <= 1.0f;

                        bool inStem = (fx >= s * 0.49f && fx <= s * 0.57f &&
                            fy >= s * 0.27f && fy <= s * 0.67f);

                        float flagTop = s * 0.27f + (fx - s * 0.56f) * 0.55f;
                        float flagBot = flagTop + s * 0.105f;
                        bool inFlag = (fx >= s * 0.55f && fx <= s * 0.72f &&
                            fy >= flagTop && fy <= flagBot);

                        if (inHead || inStem || inFlag) {
                            r = 244.0f;
                            g = 240.0f;
                            b = 255.0f;
                        }

                        accR += r;
                        accG += g;
                        accB += b;
                        accA += 255.0f;
                    }
                }
            }

            uint8_t outA = static_cast<uint8_t>(std::roundf(accA / 16.0f));
            uint8_t outR = outA > 0 ? static_cast<uint8_t>(std::roundf(accR / (accA / 255.0f) / 16.0f)) : 0;
            uint8_t outG = outA > 0 ? static_cast<uint8_t>(std::roundf(accG / (accA / 255.0f) / 16.0f)) : 0;
            uint8_t outB = outA > 0 ? static_cast<uint8_t>(std::roundf(accB / (accA / 255.0f) / 16.0f)) : 0;

            pixels[py * size + px] = (static_cast<uint32_t>(outA) << 24) |
                (static_cast<uint32_t>(outR) << 16) |
                (static_cast<uint32_t>(outG) << 8) |
                static_cast<uint32_t>(outB);
        }
    }

    HBITMAP hMaskBmp = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmMask = hMaskBmp;
    ii.hbmColor = hColorBmp;

    HICON hIcon = CreateIconIndirect(&ii);
    DeleteObject(hMaskBmp);
    DeleteObject(hColorBmp);
    return hIcon ? hIcon : LoadIconW(nullptr, IDI_APPLICATION);
}

// ============================================================================
// ONBELLEKLI WASAPI SES KONTROL MOTORU (DUSUK CPU & SIFIR SIZINTI)
// ============================================================================
struct WasapiAudioCache {
    IMMDeviceEnumerator* pEnumerator = nullptr;
    IMMDevice* pDevice = nullptr;
    IAudioSessionManager2* pSessionManager = nullptr;

    bool ensureInitialized() {
        if (pSessionManager) return true;
        cleanup();

        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&pEnumerator));
        if (FAILED(hr) || !pEnumerator) return false;

        hr = pEnumerator->GetDefaultAudioEndpoint(eRender, eConsole, &pDevice);
        if (FAILED(hr) || !pDevice) {
            cleanup();
            return false;
        }

        hr = pDevice->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
            reinterpret_cast<void**>(&pSessionManager));
        if (FAILED(hr) || !pSessionManager) {
            cleanup();
            return false;
        }
        return true;
    }

    void cleanup() {
        if (pSessionManager) { pSessionManager->Release(); pSessionManager = nullptr; }
        if (pDevice) { pDevice->Release();         pDevice = nullptr; }
        if (pEnumerator) { pEnumerator->Release();     pEnumerator = nullptr; }
    }
};

void toggleSystemMedia() {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_MEDIA_PLAY_PAUSE;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_MEDIA_PLAY_PAUSE;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

bool getProcessExeLower(DWORD pid, std::string& outExeLower) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProcess) return false;

    char exePath[MAX_PATH] = {};
    DWORD pathSize = MAX_PATH;
    bool ok = false;
    if (QueryFullProcessImageNameA(hProcess, 0, exePath, &pathSize)) {
        std::string fullPath(exePath, pathSize);
        size_t lastSlash = fullPath.find_last_of("\\/");
        outExeLower = (lastSlash != std::string::npos) ? fullPath.substr(lastSlash + 1) : fullPath;
        std::transform(outExeLower.begin(), outExeLower.end(), outExeLower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        ok = true;
    }
    CloseHandle(hProcess);
    return ok;
}

bool isKnownMusicApp(const std::string& exeLower) {
    static const std::vector<std::string> musicApps = {
        "spotify.exe",
        "ytmdesktop.exe",
        "youtube-music.exe",
        "youtube music.exe",
        "youtube music desktop app.exe",
        "pear-desktop.exe",
        "ytm.exe",
        "cider.exe",
        "applemusic.exe",
        "aimp.exe",
        "foobar2000.exe",
        "vlc.exe",
        "musicbee.exe",
        "tidal.exe",
        "deezer.exe",
        "winamp.exe"
    };
    if (std::find(musicApps.begin(), musicApps.end(), exeLower) != musicApps.end()) {
        return true;
    }
    return (exeLower.find("youtube") != std::string::npos ||
        exeLower.find("ytm") != std::string::npos ||
        exeLower.find("spotify") != std::string::npos);
}

bool isExcludedNonMusicApp(const std::string& exeLower) {
    static const std::vector<std::string> excludedApps = {
        "cs2.exe",
        "csgo.exe",
        "steam.exe",
        "steamwebhelper.exe",
        "gameoverlayui.exe",
        "discord.exe",
        "discordptb.exe",
        "discordcanary.exe",
        "ts3client_win64.exe",
        "teamspeak.exe",
        "obs64.exe",
        "obs32.exe",
        "explorer.exe",
        "shellexperiencehost.exe",
        "searchhost.exe",
        "nvidia share.exe",
        "nvcontainer.exe"
    };
    return std::find(excludedApps.begin(), excludedApps.end(), exeLower) != excludedApps.end();
}

void applyAudioVolumesCached(WasapiAudioCache& cache, float gameVol, bool applyGame, float musicVol, bool applyMusic) {
    if (!applyGame && !applyMusic) return;
    if (!cache.ensureInitialized()) return;

    IAudioSessionEnumerator* pSessionList = nullptr;
    HRESULT hr = cache.pSessionManager->GetSessionEnumerator(&pSessionList);
    if (FAILED(hr) || !pSessionList) {
        cache.cleanup();
        return;
    }

    int sessionCount = 0;
    pSessionList->GetCount(&sessionCount);
    DWORD myPid = GetCurrentProcessId();

    std::lock_guard<std::mutex> lock(g_musicPidMutex);

    for (int i = 0; i < sessionCount; ++i) {
        IAudioSessionControl* pSessionControl = nullptr;
        if (SUCCEEDED(pSessionList->GetSession(i, &pSessionControl)) && pSessionControl) {
            AudioSessionState state = AudioSessionStateInactive;
            pSessionControl->GetState(&state);

            IAudioSessionControl2* pSessionControl2 = nullptr;
            if (SUCCEEDED(pSessionControl->QueryInterface(__uuidof(IAudioSessionControl2),
                reinterpret_cast<void**>(&pSessionControl2))) && pSessionControl2) {

                bool isSysSounds = (pSessionControl2->IsSystemSoundsSession() == S_OK);
                DWORD pid = 0;
                pSessionControl2->GetProcessId(&pid);

                if (!isSysSounds && pid != 0 && pid != myPid) {
                    std::string exeLower;
                    if (getProcessExeLower(pid, exeLower)) {
                        if (applyGame && exeLower == "cs2.exe") {
                            ISimpleAudioVolume* pVol = nullptr;
                            if (SUCCEEDED(pSessionControl2->QueryInterface(__uuidof(ISimpleAudioVolume),
                                reinterpret_cast<void**>(&pVol))) && pVol) {
                                pVol->SetMute(FALSE, nullptr);
                                pVol->SetMasterVolume(std::max(0.0f, std::min(1.0f, gameVol)), nullptr);
                                pVol->Release();
                            }
                        }
                        else if (applyMusic && !isExcludedNonMusicApp(exeLower)) {
                            bool wasTracked = std::find(g_trackedMusicPids.begin(), g_trackedMusicPids.end(), pid) != g_trackedMusicPids.end();
                            bool isTarget = isKnownMusicApp(exeLower) || (state == AudioSessionStateActive) || wasTracked;

                            if (isTarget) {
                                ISimpleAudioVolume* pVol = nullptr;
                                if (SUCCEEDED(pSessionControl2->QueryInterface(__uuidof(ISimpleAudioVolume),
                                    reinterpret_cast<void**>(&pVol))) && pVol) {
                                    pVol->SetMute(FALSE, nullptr);
                                    pVol->SetMasterVolume(std::max(0.0f, std::min(1.0f, musicVol)), nullptr);
                                    pVol->Release();

                                    if (!wasTracked) {
                                        g_trackedMusicPids.push_back(pid);
                                    }
                                }
                            }
                        }
                    }
                }
                pSessionControl2->Release();
            }
            pSessionControl->Release();
        }
    }
    pSessionList->Release();
}

// ============================================================================
// OLAY TABANLI (EVENT-DRIVEN) YUMUSAK SES GECISI THREAD'I (BOSTA %0 CPU)
// ============================================================================
void audioFaderThread() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WasapiAudioCache cache;

    while (g_running) {
        {
            std::unique_lock<std::mutex> lk(g_faderMutex);
            g_faderCv.wait(lk, []() {
                if (!g_running.load() || g_faderWake) return true;
                float tg = g_targetGameVol.load();
                float cg = g_currentGameVol.load();
                float tm = g_targetMusicVol.load();
                float cm = g_currentMusicVol.load();

                bool gamePending = g_enableGameVol.load() && tg >= 0.0f && (cg < 0.0f || std::fabs(tg - cg) > 0.004f);
                bool musicPending = g_enableMusicVol.load() && tm >= 0.0f && (cm < 0.0f || std::fabs(tm - cm) > 0.004f);
                return gamePending || musicPending;
                });
            g_faderWake = false;
        }

        if (!g_running) break;

        float tGame = g_targetGameVol.load();
        float cGame = g_currentGameVol.load();
        bool doGame = false;
        float nextGame = cGame;

        if (g_enableGameVol.load() && tGame >= 0.0f) {
            if (cGame < 0.0f) {
                nextGame = tGame;
                doGame = true;
            }
            else if (std::fabs(tGame - cGame) > 0.004f) {
                float diff = tGame - cGame;
                float step = diff * 0.22f;
                if (std::fabs(step) < 0.018f) {
                    step = (diff > 0.0f) ? std::min(diff, 0.018f) : std::max(diff, -0.018f);
                }
                nextGame = cGame + step;
                if (std::fabs(tGame - nextGame) <= 0.004f) nextGame = tGame;
                doGame = true;
            }
        }

        float tMusic = g_targetMusicVol.load();
        float cMusic = g_currentMusicVol.load();
        bool doMusic = false;
        float nextMusic = cMusic;

        if (g_enableMusicVol.load() && tMusic >= 0.0f) {
            if (cMusic < 0.0f) {
                nextMusic = tMusic;
                doMusic = true;
            }
            else if (std::fabs(tMusic - cMusic) > 0.004f) {
                float diff = tMusic - cMusic;
                float step = diff * 0.22f;
                if (std::fabs(step) < 0.018f) {
                    step = (diff > 0.0f) ? std::min(diff, 0.018f) : std::max(diff, -0.018f);
                }
                nextMusic = cMusic + step;
                if (std::fabs(tMusic - nextMusic) <= 0.004f) nextMusic = tMusic;
                doMusic = true;
            }
        }

        if (doGame || doMusic) {
            if (doGame)  g_currentGameVol = nextGame;
            if (doMusic) g_currentMusicVol = nextMusic;
            applyAudioVolumesCached(cache, nextGame, doGame, nextMusic, doMusic);
            Sleep(18);
        }
    }

    cache.cleanup();
    CoUninitialize();
}

// ============================================================================
// SIFIR YUKLU CS2 SUREC IZLEYICI (HANDLE + WaitForSingleObject)
// ============================================================================
DWORD findCs2Pid() {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(PROCESSENTRY32W);
    DWORD foundPid = 0;

    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"cs2.exe") == 0) {
                foundPid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(hSnap, &pe));
    }

    CloseHandle(hSnap);
    return foundPid;
}

void cs2WatcherThread() {
    HANDLE hCs2Proc = nullptr;

    while (g_running) {
        if (!hCs2Proc) {
            DWORD pid = findCs2Pid();
            if (pid != 0) {
                hCs2Proc = OpenProcess(SYNCHRONIZE, FALSE, pid);
            }
            if (!hCs2Proc) {
                Sleep(1500);
                continue;
            }
        }

        DWORD waitRes = WaitForSingleObject(hCs2Proc, 1000);
        if (waitRes == WAIT_OBJECT_0) {
            CloseHandle(hCs2Proc);
            hCs2Proc = nullptr;
            if (hMainWnd && IsWindow(hMainWnd)) {
                PostMessageW(hMainWnd, WM_APP_EXIT, 0, 0);
            }
            break;
        }
    }

    if (hCs2Proc) CloseHandle(hCs2Proc);
}

// ============================================================================
// AYAR KAYDETME VE YUKLEME (cs2_otomuzik_ayarlar.ini)
// ============================================================================
std::string getConfigFilePath() {
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) dir = dir.substr(0, pos + 1);
    return dir + "cs2_otomuzik_ayarlar.ini";
}

void saveSettings() {
    std::ofstream out(getConfigFilePath());
    if (!out.is_open()) return;
    out << "lang=" << (g_lang.load() == LANG_EN ? "en" : "tr") << "\n";
    out << "enableMediaPause=" << (g_enableMediaPause.load() ? 1 : 0) << "\n";
    out << "enableMusicVol=" << (g_enableMusicVol.load() ? 1 : 0) << "\n";
    out << "enableBombMode=" << (g_enableBombMode.load() ? 1 : 0) << "\n";
    out << "allowWarmup=" << (g_allowWarmup.load() ? 1 : 0) << "\n";
    out << "allowFreezeTime=" << (g_allowFreezeTime.load() ? 1 : 0) << "\n";
    out << "allowRoundOver=" << (g_allowRoundOver.load() ? 1 : 0) << "\n";
    out << "enableGameVol=" << (g_enableGameVol.load() ? 1 : 0) << "\n";
    out << "aliveGameVol=" << g_aliveGameVol.load() << "\n";
    out << "deadGameVol=" << g_deadGameVol.load() << "\n";
    out << "aliveMusicVol=" << g_aliveMusicVol.load() << "\n";
    out << "deadMusicVol=" << g_deadMusicVol.load() << "\n";
    out << "hotkeyVk=" << g_hotkeyVk.load() << "\n";
}

void loadSettings() {
    std::ifstream in(getConfigFilePath());
    if (in.is_open()) {
        std::string line;
        while (std::getline(in, line)) {
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = line.substr(0, eq);
            std::string valStr = line.substr(eq + 1);

            if (key == "lang") {
                std::string low = valStr;
                std::transform(low.begin(), low.end(), low.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                g_lang = (low == "en" || low == "1") ? LANG_EN : LANG_TR;
                continue;
            }

            int val = 0;
            try { val = std::stoi(valStr); }
            catch (...) { continue; }

            if (key == "enableMediaPause") g_enableMediaPause = (val != 0);
            else if (key == "enableMusicVol") g_enableMusicVol = (val != 0);
            else if (key == "enableBombMode") g_enableBombMode = (val != 0);
            else if (key == "allowWarmup") g_allowWarmup = (val != 0);
            else if (key == "allowFreezeTime") g_allowFreezeTime = (val != 0);
            else if (key == "allowRoundOver") g_allowRoundOver = (val != 0);
            else if (key == "enableGameVol") g_enableGameVol = (val != 0);
            else if (key == "aliveGameVol") g_aliveGameVol = std::max(0, std::min(100, val));
            else if (key == "deadGameVol") g_deadGameVol = std::max(0, std::min(100, val));
            else if (key == "aliveMusicVol") g_aliveMusicVol = std::max(0, std::min(100, val));
            else if (key == "deadMusicVol") g_deadMusicVol = std::max(0, std::min(100, val));
            else if (key == "hotkeyVk" && val > 0 && val < 255) g_hotkeyVk = static_cast<UINT>(val);
        }
    }

    g_toggleAnim[0] = g_enableMediaPause.load() ? 1.0f : 0.0f;
    g_toggleAnim[1] = g_enableMusicVol.load() ? 1.0f : 0.0f;
    g_toggleAnim[2] = g_enableBombMode.load() ? 1.0f : 0.0f;
    g_toggleAnim[3] = g_allowWarmup.load() ? 1.0f : 0.0f;
    g_toggleAnim[4] = g_allowFreezeTime.load() ? 1.0f : 0.0f;
    g_toggleAnim[5] = g_allowRoundOver.load() ? 1.0f : 0.0f;
    g_toggleAnim[6] = g_enableGameVol.load() ? 1.0f : 0.0f;

    g_sliderAnim[0] = static_cast<float>(g_aliveGameVol.load());
    g_sliderAnim[1] = static_cast<float>(g_deadGameVol.load());
    g_sliderAnim[2] = static_cast<float>(g_aliveMusicVol.load());
    g_sliderAnim[3] = static_cast<float>(g_deadMusicVol.load());
}

// ============================================================================
// JSON AYRISTIRICI VE CS2 OTOMATIK CFG KURULUMU
// ============================================================================
std::string extractJsonObject(const std::string& json, const std::string& key) {
    std::string searchKey = "\"" + key + "\"";
    size_t searchPos = 0;

    while ((searchPos = json.find(searchKey, searchPos)) != std::string::npos) {
        size_t colonPos = json.find(':', searchPos + searchKey.length());
        if (colonPos == std::string::npos) return "";

        size_t valStart = colonPos + 1;
        while (valStart < json.size() && std::isspace(static_cast<unsigned char>(json[valStart]))) {
            valStart++;
        }

        if (valStart < json.size() && json[valStart] == '{') {
            int depth = 0;
            bool inString = false;
            for (size_t i = valStart; i < json.size(); ++i) {
                char c = json[i];
                if (c == '"' && (i == 0 || json[i - 1] != '\\')) {
                    inString = !inString;
                }
                if (!inString) {
                    if (c == '{') depth++;
                    else if (c == '}') {
                        depth--;
                        if (depth == 0) {
                            return json.substr(valStart, i - valStart + 1);
                        }
                    }
                }
            }
            return "";
        }
        searchPos = colonPos + 1;
    }
    return "";
}

std::string extractJsonString(const std::string& json, const std::string& key) {
    std::string searchKey = "\"" + key + "\"";
    size_t keyPos = json.find(searchKey);
    if (keyPos == std::string::npos) return "";

    size_t colonPos = json.find(':', keyPos + searchKey.length());
    if (colonPos == std::string::npos) return "";

    size_t firstQuote = json.find('"', colonPos + 1);
    if (firstQuote == std::string::npos) return "";

    size_t secondQuote = json.find('"', firstQuote + 1);
    if (secondQuote == std::string::npos) return "";

    return json.substr(firstQuote + 1, secondQuote - firstQuote - 1);
}

int extractJsonInt(const std::string& json, const std::string& key, int defaultVal = 0) {
    std::string searchKey = "\"" + key + "\"";
    size_t keyPos = json.find(searchKey);
    if (keyPos == std::string::npos) return defaultVal;

    size_t colonPos = json.find(':', keyPos + searchKey.length());
    if (colonPos == std::string::npos) return defaultVal;

    size_t numStart = colonPos + 1;
    while (numStart < json.size() && (std::isspace(static_cast<unsigned char>(json[numStart])) || json[numStart] == '"')) {
        numStart++;
    }

    size_t numEnd = numStart;
    while (numEnd < json.size() && (std::isdigit(static_cast<unsigned char>(json[numEnd])) || json[numEnd] == '-')) {
        numEnd++;
    }

    if (numStart == numEnd) return defaultVal;
    try { return std::stoi(json.substr(numStart, numEnd - numStart)); }
    catch (...) { return defaultVal; }
}

bool writeGsiConfigFile(const std::string& cfgFolder) {
    DWORD attrs = GetFileAttributesA(cfgFolder.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }

    std::string fullPath = cfgFolder + "\\gamestate_integration_music.cfg";
    std::ofstream out(fullPath);
    if (!out.is_open()) return false;

    out << "\"CS2 Auto Music Controller\"\n"
        << "{\n"
        << "    \"uri\" \"http://127.0.0.1:3000\"\n"
        << "    \"timeout\" \"5.0\"\n"
        << "    \"buffer\"  \"0.1\"\n"
        << "    \"throttle\" \"0.1\"\n"
        << "    \"heartbeat\" \"10.0\"\n"
        << "    \"data\"\n"
        << "    {\n"
        << "        \"provider\"            \"1\"\n"
        << "        \"map\"                 \"1\"\n"
        << "        \"round\"               \"1\"\n"
        << "        \"bomb\"                \"1\"\n"
        << "        \"player_id\"           \"1\"\n"
        << "        \"player_state\"        \"1\"\n"
        << "    }\n"
        << "}\n";
    out.close();
    return true;
}

bool autoSetupCs2Gsi() {
    std::vector<std::string> candidateLibraries;
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        char steamPath[MAX_PATH] = {};
        DWORD bufSize = sizeof(steamPath);
        if (RegQueryValueExA(hKey, "SteamPath", nullptr, nullptr, reinterpret_cast<LPBYTE>(steamPath), &bufSize) == ERROR_SUCCESS) {
            std::string sp(steamPath);
            for (char& c : sp) if (c == '/') c = '\\';
            candidateLibraries.push_back(sp);

            std::ifstream vdf(sp + "\\steamapps\\libraryfolders.vdf");
            std::string line;
            while (std::getline(vdf, line)) {
                size_t pathKey = line.find("\"path\"");
                if (pathKey != std::string::npos) {
                    size_t q1 = line.find('"', pathKey + 6);
                    size_t q2 = (q1 != std::string::npos) ? line.find('"', q1 + 1) : std::string::npos;
                    if (q1 != std::string::npos && q2 != std::string::npos) {
                        std::string libPath = line.substr(q1 + 1, q2 - q1 - 1);
                        std::string cleanPath;
                        for (size_t i = 0; i < libPath.size(); ++i) {
                            if (libPath[i] == '\\' && i + 1 < libPath.size() && libPath[i + 1] == '\\') {
                                cleanPath += '\\';
                                i++;
                            }
                            else {
                                cleanPath += libPath[i];
                            }
                        }
                        candidateLibraries.push_back(cleanPath);
                    }
                }
            }
        }
        RegCloseKey(hKey);
    }

    candidateLibraries.push_back("C:\\Program Files (x86)\\Steam");

    for (const auto& lib : candidateLibraries) {
        std::string cs2Cfg = lib + "\\steamapps\\common\\Counter-Strike Global Offensive\\game\\csgo\\cfg";
        if (writeGsiConfigFile(cs2Cfg)) return true;
    }
    return false;
}

// ============================================================================
// ARKA PLAN GSI HTTP DINLEYICI THREAD
// ============================================================================
void gsiServerThread() {
    bool cfgOk = autoSetupCs2Gsi();
    postStatusKind(cfgOk ? MSG_READY_GSI : MSG_CFG_MISSING);

    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        postStatusKind(MSG_NET_ERR);
        return;
    }

    g_serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_serverSocket == INVALID_SOCKET) {
        WSACleanup();
        return;
    }

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(3000);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(g_serverSocket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        postStatusKind(MSG_PORT_BUSY);
        closesocket(g_serverSocket);
        WSACleanup();
        return;
    }

    listen(g_serverSocket, SOMAXCONN);

    int prevAppliedMode = -1;
    bool musicPausedByApp = false;
    std::string request;
    request.reserve(8192);
    char buffer[4096];

    while (g_running) {
        SOCKET clientSocket = accept(g_serverSocket, nullptr, nullptr);
        if (clientSocket == INVALID_SOCKET) {
            if (!g_running) break;
            continue;
        }

        request.clear();
        int bytesRead = 0;
        size_t headerEnd = std::string::npos;
        size_t contentLength = 0;

        while ((bytesRead = recv(clientSocket, buffer, sizeof(buffer), 0)) > 0) {
            request.append(buffer, bytesRead);
            if (headerEnd == std::string::npos) {
                headerEnd = request.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    size_t clPos = request.find("Content-Length:");
                    if (clPos == std::string::npos || clPos > headerEnd) clPos = request.find("content-length:");
                    if (clPos != std::string::npos && clPos < headerEnd) {
                        size_t valStart = clPos + 15;
                        size_t valEnd = request.find("\r\n", valStart);
                        try { contentLength = std::stoul(request.substr(valStart, valEnd - valStart)); }
                        catch (...) { contentLength = 0; }
                    }
                }
            }
            if (headerEnd != std::string::npos) {
                size_t currentBodySize = request.size() - (headerEnd + 4);
                if (currentBodySize >= contentLength) break;
            }
        }

        const char* httpResponse = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send(clientSocket, httpResponse, static_cast<int>(strlen(httpResponse)), 0);
        closesocket(clientSocket);

        if (!g_masterActive.load()) {
            if (musicPausedByApp) {
                toggleSystemMedia();
                musicPausedByApp = false;
            }
            if (prevAppliedMode != -1) {
                g_targetGameVol = g_aliveGameVol.load() / 100.0f;
                g_targetMusicVol = g_deadMusicVol.load() / 100.0f;
                wakeAudioFader();
                prevAppliedMode = -1;
            }
            continue;
        }

        if (headerEnd != std::string::npos) {
            std::string body = request.substr(headerEnd + 4);

            std::string providerObj = extractJsonObject(body, "provider");
            std::string mapObj = extractJsonObject(body, "map");
            std::string roundObj = extractJsonObject(body, "round");
            std::string bombObj = extractJsonObject(body, "bomb");
            std::string playerObj = extractJsonObject(body, "player");
            std::string stateObj = extractJsonObject(playerObj, "state");

            std::string mySteamId = extractJsonString(providerObj, "steamid");
            std::string mapPhase = extractJsonString(mapObj, "phase");
            std::string roundPhase = extractJsonString(roundObj, "phase");
            std::string roundBomb = extractJsonString(roundObj, "bomb");
            std::string bombState = extractJsonString(bombObj, "state");
            std::string observedSteamId = extractJsonString(playerObj, "steamid");
            std::string activity = extractJsonString(playerObj, "activity");
            int health = extractJsonInt(stateObj, "health", 0);

            bool isAlive = (activity == "playing") &&
                (!mySteamId.empty()) &&
                (mySteamId == observedSteamId) &&
                (health > 0);

            bool isWarmup = (mapPhase == "warmup") && g_allowWarmup.load();
            bool isMatchBreak = (mapPhase == "intermission" || mapPhase == "gameover");
            bool isFreezeTime = (roundPhase == "freezetime") && g_allowFreezeTime.load();
            bool isRoundOver = (roundPhase == "over") && g_allowRoundOver.load();
            bool isBombPlanted = (roundBomb == "planted" || bombState == "planted");

            bool isCombatActive = isAlive && !isWarmup && !isMatchBreak && !isFreezeTime && !isRoundOver;

            int desiredMode = 0;
            if (isCombatActive) {
                desiredMode = (isBombPlanted && g_enableBombMode.load()) ? 2 : 1;
            }

            if (!g_enableMediaPause.load()) {
                musicPausedByApp = false;
            }

            if (g_forceResync.exchange(false)) {
                prevAppliedMode = -1;
            }

            if (desiredMode != prevAppliedMode) {
                g_currentState = desiredMode;

                if (desiredMode == 2) {
                    if (g_enableMediaPause.load() && !musicPausedByApp) {
                        toggleSystemMedia();
                        musicPausedByApp = true;
                    }
                    g_targetGameVol = 1.0f;
                    g_targetMusicVol = 0.0f;
                    wakeAudioFader();
                    postStatusKind(MSG_BOMB_MODE, 100, 0, 0);
                }
                else if (desiredMode == 1) {
                    if (g_enableMediaPause.load() && !musicPausedByApp) {
                        toggleSystemMedia();
                        musicPausedByApp = true;
                    }
                    int tGame = g_aliveGameVol.load();
                    int tMusic = g_aliveMusicVol.load();
                    g_targetGameVol = tGame / 100.0f;
                    g_targetMusicVol = tMusic / 100.0f;
                    wakeAudioFader();
                    postStatusKind(MSG_ROUND_MODE, tGame, tMusic, 0);
                }
                else {
                    if (g_enableMediaPause.load() && musicPausedByApp) {
                        toggleSystemMedia();
                        musicPausedByApp = false;
                    }
                    int tGame = g_deadGameVol.load();
                    int tMusic = g_deadMusicVol.load();
                    g_targetGameVol = tGame / 100.0f;
                    g_targetMusicVol = tMusic / 100.0f;
                    wakeAudioFader();

                    int reasonCode = 0;
                    if (isWarmup) reasonCode = 1;
                    else if (isMatchBreak) reasonCode = 2;
                    else if (isRoundOver) reasonCode = 3;
                    else if (isFreezeTime) reasonCode = 4;

                    postStatusKind(MSG_DEAD_MODE, tGame, tMusic, reasonCode);
                }

                prevAppliedMode = desiredMode;
            }
        }
    }

    if (g_serverSocket != INVALID_SOCKET) {
        closesocket(g_serverSocket);
        g_serverSocket = INVALID_SOCKET;
    }
    WSACleanup();
}

// ============================================================================
// PANOYA STEAM BASLATMA KOMUTU KOPYALAMA & SISTEM TEPSISI
// ============================================================================
void copySteamLaunchCommandToClipboard(HWND hWnd) {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exePath) + L"\" %command%";

    if (OpenClipboard(hWnd)) {
        EmptyClipboard();
        size_t bytes = (cmd.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            void* ptr = GlobalLock(hMem);
            if (ptr) {
                memcpy(ptr, cmd.c_str(), bytes);
                GlobalUnlock(hMem);
                SetClipboardData(CF_UNICODETEXT, hMem);
            }
            else {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }
    postStatusKind(MSG_STEAM_COPIED);
}

void minimizeToTray(HWND hWnd) {
    if (g_inTray) return;
    stopAnimTimer(hWnd);

    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(NOTIFYICONDATAW);
    nid.hWnd = hWnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = hAppIconSmall ? hAppIconSmall : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, trStr(
        L"CS2 Oto Müzik & Ses Kontrolcüsü",
        L"CS2 Auto Music & Volume Controller"
    ));
    Shell_NotifyIconW(NIM_ADD, &nid);
    ShowWindow(hWnd, SW_HIDE);
    g_inTray = true;
}

void restoreFromTray(HWND hWnd) {
    if (g_inTray) {
        NOTIFYICONDATAW nid = {};
        nid.cbSize = sizeof(NOTIFYICONDATAW);
        nid.hWnd = hWnd;
        nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        g_inTray = false;
    }
    ShowWindow(hWnd, SW_SHOW);
    ShowWindow(hWnd, SW_RESTORE);
    SetForegroundWindow(hWnd);
    InvalidateRect(hWnd, nullptr, FALSE);
}

// ============================================================================
// CIFT TAMPONLAMALI (FLICKER-FREE) VIOLET CIZIM FONKSIYONLARI
// ============================================================================
void drawModernToggle(LPDRAWITEMSTRUCT dis) {
    int idx = dis->CtlID - ID_CHK_MEDIA_PAUSE;
    if (idx < 0 || idx > 6) return;

    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;

    HDC memDC = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

    float anim = g_toggleAnim[idx];
    float hover = g_toggleHover[idx];

    COLORREF rowBg = lerpColor(COL_CARD_BG, COL_CARD_HOVER, hover);
    HBRUSH rowBrush = CreateSolidBrush(rowBg);
    HPEN rowPen = CreatePen(PS_SOLID, 1, lerpColor(COL_CARD_BG, RGB(64, 52, 98), hover * 0.7f));
    HGDIOBJ oldB = SelectObject(memDC, rowBrush);
    HGDIOBJ oldP = SelectObject(memDC, rowPen);
    RoundRect(memDC, 0, 0, w, h, 8, 8);
    SelectObject(memDC, oldB);
    SelectObject(memDC, oldP);
    DeleteObject(rowBrush);
    DeleteObject(rowPen);

    wchar_t text[128] = {};
    GetWindowTextW(dis->hwndItem, text, 128);

    bool bothMusicOff = (!g_enableMediaPause.load() && !g_enableMusicVol.load());
    bool subDisabled = (bothMusicOff && (idx >= 3 && idx <= 5));

    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, subDisabled ? RGB(105, 108, 118) : lerpColor(COL_TEXT_MAIN, RGB(255, 255, 255), hover));
    SelectObject(memDC, hFontRegular);

    RECT textRect = { 8, 0, w - 58, h };
    DrawTextW(memDC, text, -1, &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int swW = 42;
    int swH = 20;
    int swX = w - swW - 6;
    int swY = (h - swH) / 2;

    COLORREF activeTrack = subDisabled ? COL_VIOLET_DARK : lerpColor(COL_VIOLET, COL_VIOLET_LIGHT, hover * 0.35f);
    COLORREF trackFill = lerpColor(COL_TRACK_OFF, activeTrack, anim);
    COLORREF trackBorder = lerpColor(RGB(68, 68, 84), activeTrack, anim);

    HBRUSH pillBrush = CreateSolidBrush(trackFill);
    HPEN pillPen = CreatePen(PS_SOLID, 1, trackBorder);
    oldB = SelectObject(memDC, pillBrush);
    oldP = SelectObject(memDC, pillPen);
    RoundRect(memDC, swX, swY, swX + swW, swY + swH, swH, swH);
    SelectObject(memDC, oldB);
    SelectObject(memDC, oldP);
    DeleteObject(pillBrush);
    DeleteObject(pillPen);

    int thumbSize = 14;
    int thumbY = swY + (swH - thumbSize) / 2;
    int minX = swX + 3;
    int maxX = swX + swW - thumbSize - 3;
    int thumbX = static_cast<int>(std::roundf(minX + (maxX - minX) * anim));

    COLORREF thumbCol = lerpColor(RGB(190, 194, 204), RGB(255, 255, 255), anim);
    HBRUSH thumbBrush = CreateSolidBrush(thumbCol);
    HPEN thumbPen = CreatePen(PS_SOLID, 1, thumbCol);
    oldB = SelectObject(memDC, thumbBrush);
    oldP = SelectObject(memDC, thumbPen);
    Ellipse(memDC, thumbX, thumbY, thumbX + thumbSize, thumbY + thumbSize);
    SelectObject(memDC, oldB);
    SelectObject(memDC, oldP);
    DeleteObject(thumbBrush);
    DeleteObject(thumbPen);

    BitBlt(dis->hDC, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

void drawDarkButton(LPDRAWITEMSTRUCT dis, int btnIdx) {
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;

    HDC memDC = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

    RECT localRc = { 0, 0, w, h };
    FillRect(memDC, &localRc, hBgBrush);

    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    float t = pressed ? 1.0f : g_btnHover[btnIdx];

    bool isHotkeyListening = (btnIdx == 0 && g_waitingForHotkey.load());
    bool isSelectedLang = (btnIdx == 1 && !isEn()) || (btnIdx == 2 && isEn());

    COLORREF baseFill = RGB(32, 32, 42);
    COLORREF baseBorder = COL_CARD_BORDER;
    COLORREF textBase = COL_TEXT_MAIN;

    if (isHotkeyListening) {
        baseFill = RGB(58, 38, 102);
        baseBorder = COL_VIOLET_LIGHT;
        textBase = COL_VIOLET_LIGHT;
    }
    else if (isSelectedLang) {
        baseFill = RGB(52, 36, 92);
        baseBorder = COL_VIOLET;
        textBase = COL_VIOLET_LIGHT;
    }

    COLORREF fillCol = lerpColor(baseFill, RGB(54, 40, 88), t);
    COLORREF borderCol = lerpColor(baseBorder, COL_VIOLET_LIGHT, t);

    HBRUSH btnBrush = CreateSolidBrush(fillCol);
    HPEN btnPen = CreatePen(PS_SOLID, 1, borderCol);
    HGDIOBJ oldB = SelectObject(memDC, btnBrush);
    HGDIOBJ oldP = SelectObject(memDC, btnPen);
    RoundRect(memDC, 0, 0, w, h, 8, 8);
    SelectObject(memDC, oldB);
    SelectObject(memDC, oldP);
    DeleteObject(btnBrush);
    DeleteObject(btnPen);

    wchar_t text[64] = {};
    GetWindowTextW(dis->hwndItem, text, 64);
    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, lerpColor(textBase, RGB(255, 255, 255), t));
    SelectObject(memDC, hFontBold);
    DrawTextW(memDC, text, -1, &localRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    BitBlt(dis->hDC, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

void drawRoundedCard(HDC hdc, int x, int y, int w, int h, COLORREF fillCol, COLORREF borderCol) {
    HBRUSH brush = CreateSolidBrush(fillCol);
    HPEN pen = CreatePen(PS_SOLID, 1, borderCol);
    HGDIOBJ oldB = SelectObject(hdc, brush);
    HGDIOBJ oldP = SelectObject(hdc, pen);
    RoundRect(hdc, x, y, x + w, y + h, 12, 12);
    SelectObject(hdc, oldB);
    SelectObject(hdc, oldP);
    DeleteObject(brush);
    DeleteObject(pen);
}

void drawVioletSlider(HDC hdc, int idx, bool enabled) {
    RECT rc = g_sliderRects[idx];
    float val = g_sliderAnim[idx];
    float hover = g_sliderHover[idx];

    int padX = 10;
    int trackLeft = rc.left + padX;
    int trackRight = rc.right - padX;
    int trackW = trackRight - trackLeft;
    int centerY = (rc.top + rc.bottom) / 2;
    int trackH = 6;

    HBRUSH grooveBrush = CreateSolidBrush(RGB(44, 44, 56));
    HPEN groovePen = CreatePen(PS_SOLID, 1, RGB(44, 44, 56));
    HGDIOBJ oldB = SelectObject(hdc, grooveBrush);
    HGDIOBJ oldP = SelectObject(hdc, groovePen);
    RoundRect(hdc, trackLeft, centerY - trackH / 2, trackRight, centerY + trackH / 2, trackH, trackH);
    SelectObject(hdc, oldB);
    SelectObject(hdc, oldP);
    DeleteObject(grooveBrush);
    DeleteObject(groovePen);

    float ratio = std::max(0.0f, std::min(1.0f, val / 100.0f));
    int thumbX = trackLeft + static_cast<int>(std::roundf(trackW * ratio));

    if (thumbX > trackLeft + 2) {
        COLORREF fillCol = enabled ? lerpColor(COL_VIOLET, COL_VIOLET_LIGHT, hover * 0.45f) : COL_VIOLET_DARK;
        HBRUSH fillBrush = CreateSolidBrush(fillCol);
        HPEN fillPen = CreatePen(PS_SOLID, 1, fillCol);
        oldB = SelectObject(hdc, fillBrush);
        oldP = SelectObject(hdc, fillPen);
        RoundRect(hdc, trackLeft, centerY - trackH / 2, thumbX, centerY + trackH / 2, trackH, trackH);
        SelectObject(hdc, oldB);
        SelectObject(hdc, oldP);
        DeleteObject(fillBrush);
        DeleteObject(fillPen);
    }

    if (hover > 0.02f && enabled) {
        int glowR = static_cast<int>(std::roundf(10 + 4 * hover));
        COLORREF glowCol = lerpColor(COL_CARD_BG, COL_VIOLET_GLOW, hover);
        HBRUSH glowBrush = CreateSolidBrush(glowCol);
        HPEN glowPen = CreatePen(PS_SOLID, 1, glowCol);
        oldB = SelectObject(hdc, glowBrush);
        oldP = SelectObject(hdc, glowPen);
        Ellipse(hdc, thumbX - glowR, centerY - glowR, thumbX + glowR, centerY + glowR);
        SelectObject(hdc, oldB);
        SelectObject(hdc, oldP);
        DeleteObject(glowBrush);
        DeleteObject(glowPen);
    }

    int knobR = static_cast<int>(std::roundf(7 + 2 * hover));
    COLORREF knobFill = enabled ? lerpColor(COL_VIOLET_LIGHT, RGB(255, 255, 255), hover * 0.5f) : RGB(110, 110, 125);
    COLORREF knobBorder = enabled ? COL_VIOLET : RGB(80, 80, 95);

    HBRUSH knobBrush = CreateSolidBrush(knobFill);
    HPEN knobPen = CreatePen(PS_SOLID, 2, knobBorder);
    oldB = SelectObject(hdc, knobBrush);
    oldP = SelectObject(hdc, knobPen);
    Ellipse(hdc, thumbX - knobR, centerY - knobR, thumbX + knobR, centerY + knobR);
    SelectObject(hdc, oldB);
    SelectObject(hdc, oldP);
    DeleteObject(knobBrush);
    DeleteObject(knobPen);
}

void updateSliderFromMouseX(int idx, int mouseX) {
    RECT rc = g_sliderRects[idx];
    int padX = 10;
    int trackLeft = rc.left + padX;
    int trackRight = rc.right - padX;
    float ratio = static_cast<float>(mouseX - trackLeft) / static_cast<float>(trackRight - trackLeft);
    int newVal = static_cast<int>(std::roundf(std::max(0.0f, std::min(1.0f, ratio)) * 100.0f));

    if (idx == 0 && newVal != g_aliveGameVol.load()) {
        g_aliveGameVol = newVal;
        if (g_enableGameVol.load() && g_currentState.load() == 1) {
            g_targetGameVol = newVal / 100.0f;
            wakeAudioFader();
        }
        saveSettings();
    }
    else if (idx == 1 && newVal != g_deadGameVol.load()) {
        g_deadGameVol = newVal;
        if (g_enableGameVol.load() && g_currentState.load() == 0) {
            g_targetGameVol = newVal / 100.0f;
            wakeAudioFader();
        }
        saveSettings();
    }
    else if (idx == 2 && newVal != g_aliveMusicVol.load()) {
        g_aliveMusicVol = newVal;
        if (g_enableMusicVol.load() && g_currentState.load() == 1) {
            g_targetMusicVol = newVal / 100.0f;
            wakeAudioFader();
        }
        saveSettings();
    }
    else if (idx == 3 && newVal != g_deadMusicVol.load()) {
        g_deadMusicVol = newVal;
        int st = g_currentState.load();
        if (g_enableMusicVol.load() && (st == 0 || st == -1)) {
            g_targetMusicVol = newVal / 100.0f;
            wakeAudioFader();
        }
        saveSettings();
    }
}

void toggleMasterAutomation(HWND hWnd) {
    bool nextState = !g_masterActive.load();
    g_masterActive = nextState;
    playFeedbackTone(nextState);

    if (nextState) {
        g_forceResync = true;
        postStatusKind(MSG_AUTO_ON);
    }
    else {
        postStatusKind(MSG_AUTO_OFF);
    }
    if (hWnd && IsWindow(hWnd)) {
        RECT dotRect = { 24, 606, 38, 624 };
        InvalidateRect(hWnd, &dotRect, FALSE);
    }
}

void applyNewHotkey(HWND hWnd, UINT vk) {
    g_waitingForHotkey = false;
    HWND hHkBtn = GetDlgItem(hWnd, ID_BTN_HOTKEY);

    if (vk != VK_ESCAPE) {
        UINT oldVk = g_hotkeyVk.load();
        if (!isMouseHotkey(oldVk)) {
            UnregisterHotKey(hWnd, ID_HOTKEY_TOGGLE);
        }

        if (isMouseHotkey(vk)) {
            g_hotkeyVk = vk;
            saveSettings();
        }
        else {
            if (RegisterHotKey(hWnd, ID_HOTKEY_TOGGLE, MOD_NOREPEAT, vk)) {
                g_hotkeyVk = vk;
                saveSettings();
            }
            else {
                if (!isMouseHotkey(oldVk)) {
                    RegisterHotKey(hWnd, ID_HOTKEY_TOGGLE, MOD_NOREPEAT, oldVk);
                }
                postStatusKind(MSG_KEY_BUSY);
            }
        }
    }

    updateMouseHookState();

    if (hHkBtn) {
        std::wstring label = std::wstring(trStr(L"Kısayol: ", L"Hotkey: ")) + getKeyDisplayName(g_hotkeyVk.load());
        SetWindowTextW(hHkBtn, label.c_str());
        InvalidateRect(hHkBtn, nullptr, FALSE);
    }
    ensureAnimTimer(hWnd);
}

// ============================================================================
// ANA PENCERE MESAJ DONGUSU (WndProc)
// ============================================================================
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE: {
        hFontTitle = CreateFontW(19, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, TURKISH_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        hFontSub = CreateFontW(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, TURKISH_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        hFontSection = CreateFontW(13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, TURKISH_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        hFontRegular = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, TURKISH_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        hFontBold = CreateFontW(13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, TURKISH_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

        hBgBrush = CreateSolidBrush(COL_BG_DARK);
        hCardBrush = CreateSolidBrush(COL_CARD_BG);
        hStatusBrush = CreateSolidBrush(COL_STATUS_BG);

        CreateWindowExW(0, L"BUTTON", L"Kısayol: F9", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 286, 16, 114, 34, hWnd, reinterpret_cast<HMENU>(ID_BTN_HOTKEY), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"TR", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 405, 16, 27, 34, hWnd, reinterpret_cast<HMENU>(ID_BTN_LANG_TR), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"EN", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 435, 16, 27, 34, hWnd, reinterpret_cast<HMENU>(ID_BTN_LANG_EN), nullptr, nullptr);

        CreateWindowExW(0, L"BUTTON", L"Şarkıyı otomatik duraklat / başlat", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 104, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_MEDIA_PAUSE), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Şarkı ses seviyesini otomatik ayarla", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 138, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_MUSIC_VOL), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Bomba kurulunca odak modu (Müziği kıs)", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 172, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_BOMB_MODE), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Isınma süresinde (Warmup) şarkı çalsın", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 206, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_WARMUP), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Satın alma süresinde (Freezetime) şarkı çalsın", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 240, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_FREEZETIME), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Raund sonunda (CT / T Win) şarkı çalsın", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 274, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_ROUND_OVER), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"CS2 oyun içi sesini otomatik ayarla", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 28, 308, 424, 28, hWnd, reinterpret_cast<HMENU>(ID_CHK_GAME_VOL), nullptr, nullptr);

        hStatusLabel = CreateWindowExW(0, L"STATIC", L"Başlatılıyor...", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE, 42, 598, 198, 34, hWnd, nullptr, nullptr, nullptr);
        SendMessageW(hStatusLabel, WM_SETFONT, reinterpret_cast<WPARAM>(hFontSub), TRUE);

        CreateWindowExW(0, L"BUTTON", L"Steam Komutu", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 254, 596, 114, 38, hWnd, reinterpret_cast<HMENU>(ID_BTN_STEAM_CMD), nullptr, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Tepsiye Küçült", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 374, 596, 88, 38, hWnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), nullptr, nullptr);

        UINT savedVk = g_hotkeyVk.load();
        if (!isMouseHotkey(savedVk)) {
            RegisterHotKey(hWnd, ID_HOTKEY_TOGGLE, MOD_NOREPEAT, savedVk);
        }
        updateMouseHookState();
        refreshLocalizedUI(hWnd);
        return 0;
    }

    case WM_HOTKEY: {
        if (wParam == ID_HOTKEY_TOGGLE && !g_waitingForHotkey.load()) {
            toggleMasterAutomation(hWnd);
        }
        return 0;
    }

    case WM_APP_HOTKEY: {
        UINT vk = static_cast<UINT>(lParam);
        if (wParam == 1 && g_waitingForHotkey.load()) {
            applyNewHotkey(hWnd, vk);
        }
        else if (wParam == 0 && !g_waitingForHotkey.load()) {
            toggleMasterAutomation(hWnd);
        }
        return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (g_waitingForHotkey.load()) {
            UINT vk = static_cast<UINT>(wParam);
            if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) {
                return 0;
            }
            applyNewHotkey(hWnd, vk);
            return 0;
        }
        break;
    }

    case WM_SETCURSOR:
    case WM_MOUSELEAVE: {
        ensureAnimTimer(hWnd);
        break;
    }

    case WM_TIMER: {
        if (wParam != IDT_ANIM) return 0;
        if (g_inTray) {
            stopAnimTimer(hWnd);
            return 0;
        }

        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hWnd, &pt);

        bool anyAnimating = (g_draggingSlider != -1);
        bool needCanvasRedraw = false;

        bool targets[7] = {
            g_enableMediaPause.load(),
            g_enableMusicVol.load(),
            g_enableBombMode.load(),
            g_allowWarmup.load(),
            g_allowFreezeTime.load(),
            g_allowRoundOver.load(),
            g_enableGameVol.load()
        };

        for (int i = 0; i < 7; ++i) {
            HWND hBtn = GetDlgItem(hWnd, ID_CHK_MEDIA_PAUSE + i);
            if (!hBtn) continue;

            RECT rcBtn;
            GetWindowRect(hBtn, &rcBtn);
            MapWindowPoints(HWND_DESKTOP, hWnd, reinterpret_cast<LPPOINT>(&rcBtn), 2);

            float targetAnim = targets[i] ? 1.0f : 0.0f;
            float targetHover = PtInRect(&rcBtn, pt) ? 1.0f : 0.0f;

            float prevAnim = g_toggleAnim[i];
            float prevHover = g_toggleHover[i];

            g_toggleAnim[i] += (targetAnim - g_toggleAnim[i]) * 0.25f;
            g_toggleHover[i] += (targetHover - g_toggleHover[i]) * 0.25f;

            if (std::fabs(targetAnim - g_toggleAnim[i]) < 0.005f) g_toggleAnim[i] = targetAnim;
            if (std::fabs(targetHover - g_toggleHover[i]) < 0.005f) g_toggleHover[i] = targetHover;

            if (g_toggleAnim[i] != prevAnim || g_toggleHover[i] != prevHover) {
                InvalidateRect(hBtn, nullptr, FALSE);
                anyAnimating = true;
            }
        }

        int sliderTargets[4] = {
            g_aliveGameVol.load(),
            g_deadGameVol.load(),
            g_aliveMusicVol.load(),
            g_deadMusicVol.load()
        };

        for (int i = 0; i < 4; ++i) {
            RECT hitRc = g_sliderRects[i];
            InflateRect(&hitRc, 4, 4);

            float targetHover = (g_draggingSlider == i || PtInRect(&hitRc, pt)) ? 1.0f : 0.0f;
            float targetVal = static_cast<float>(sliderTargets[i]);

            float prevHover = g_sliderHover[i];
            float prevVal = g_sliderAnim[i];

            g_sliderHover[i] += (targetHover - g_sliderHover[i]) * 0.25f;
            g_sliderAnim[i] += (targetVal - g_sliderAnim[i]) * 0.38f;

            if (std::fabs(targetHover - g_sliderHover[i]) < 0.005f) g_sliderHover[i] = targetHover;
            if (std::fabs(targetVal - g_sliderAnim[i]) < 0.15f) g_sliderAnim[i] = targetVal;

            if (g_sliderHover[i] != prevHover || g_sliderAnim[i] != prevVal) {
                needCanvasRedraw = true;
                anyAnimating = true;
            }
        }

        int btnIds[5] = { ID_BTN_HOTKEY, ID_BTN_LANG_TR, ID_BTN_LANG_EN, ID_BTN_STEAM_CMD, ID_BTN_TRAY };
        for (int i = 0; i < 5; ++i) {
            HWND hBtn = GetDlgItem(hWnd, btnIds[i]);
            if (!hBtn) continue;
            RECT rcBtn;
            GetWindowRect(hBtn, &rcBtn);
            MapWindowPoints(HWND_DESKTOP, hWnd, reinterpret_cast<LPPOINT>(&rcBtn), 2);
            float targetBtnHover = PtInRect(&rcBtn, pt) ? 1.0f : 0.0f;
            float prevBtnHover = g_btnHover[i];
            g_btnHover[i] += (targetBtnHover - g_btnHover[i]) * 0.25f;
            if (std::fabs(targetBtnHover - g_btnHover[i]) < 0.005f) g_btnHover[i] = targetBtnHover;
            if (g_btnHover[i] != prevBtnHover) {
                InvalidateRect(hBtn, nullptr, FALSE);
                anyAnimating = true;
            }
        }

        if (needCanvasRedraw) {
            RECT card2Rect = { 18, 356, 462, 586 };
            InvalidateRect(hWnd, &card2Rect, FALSE);
        }

        if (!anyAnimating) {
            stopAnimTimer(hWnd);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        for (int i = 0; i < 4; ++i) {
            RECT hitRc = g_sliderRects[i];
            InflateRect(&hitRc, 6, 6);
            if (PtInRect(&hitRc, pt)) {
                g_draggingSlider = i;
                SetCapture(hWnd);
                updateSliderFromMouseX(i, pt.x);
                ensureAnimTimer(hWnd);
                RECT card2Rect = { 18, 356, 462, 586 };
                InvalidateRect(hWnd, &card2Rect, FALSE);
                break;
            }
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        ensureAnimTimer(hWnd);
        if (g_draggingSlider != -1) {
            int mouseX = static_cast<short>(LOWORD(lParam));
            updateSliderFromMouseX(g_draggingSlider, mouseX);
            RECT card2Rect = { 18, 356, 462, 586 };
            InvalidateRect(hWnd, &card2Rect, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (g_draggingSlider != -1) {
            g_draggingSlider = -1;
            ReleaseCapture();
            ensureAnimTimer(hWnd);
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);

        RECT clientRc;
        GetClientRect(hWnd, &clientRc);
        int w = clientRc.right - clientRc.left;
        int h = clientRc.bottom - clientRc.top;

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

        FillRect(memDC, &clientRc, hBgBrush);

        HBRUSH topAccent = CreateSolidBrush(COL_VIOLET);
        RECT topBar = { 0, 0, w, 3 };
        FillRect(memDC, &topBar, topAccent);
        DeleteObject(topAccent);

        SetBkMode(memDC, TRANSPARENT);
        SelectObject(memDC, hFontTitle);
        SetTextColor(memDC, COL_TEXT_MAIN);
        RECT titleRc = { 20, 14, 280, 38 };
        DrawTextW(memDC, trStr(L"CS2 Oto Müzik & Ses", L"CS2 Auto Music & Audio"), -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, hFontSub);
        SetTextColor(memDC, COL_VIOLET_LIGHT);
        RECT subRc = { 20, 40, 280, 58 };
        DrawTextW(memDC, L"VAC Güvenli GSI", -1, &subRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        drawRoundedCard(memDC, 18, 70, 444, 276, COL_CARD_BG, COL_CARD_BORDER);
        drawRoundedCard(memDC, 18, 356, 444, 230, COL_CARD_BG, COL_CARD_BORDER);
        drawRoundedCard(memDC, 18, 596, 228, 38, COL_STATUS_BG, COL_CARD_BORDER);

        SelectObject(memDC, hFontSection);
        SetTextColor(memDC, COL_VIOLET_LIGHT);
        RECT sec1Rc = { 34, 80, 440, 98 };
        DrawTextW(memDC, trStr(L"OTOMATİK KONTROL KURALLARI", L"AUTOMATIC CONTROL RULES"), -1, &sec1Rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT sec2Rc = { 34, 366, 440, 384 };
        DrawTextW(memDC, trStr(L"SES SEVİYELERİ (OYUN & ŞARKI)", L"VOLUME LEVELS (GAME & MUSIC)"), -1, &sec2Rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        bool gameVolOn = g_enableGameVol.load();
        bool musicVolOn = g_enableMusicVol.load();

        SelectObject(memDC, hFontRegular);
        SetTextColor(memDC, gameVolOn ? COL_TEXT_MAIN : COL_TEXT_MUTED);
        RECT lbl0 = { 34, 390, 370, 408 };
        DrawTextW(memDC, trStr(L"Hayattayken / Raund Başlayınca CS2 Sesi:", L"Alive / Round Start CS2 Volume:"), -1, &lbl0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT lbl1 = { 34, 438, 370, 456 };
        DrawTextW(memDC, trStr(L"Ölünce / Bekleme Süresinde CS2 Sesi:", L"Dead / Idle CS2 Volume:"), -1, &lbl1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SetTextColor(memDC, musicVolOn ? COL_TEXT_MAIN : COL_TEXT_MUTED);
        RECT lbl2 = { 34, 486, 370, 504 };
        DrawTextW(memDC, trStr(L"Hayattayken / Raund Başlayınca Şarkı Sesi:", L"Alive / Round Start Music Volume:"), -1, &lbl2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT lbl3 = { 34, 534, 370, 552 };
        DrawTextW(memDC, trStr(L"Ölünce / Bekleme Süresinde Şarkı Sesi:", L"Dead / Idle Music Volume:"), -1, &lbl3, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, hFontBold);
        SetTextColor(memDC, gameVolOn ? COL_VIOLET_LIGHT : COL_TEXT_MUTED);
        std::wstring v0 = L"%" + std::to_wstring(g_aliveGameVol.load());
        RECT val0 = { 370, 390, 446, 408 };
        DrawTextW(memDC, v0.c_str(), -1, &val0, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        std::wstring v1 = L"%" + std::to_wstring(g_deadGameVol.load());
        RECT val1 = { 370, 438, 446, 456 };
        DrawTextW(memDC, v1.c_str(), -1, &val1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        SetTextColor(memDC, musicVolOn ? COL_VIOLET_LIGHT : COL_TEXT_MUTED);
        std::wstring v2 = L"%" + std::to_wstring(g_aliveMusicVol.load());
        RECT val2 = { 370, 486, 446, 504 };
        DrawTextW(memDC, v2.c_str(), -1, &val2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        std::wstring v3 = L"%" + std::to_wstring(g_deadMusicVol.load());
        RECT val3 = { 370, 534, 446, 552 };
        DrawTextW(memDC, v3.c_str(), -1, &val3, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        drawVioletSlider(memDC, 0, gameVolOn);
        drawVioletSlider(memDC, 1, gameVolOn);
        drawVioletSlider(memDC, 2, musicVolOn);
        drawVioletSlider(memDC, 3, musicVolOn);

        COLORREF dotCol = g_masterActive.load() ? COL_VIOLET_LIGHT : RGB(105, 108, 118);
        HBRUSH dotBrush = CreateSolidBrush(dotCol);
        HPEN dotPen = CreatePen(PS_SOLID, 1, dotCol);
        HGDIOBJ oldB = SelectObject(memDC, dotBrush);
        HGDIOBJ oldP = SelectObject(memDC, dotPen);
        Ellipse(memDC, 27, 611, 35, 619);
        SelectObject(memDC, oldB);
        SelectObject(memDC, oldP);
        DeleteObject(dotBrush);
        DeleteObject(dotPen);

        BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);

        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdcStatic = reinterpret_cast<HDC>(wParam);
        HWND hCtrl = reinterpret_cast<HWND>(lParam);
        if (hCtrl == hStatusLabel) {
            SetTextColor(hdcStatic, COL_TEXT_MAIN);
            SetBkColor(hdcStatic, COL_STATUS_BG);
            return reinterpret_cast<LRESULT>(hStatusBrush);
        }
        SetBkColor(hdcStatic, COL_BG_DARK);
        return reinterpret_cast<LRESULT>(hBgBrush);
    }

    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT dis = reinterpret_cast<LPDRAWITEMSTRUCT>(lParam);
        if (dis->CtlID == ID_BTN_HOTKEY) {
            drawDarkButton(dis, 0);
        }
        else if (dis->CtlID == ID_BTN_LANG_TR) {
            drawDarkButton(dis, 1);
        }
        else if (dis->CtlID == ID_BTN_LANG_EN) {
            drawDarkButton(dis, 2);
        }
        else if (dis->CtlID == ID_BTN_STEAM_CMD) {
            drawDarkButton(dis, 3);
        }
        else if (dis->CtlID == ID_BTN_TRAY) {
            drawDarkButton(dis, 4);
        }
        else {
            drawModernToggle(dis);
        }
        return TRUE;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (HIWORD(wParam) == BN_CLICKED) {
            switch (id) {
            case ID_BTN_LANG_TR:
                if (g_lang.load() != LANG_TR) {
                    g_lang = LANG_TR;
                    saveSettings();
                    refreshLocalizedUI(hWnd);
                    ensureAnimTimer(hWnd);
                }
                return 0;
            case ID_BTN_LANG_EN:
                if (g_lang.load() != LANG_EN) {
                    g_lang = LANG_EN;
                    saveSettings();
                    refreshLocalizedUI(hWnd);
                    ensureAnimTimer(hWnd);
                }
                return 0;
            case ID_CHK_MEDIA_PAUSE:
                g_enableMediaPause = !g_enableMediaPause.load();
                InvalidateRect(GetDlgItem(hWnd, ID_CHK_WARMUP), nullptr, FALSE);
                InvalidateRect(GetDlgItem(hWnd, ID_CHK_FREEZETIME), nullptr, FALSE);
                InvalidateRect(GetDlgItem(hWnd, ID_CHK_ROUND_OVER), nullptr, FALSE);
                ensureAnimTimer(hWnd);
                break;
            case ID_CHK_MUSIC_VOL: {
                g_enableMusicVol = !g_enableMusicVol.load();
                InvalidateRect(GetDlgItem(hWnd, ID_CHK_WARMUP), nullptr, FALSE);
                InvalidateRect(GetDlgItem(hWnd, ID_CHK_FREEZETIME), nullptr, FALSE);
                InvalidateRect(GetDlgItem(hWnd, ID_CHK_ROUND_OVER), nullptr, FALSE);
                RECT card2Rect = { 18, 356, 462, 586 };
                InvalidateRect(hWnd, &card2Rect, FALSE);
                ensureAnimTimer(hWnd);
                break;
            }
            case ID_CHK_BOMB_MODE:
                g_enableBombMode = !g_enableBombMode.load();
                g_forceResync = true;
                ensureAnimTimer(hWnd);
                break;
            case ID_CHK_WARMUP:
                g_allowWarmup = !g_allowWarmup.load();
                ensureAnimTimer(hWnd);
                break;
            case ID_CHK_FREEZETIME:
                g_allowFreezeTime = !g_allowFreezeTime.load();
                ensureAnimTimer(hWnd);
                break;
            case ID_CHK_ROUND_OVER:
                g_allowRoundOver = !g_allowRoundOver.load();
                ensureAnimTimer(hWnd);
                break;
            case ID_CHK_GAME_VOL: {
                g_enableGameVol = !g_enableGameVol.load();
                RECT card2Rect = { 18, 356, 462, 586 };
                InvalidateRect(hWnd, &card2Rect, FALSE);
                ensureAnimTimer(hWnd);
                break;
            }
            case ID_BTN_HOTKEY: {
                bool nextWait = !g_waitingForHotkey.load();
                g_waitingForHotkey = nextWait;
                updateMouseHookState();
                HWND hHkBtn = GetDlgItem(hWnd, ID_BTN_HOTKEY);
                if (hHkBtn) {
                    std::wstring txt = nextWait
                        ? std::wstring(trStr(L"Tuşa basın...", L"Press a key..."))
                        : (std::wstring(trStr(L"Kısayol: ", L"Hotkey: ")) + getKeyDisplayName(g_hotkeyVk.load()));
                    SetWindowTextW(hHkBtn, txt.c_str());
                    InvalidateRect(hHkBtn, nullptr, FALSE);
                }
                SetFocus(hWnd);
                ensureAnimTimer(hWnd);
                return 0;
            }
            case ID_BTN_STEAM_CMD:
                copySteamLaunchCommandToClipboard(hWnd);
                return 0;
            case ID_BTN_TRAY:
                minimizeToTray(hWnd);
                return 0;
            case ID_TRAY_OPEN:
                restoreFromTray(hWnd);
                return 0;
            case ID_TRAY_EXIT:
                DestroyWindow(hWnd);
                return 0;
            }

            if (id >= ID_CHK_MEDIA_PAUSE && id <= ID_CHK_GAME_VOL) {
                saveSettings();
            }
        }
        return 0;
    }

    case WM_APP_STATUS: {
        wchar_t* text = reinterpret_cast<wchar_t*>(lParam);
        if (text) {
            if (hStatusLabel) SetWindowTextW(hStatusLabel, text);
            free(text);
        }
        return 0;
    }

    case WM_APP_TRAY: {
        if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
            restoreFromTray(hWnd);
        }
        else if (lParam == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU hMenu = CreatePopupMenu();
            AppendMenuW(hMenu, MF_STRING, ID_TRAY_OPEN, trStr(L"Arayüzü Aç", L"Open Window"));
            AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(hMenu, MF_STRING, ID_TRAY_EXIT, trStr(L"Tamamen Çıkış Yap", L"Exit Completely"));
            SetForegroundWindow(hWnd);
            TrackPopupMenu(hMenu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hWnd, nullptr);
            DestroyMenu(hMenu);
        }
        return 0;
    }

    case WM_APP_WAKEUP:
        restoreFromTray(hWnd);
        return 0;

    case WM_APP_EXIT:
    case WM_CLOSE:
        DestroyWindow(hWnd);
        return 0;

    case WM_DESTROY: {
        if (g_mouseHook) {
            UnhookWindowsHookEx(g_mouseHook);
            g_mouseHook = nullptr;
        }
        if (!isMouseHotkey(g_hotkeyVk.load())) {
            UnregisterHotKey(hWnd, ID_HOTKEY_TOGGLE);
        }
        stopAnimTimer(hWnd);
        if (g_inTray) {
            NOTIFYICONDATAW nid = {};
            nid.cbSize = sizeof(NOTIFYICONDATAW);
            nid.hWnd = hWnd;
            nid.uID = 1;
            Shell_NotifyIconW(NIM_DELETE, &nid);
            g_inTray = false;
        }
        g_running = false;
        wakeAudioFader();
        if (g_serverSocket != INVALID_SOCKET) {
            closesocket(g_serverSocket);
            g_serverSocket = INVALID_SOCKET;
        }
        if (hAppIconBig) DestroyIcon(hAppIconBig);
        if (hAppIconSmall) DestroyIcon(hAppIconSmall);
        DeleteObject(hFontTitle);
        DeleteObject(hFontSub);
        DeleteObject(hFontSection);
        DeleteObject(hFontRegular);
        DeleteObject(hFontBold);
        DeleteObject(hBgBrush);
        DeleteObject(hCardBrush);
        DeleteObject(hStatusBrush);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hWnd, message, wParam, lParam);
}

int WINAPI wWinMain(
    _In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR lpCmdLine,
    _In_ int nCmdShow)
{
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\CS2OtoMuzik_SingleInstance_Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        launchGameFromCommandLine(lpCmdLine);
        HWND hExisting = FindWindowW(L"CS2AutoMusicVioletWindowClass", nullptr);
        if (hExisting) {
            PostMessageW(hExisting, WM_APP_WAKEUP, 0, 0);
        }
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    launchGameFromCommandLine(lpCmdLine);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    loadSettings();

    hAppIconBig = createCustomVioletIcon(32);
    hAppIconSmall = createCustomVioletIcon(16);

    const wchar_t CLASS_NAME[] = L"CS2AutoMusicVioletWindowClass";
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = hAppIconBig;
    wc.hIconSm = hAppIconSmall;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(COL_BG_DARK);
    wc.lpszClassName = CLASS_NAME;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT winRect = { 0, 0, 480, 648 };
    AdjustWindowRect(&winRect, style, FALSE);

    hMainWnd = CreateWindowExW(
        0,
        CLASS_NAME,
        L"CS2 Oto Müzik & Ses Kontrolcüsü",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        winRect.right - winRect.left,
        winRect.bottom - winRect.top,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );

    if (!hMainWnd) {
        CoUninitialize();
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    SendMessageW(hMainWnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hAppIconBig));
    SendMessageW(hMainWnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hAppIconSmall));

    BOOL useDarkMode = TRUE;
    DwmSetWindowAttribute(hMainWnd, 20, &useDarkMode, sizeof(useDarkMode));
    COLORREF titleBarColor = COL_BG_DARK;
    DwmSetWindowAttribute(hMainWnd, 35, &titleBarColor, sizeof(titleBarColor));

    ShowWindow(hMainWnd, nCmdShow);
    UpdateWindow(hMainWnd);

    std::thread serverThread(gsiServerThread);
    serverThread.detach();

    std::thread faderThread(audioFaderThread);
    faderThread.detach();

    std::thread watcherThread(cs2WatcherThread);
    watcherThread.detach();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    if (hMutex) CloseHandle(hMutex);
    return static_cast<int>(msg.wParam);
}