// Play.exe -- graphical Windows starter for Clock Tower II: The Struggle Within.
// Own code, MIT licensed. Shows a launcher window, accepts a dragged/browsed
// disc image or archive, runs tools/quick_start.ps1 without a console window,
// and starts the game when the disc is ready.
// After a change, rebuild the tracked exe: python tools/devtest.py play-exe
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <cwctype>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kClassName[] = L"ClockTower2PlayUI";
constexpr UINT_PTR kTimerId = 1;
constexpr wchar_t kErrorMark[] = L"ERROR: ";    // quick_start.ps1 puts it before its last word

enum class State { NeedDisc, Preparing, Ready, Error };

struct App {
    HWND hwnd = nullptr;
    HINSTANCE inst = nullptr;
    int dpi = 96;
    std::wstring root;
    std::wstring script;
    std::wstring statusFile;
    std::wstring logFile;
    std::wstring consoleLog;
    std::wstring rememberFile;
    std::wstring disc;
    std::wstring status;
    std::wstring detail;
    State state = State::NeedDisc;

    HFONT fTitle = nullptr;
    HFONT fSub = nullptr;
    HFONT fLabel = nullptr;
    HFONT fBody = nullptr;
    HFONT fSmall = nullptr;
    HFONT fButton = nullptr;
    bool fontsLoaded = false;

    bool hoverBrowse = false;
    bool hoverPlay = false;
    RECT browseRect{};
    RECT playRect{};

    PROCESS_INFORMATION prep{};
    HANDLE job = nullptr;       // holds the whole build; Windows ends it when this closes
    bool prepRunning = false;
    bool rebuild = false;       // -Rebuild was given; used by the first preparation
    int anim = 0;
    std::wstring lastStatusLine;
};

App g;

int S(int v) { return MulDiv(v, g.dpi, 96); }

bool FileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
bool DirExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring FirstLine(std::wstring s) {
    const size_t nl = s.find_first_of(L"\r\n");
    if (nl != std::wstring::npos) s.resize(nl);
    return s;
}

std::wstring ReadUtf8(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 || size.QuadPart > (1 << 20)) {
        CloseHandle(f);
        return {};
    }
    std::string bytes(size_t(size.QuadPart), '\0');
    DWORD got = 0;
    const BOOL ok = ReadFile(f, bytes.data(), DWORD(bytes.size()), &got, nullptr);
    CloseHandle(f);
    if (!ok || got == 0) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(got), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(got), out.data(), n);
    while (!out.empty() && (out.back() == L'\n' || out.back() == L'\r')) out.pop_back();
    return out;
}

void WriteUtf8(const std::wstring& path, const std::wstring& text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return;
    std::string bytes(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), bytes.data(), n, nullptr, nullptr);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(f, bytes.data(), DWORD(bytes.size()), &wrote, nullptr);
    CloseHandle(f);
}

std::wstring Quote(const std::wstring& arg) {
    std::wstring out = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"') out += L"\\\"";
        else out += c;
    }
    out += L"\"";
    return out;
}

void MakeFonts() {
    if (g.fontsLoaded) return;
    const std::wstring cinzel = g.root + L"\\launcher\\fonts\\Cinzel.ttf";
    const std::wstring garamond = g.root + L"\\launcher\\fonts\\EBGaramond.ttf";
    if (FileExists(cinzel)) AddFontResourceExW(cinzel.c_str(), FR_PRIVATE, nullptr);
    if (FileExists(garamond)) AddFontResourceExW(garamond.c_str(), FR_PRIVATE, nullptr);
    auto make = [](int px, int weight, const wchar_t* face) {
        return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           VARIABLE_PITCH, face);
    };
    g.fTitle = make(42, FW_NORMAL, L"Cinzel");
    g.fSub = make(17, FW_NORMAL, L"EB Garamond");
    g.fLabel = make(16, FW_BOLD, L"EB Garamond");
    g.fBody = make(19, FW_NORMAL, L"EB Garamond");
    g.fSmall = make(14, FW_NORMAL, L"EB Garamond");
    g.fButton = make(20, FW_NORMAL, L"Cinzel");
    g.fontsLoaded = true;
}

