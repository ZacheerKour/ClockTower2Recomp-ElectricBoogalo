// Play.exe -- tiny MIT-licensed Windows launcher for Clock Tower II.
// Starts tools/quick_start.ps1 with this executable's folder as the project
// root and forwards any command-line arguments (for example a dragged disc).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static std::wstring RestArgs() {
    const wchar_t* cmd = GetCommandLineW();
    const wchar_t* p = cmd;
    if (*p == L'"') {
        ++p;
        while (*p && *p != L'"') ++p;
        if (*p) ++p;
    } else {
        while (*p && *p != L' ' && *p != L'\t') ++p;
    }
    while (*p == L' ' || *p == L'\t') ++p;
    return std::wstring(p);
}

static bool FileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

int main() {
    wchar_t module[32768];
    const DWORD n = GetModuleFileNameW(nullptr, module, DWORD(sizeof module / sizeof module[0]));
    if (n == 0 || n >= sizeof module / sizeof module[0]) {
        MessageBoxW(nullptr, L"Could not locate Play.exe.", L"Clock Tower II", MB_OK | MB_ICONERROR);
        return 1;
    }
    std::wstring root(module, n);
    const std::size_t slash = root.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        MessageBoxW(nullptr, L"Could not locate the project folder.", L"Clock Tower II", MB_OK | MB_ICONERROR);
        return 1;
    }
    root.resize(slash);
    const std::wstring script = root + L"\\tools\\quick_start.ps1";
    if (!FileExists(script)) {
        MessageBoxW(nullptr, L"tools\\quick_start.ps1 was not found next to Play.exe.\n"
                            L"Keep Play.exe in the root of the cloned repository.",
                    L"Clock Tower II", MB_OK | MB_ICONERROR);
        return 1;
    }

    wchar_t sys[MAX_PATH];
    std::wstring powershell = L"powershell.exe";
    if (GetSystemDirectoryW(sys, MAX_PATH)) {
        const std::wstring full = std::wstring(sys) +
            L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        if (FileExists(full)) powershell = full;
    }
    std::wstring command = L"\"" + powershell + L"\" -NoProfile -STA -ExecutionPolicy Bypass -File \""
                         + script + L"\"";
    const std::wstring rest = RestArgs();
    if (!rest.empty()) command += L" " + rest;

    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_command(command.begin(), command.end());
    mutable_command.push_back(0);
    if (!CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        root.c_str(), &si, &pi)) {
        MessageBoxW(nullptr, L"Could not start Windows PowerShell to open the launcher.",
                    L"Clock Tower II", MB_OK | MB_ICONERROR);
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) {
        if (GetConsoleWindow()) {
            std::fputs("\nClock Tower II could not start. See the message above.\n", stderr);
            std::system("pause");
        }
        MessageBoxW(nullptr, L"Clock Tower II could not start. See the console output for details.",
                    L"Clock Tower II", MB_OK | MB_ICONERROR);
    }
    return static_cast<int>(code);
}