void DestroyFonts() {
    for (HFONT* f : {&g.fTitle, &g.fSub, &g.fLabel, &g.fBody, &g.fSmall, &g.fButton}) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
    const std::wstring cinzel = g.root + L"\\launcher\\fonts\\Cinzel.ttf";
    const std::wstring garamond = g.root + L"\\launcher\\fonts\\EBGaramond.ttf";
    if (FileExists(cinzel)) RemoveFontResourceExW(cinzel.c_str(), FR_PRIVATE, nullptr);
    if (FileExists(garamond)) RemoveFontResourceExW(garamond.c_str(), FR_PRIVATE, nullptr);
}

bool PrepBusy() { return g.prepRunning && g.state == State::Preparing; }

void StartPreparation();

void SetState(State s, const std::wstring& status) {
    g.state = s;
    g.status = status;
    if (g.hwnd) InvalidateRect(g.hwnd, nullptr, FALSE);
}

void RememberDisc(const std::wstring& path) {
    const std::wstring buildDir = g.root + L"\\build";
    if (!DirExists(buildDir)) CreateDirectoryW(buildDir.c_str(), nullptr);
    WriteUtf8(g.rememberFile, path);
}

void ChooseDisc() {
    if (PrepBusy()) return;
    wchar_t file[32768] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter =
        L"Clock Tower II disc (*.cue;*.bin;*.iso;*.img;*.chd;*.zip;*.7z)\0"
        L"*.cue;*.bin;*.iso;*.img;*.chd;*.zip;*.7z\0"
        L"All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = DWORD(sizeof file / sizeof file[0]);
    ofn.lpstrTitle = L"Select your Clock Tower II - The Struggle Within (USA) disc";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    std::wstring startDir;
    if (!g.disc.empty()) {
        const size_t slash = g.disc.find_last_of(L"\\/");
        if (slash != std::wstring::npos) startDir = g.disc.substr(0, slash);
    }
    if (startDir.empty() || !DirExists(startDir)) {
        const std::wstring downloads = g.root.substr(0, g.root.find_last_of(L'\\')) + L"\\Downloads";
        const std::wstring discDir = g.root + L"\\disc";
        if (DirExists(downloads)) startDir = downloads;
        else if (DirExists(discDir)) startDir = discDir;
        else startDir = g.root;
    }
    ofn.lpstrInitialDir = startDir.c_str();
    if (!GetOpenFileNameW(&ofn)) return;
    if (!FileExists(file)) return;
    g.disc = file;
    RememberDisc(g.disc);
    StartPreparation();
}

void FillRectColor(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
    (void)dc;
}

void FrameRectColor(HDC dc, const RECT& r, COLORREF c, int w) {
    for (int i = 0; i < w; ++i) {
        RECT t{r.left + i, r.top + i, r.right - i, r.bottom - i};
        HBRUSH b = CreateSolidBrush(c);
        FrameRect(dc, &t, b);
        DeleteObject(b);
    }
}

void DrawTextIn(HDC dc, const std::wstring& text, HFONT font, COLORREF color, RECT r, UINT flags) {
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), int(text.size()), &r, flags | DT_NOPREFIX);
}

void Paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(g.hwnd, &ps);
    RECT client;
    GetClientRect(g.hwnd, &client);
    const int w = client.right, h = client.bottom;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
    const HGDIOBJ oldBmp = SelectObject(mem, bmp);

    FillRectColor(mem, client, RGB(8, 8, 14));

    const RECT border{S(14), S(14), w - S(14), h - S(14)};
    FrameRectColor(mem, border, RGB(0, 150, 150), S(2));

    RECT titleR{S(24), S(28), w - S(24), S(82)};
    DrawTextIn(mem, L"CLOCK TOWER II", g.fTitle, RGB(205, 205, 245), titleR,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT subR{S(24), S(80), w - S(24), S(108)};
    DrawTextIn(mem, L"T H E   S T R U G G L E   W I T H I N", g.fSub, RGB(145, 145, 205), subR,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT heading{S(48), S(126), S(300), S(148)};
    DrawTextIn(mem, L"Disc", g.fLabel, RGB(255, 235, 90), heading,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const RECT box{S(48), S(148), w - S(48), S(214)};
    FillRectColor(mem, box, RGB(4, 4, 9));
    FrameRectColor(mem, box, RGB(0, 125, 125), S(1));
    if (g.disc.empty()) {
        RECT r1{S(62), S(156), w - S(62), S(184)};
        DrawTextIn(mem, L"Drop your disc file here, or click BROWSE", g.fBody, RGB(205, 205, 225), r1,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT r2{S(62), S(184), w - S(62), S(206)};
        DrawTextIn(mem, L".7z  .zip  .cue/.bin  .chd", g.fSmall, RGB(140, 140, 165), r2,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        const size_t slash = g.disc.find_last_of(L"\\/");
        const std::wstring name = slash == std::wstring::npos ? g.disc : g.disc.substr(slash + 1);
        RECT r1{S(62), S(156), w - S(62), S(184)};
        DrawTextIn(mem, name, g.fBody, RGB(235, 235, 250), r1,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT r2{S(62), S(184), w - S(62), S(206)};
        DrawTextIn(mem, g.disc, g.fSmall, RGB(130, 130, 155), r2,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    }

    RECT statusR{S(48), S(224), w - S(48), S(250)};
    COLORREF statusColor = RGB(200, 200, 220);
    std::wstring status = g.status;
    if (g.state == State::Preparing) statusColor = RGB(120, 220, 235);
    else if (g.state == State::Ready) statusColor = RGB(235, 235, 250);
    else if (g.state == State::Error) statusColor = RGB(255, 115, 115);
    DrawTextIn(mem, status, g.fBody, statusColor, statusR,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (g.state == State::Preparing) {
        const RECT bar{S(48), S(258), w - S(48), S(268)};
        FillRectColor(mem, bar, RGB(20, 20, 34));
        FrameRectColor(mem, bar, RGB(0, 100, 100), 1);
        const int len = bar.right - bar.left - 6;
        const int chunk = len / 5;
        const int span = len - chunk;
        const int pos = span > 0 ? (g.anim * 14) % (span * 2) : 0;
        const int x = pos <= span ? pos : span * 2 - pos;
        RECT fill{bar.left + 3 + x, bar.top + 3, bar.left + 3 + x + chunk, bar.bottom - 3};
        FillRectColor(mem, fill, RGB(0, 190, 190));
    }

    const int bw = S(185), bh = S(54), gap = S(36);
    const int left = (w - (bw * 2 + gap)) / 2;
    g.browseRect = RECT{left, S(304), left + bw, S(304) + bh};
    g.playRect = RECT{left + bw + gap, S(304), left + bw * 2 + gap, S(304) + bh};
    const bool canBrowse = !PrepBusy();
    const bool canPlay = g.state == State::Ready;

    auto drawButton = [&](const RECT& r, const std::wstring& label, bool enabled, bool hover) {
        const COLORREF top = !enabled ? RGB(26, 26, 40) : hover ? RGB(92, 92, 178) : RGB(65, 65, 138);
        const COLORREF bot = !enabled ? RGB(17, 17, 28) : hover ? RGB(45, 45, 112) : RGB(31, 31, 84);
        const COLORREF edge = enabled ? (hover ? RGB(150, 190, 240) : RGB(90, 115, 195)) : RGB(55, 55, 75);
        RECT half{r.left, r.top, r.right, (r.top + r.bottom) / 2};
        FillRectColor(mem, half, top);
        RECT half2{r.left, (r.top + r.bottom) / 2, r.right, r.bottom};
        FillRectColor(mem, half2, bot);
        FrameRectColor(mem, r, edge, S(2));
        RECT tr = r;
        DrawTextIn(mem, label, g.fButton, enabled ? RGB(238, 238, 252) : RGB(105, 105, 130), tr,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    drawButton(g.browseRect, L"BROWSE", canBrowse, g.hoverBrowse);
    drawButton(g.playRect, PrepBusy() ? L"LOADING" : L"PLAY", canPlay, g.hoverPlay);

    RECT foot{S(48), S(382), w - S(48), S(414)};
    std::wstring footText = g.detail.empty()
        ? L"First run unpacks the disc and builds once; later runs open straight here."
        : g.detail;
    DrawTextIn(mem, footText, g.fSmall, RGB(120, 120, 145), foot,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(g.hwnd, &ps);
}

// Forget the setup, and end whatever is left of it.
void ReleasePrep() {
    if (!g.prepRunning) return;
    CloseHandle(g.job);
    CloseHandle(g.prep.hProcess);
    CloseHandle(g.prep.hThread);
    g.job = nullptr;
    g.prep = {};
    g.prepRunning = false;
}

void OnPrepFinished() {
    DWORD code = 1;
    GetExitCodeProcess(g.prep.hProcess, &code);
    ReleasePrep();
    if (code == 0) {
        const std::wstring stamp = g.root + L"\\build\\quick\\.quick-start-disc";
        const std::wstring resolved = FirstLine(ReadUtf8(stamp));
        if (!resolved.empty() && FileExists(resolved)) {
            g.disc = resolved;
            RememberDisc(g.disc);
        }
        g.detail.clear();
        SetState(State::Ready, L"Ready to play.");
    } else {
        const std::wstring logHint = L"See " + g.logFile + L" for details.";
        std::wstring message = ReadUtf8(g.statusFile);
        if (message.rfind(kErrorMark, 0) == 0) {
            message.erase(0, wcslen(kErrorMark));
            SetState(State::Error, FirstLine(message));
        } else {        // the script died before it could say why
            SetState(State::Error, L"Could not prepare the game.");
            g.detail = logHint;
            message = L"Preparation failed (exit " + std::to_wstring(code) + L").\n\n" + logHint;
            std::wstring tail = ReadUtf8(g.consoleLog);
            if (tail.empty()) tail = ReadUtf8(g.logFile);
            if (tail.size() > 700) tail = tail.substr(tail.size() - 700);
            if (!tail.empty()) message += L"\n\n" + tail;
        }
        MessageBoxW(g.hwnd, message.c_str(), L"Clock Tower II", MB_OK | MB_ICONERROR);
    }
}

void Tick() {
    if (g.state == State::Preparing) {
        ++g.anim;
        const std::wstring line = ReadUtf8(g.statusFile);
        if (!line.empty() && line != g.lastStatusLine && line.rfind(kErrorMark, 0) != 0) {
            g.lastStatusLine = line;
            g.status = line;
        }
        if (g.prepRunning && WaitForSingleObject(g.prep.hProcess, 0) == WAIT_OBJECT_0) {
            OnPrepFinished();
        }
        if (g.hwnd) InvalidateRect(g.hwnd, nullptr, FALSE);
    }
}

void StartPreparation() {
    if (g.prepRunning) return;
    const std::wstring buildDir = g.root + L"\\build";
    if (!DirExists(buildDir)) CreateDirectoryW(buildDir.c_str(), nullptr);
    DeleteFileW(g.statusFile.c_str());
    g.lastStatusLine.clear();
    g.detail.clear();
    SetState(State::Preparing, L"Preparing your disc...");

    const std::wstring logDir = g.root + L"\\build";
    if (!DirExists(logDir)) CreateDirectoryW(logDir.c_str(), nullptr);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    HANDLE log = CreateFileW(g.consoleLog.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        SetState(State::Error, L"Could not create the build log.");
        return;
    }

    wchar_t sys[MAX_PATH];
    std::wstring powershell = L"powershell.exe";
    if (GetSystemDirectoryW(sys, MAX_PATH)) {
        const std::wstring full = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        if (FileExists(full)) powershell = full;
    }
    std::wstring cmd = Quote(powershell) +
        L" -NoProfile -STA -ExecutionPolicy Bypass -WindowStyle Hidden -File " + Quote(g.script) +
        L" -Disc " + Quote(g.disc) + L" -NoLaunch -StatusFile " + Quote(g.statusFile) +
        (g.rebuild ? L" -Rebuild" : L"");
    g.rebuild = false;
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(0);

    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = log;
    si.hStdError = log;
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, g.root.c_str(), &si, &pi);
    CloseHandle(log);
    // The job takes in everything the script starts, so the build cannot outlive this window.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (ok && !(job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof limit) &&
                AssignProcessToJobObject(job, pi.hProcess))) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        ok = FALSE;
    }
    if (!ok) {
        if (job) CloseHandle(job);
        SetState(State::Error, L"Could not start Windows PowerShell to prepare the game.");
        return;
    }
    ResumeThread(pi.hThread);
    g.job = job;
    g.prep = pi;
    g.prepRunning = true;
    SetTimer(g.hwnd, kTimerId, 120, nullptr);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void LaunchGame() {
    if (g.state != State::Ready || PrepBusy()) return;
    const std::wstring game = g.root + L"\\build\\quick\\Clock_Tower_II_-_The_Struggle_Within.exe";
    if (!FileExists(game)) {
        SetState(State::Error, L"The game executable is missing; click BROWSE to rebuild.");
        return;
    }
    const std::wstring cmd = Quote(game) + L" --no-launcher --disc " + Quote(g.disc);
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(0);
    std::wstring work = g.root + L"\\build\\quick";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        work.c_str(), &si, &pi)) {
        MessageBoxW(g.hwnd, L"Could not start Clock Tower II.", L"Clock Tower II",
                    MB_OK | MB_ICONERROR);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DestroyWindow(g.hwnd);
}

bool IsDiscFile(const std::wstring& p) {
    const size_t dot = p.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = p.substr(dot);
    for (wchar_t& c : ext) c = wchar_t(towlower(c));
    return ext == L".cue" || ext == L".bin" || ext == L".iso" || ext == L".img" ||
           ext == L".chd" || ext == L".zip" || ext == L".7z";
}

std::wstring FindDiscInDiscFolder() {
    const std::wstring base = g.root + L"\\disc";
    if (!DirExists(base)) return {};
    std::vector<std::wstring> dirs{base};
    for (size_t i = 0; i < dirs.size() && i < 64; ++i) {
        WIN32_FIND_DATAW fd{};
        const std::wstring pattern = dirs[i] + L"\\*";
        HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.cFileName[0] == L'.') continue;
            const std::wstring path = dirs[i] + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (dirs.size() < 64) dirs.push_back(path);
                continue;
            }
            const size_t dot = path.find_last_of(L'.');
            if (dot == std::wstring::npos) continue;
            std::wstring ext = path.substr(dot);
            for (wchar_t& c : ext) c = wchar_t(towlower(c));
            if (ext == L".cue" || ext == L".chd" || ext == L".iso" || ext == L".img") {
                FindClose(h);
                return path;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return {};
}

void InitializeDisc() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring cli;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring a = argv[i];
            if (_wcsicmp(a.c_str(), L"-Disc") == 0 && i + 1 < argc) {
                cli = argv[++i];
            } else if (_wcsicmp(a.c_str(), L"-Rebuild") == 0) {
                g.rebuild = true;
            } else if (!a.empty() && a[0] != L'-' && cli.empty() && FileExists(a)) {
                cli = a;
            }
        }
        LocalFree(argv);
    }
    if (!cli.empty() && FileExists(cli)) {
        g.disc = cli;
        RememberDisc(g.disc);
    } else if (FileExists(g.rememberFile)) {
        const std::wstring saved = ReadUtf8(g.rememberFile);
        if (!saved.empty() && FileExists(saved)) g.disc = saved;
    }
    if (g.disc.empty()) {
        const std::wstring stamp = g.root + L"\\build\\quick\\.quick-start-disc";
        if (FileExists(stamp)) {
            const std::wstring saved = ReadUtf8(stamp);
            if (!saved.empty() && FileExists(saved)) g.disc = saved;
        }
    }
    if (g.disc.empty()) {
        const std::wstring found = FindDiscInDiscFolder();
        if (!found.empty()) g.disc = found;
    }
    if (!g.disc.empty()) {
        RememberDisc(g.disc);
        StartPreparation();
    } else {
        SetState(State::NeedDisc, L"Select or drop your own Clock Tower II (USA) disc.");
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g.hwnd = hwnd;
        DragAcceptFiles(hwnd, TRUE);
        return 0;
    case WM_PAINT:
        Paint();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER:
        if (wp == kTimerId) Tick();
        return 0;
    case WM_DROPFILES: {
        wchar_t file[32768] = {};
        const UINT n = DragQueryFileW(reinterpret_cast<HDROP>(wp), 0, file,
                                      DWORD(sizeof file / sizeof file[0]));
        DragFinish(reinterpret_cast<HDROP>(wp));
        if (n > 0 && FileExists(file) && !PrepBusy()) {
            if (!IsDiscFile(file)) {
                MessageBoxW(hwnd, L"That file is not a disc image or archive (.7z, .zip, .cue/.bin, .chd, .iso).",
                            L"Clock Tower II", MB_OK | MB_ICONWARNING);
                return 0;
            }
            g.disc = file;
            RememberDisc(g.disc);
            StartPreparation();
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        const POINT p{int(LOWORD(lp)), int(HIWORD(lp))};
        const bool hb = !PrepBusy() && PtInRect(&g.browseRect, p);
        const bool hp = g.state == State::Ready && PtInRect(&g.playRect, p);
        if (hb != g.hoverBrowse || hp != g.hoverPlay) {
            g.hoverBrowse = hb;
            g.hoverPlay = hp;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g.hoverBrowse || g.hoverPlay) {
            g.hoverBrowse = g.hoverPlay = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT) {
            POINT p{};
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
            const bool hand = (!PrepBusy() && PtInRect(&g.browseRect, p)) ||
                              (g.state == State::Ready && PtInRect(&g.playRect, p));
            SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        const POINT p{int(LOWORD(lp)), int(HIWORD(lp))};
        if (!PrepBusy() && PtInRect(&g.browseRect, p)) ChooseDisc();
        else if (g.state == State::Ready && PtInRect(&g.playRect, p)) LaunchGame();
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_RETURN && g.state == State::Ready) LaunchGame();
        else if (wp == VK_ESCAPE) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_CLOSE:
        if (PrepBusy()) {
            if (MessageBoxW(hwnd, L"The first-run setup is still running. Close anyway?",
                            L"Clock Tower II", MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        ReleasePrep();
        KillTimer(hwnd, kTimerId);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware();
    g.inst = inst;
    wchar_t module[32768];
    const DWORD n = GetModuleFileNameW(nullptr, module, DWORD(sizeof module / sizeof module[0]));
    if (n == 0 || n >= sizeof module / sizeof module[0]) return 1;
    g.root.assign(module, n);
    const size_t slash = g.root.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return 1;
    g.root.resize(slash);
    g.script = g.root + L"\\tools\\quick_start.ps1";
    if (!FileExists(g.script)) {
        MessageBoxW(nullptr, L"tools\\quick_start.ps1 was not found next to Play.exe.\n"
                            L"Keep Play.exe in the root of the cloned repository.",
                    L"Clock Tower II", MB_OK | MB_ICONERROR);
        return 1;
    }
    const std::wstring buildDir = g.root + L"\\build";
    if (!DirExists(buildDir)) CreateDirectoryW(buildDir.c_str(), nullptr);
    // One Play.exe per folder: the open handle is the lock, and Windows drops it at exit.
    const std::wstring lock = buildDir + L"\\play.lock";
    if (CreateFileW(lock.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE,
                    nullptr) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION) {
        // shortcut: may raise the window of a copy in another folder, if two folders are in use.
        if (HWND open = FindWindowW(kClassName, nullptr)) {
            if (IsIconic(open)) ShowWindow(open, SW_RESTORE);
            SetForegroundWindow(open);
        }
        return 0;
    }
    g.statusFile = buildDir + L"\\quick-start-status.txt";
    g.logFile = buildDir + L"\\quick-start-build.log";
    g.consoleLog = buildDir + L"\\quick-start-console.log";
    g.rememberFile = buildDir + L"\\play-disc.txt";

    HDC screen = GetDC(nullptr);
    g.dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if (screen) ReleaseDC(nullptr, screen);
    if (g.dpi < 96) g.dpi = 96;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) return 1;

    RECT r{0, 0, S(720), S(448)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&r, style, FALSE, 0);
    const int ww = r.right - r.left, wh = r.bottom - r.top;
    const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    const int x = (sw - ww) / 2, y = (sh - wh) / 2;

    g.hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kClassName, L"Clock Tower II",
                             style, x, y, ww, wh, nullptr, nullptr, inst, nullptr);
    if (!g.hwnd) return 1;
    MakeFonts();
    InitializeDisc();
    ShowWindow(g.hwnd, show ? show : SW_SHOWNORMAL);
    UpdateWindow(g.hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyFonts();
    return 0;
}
