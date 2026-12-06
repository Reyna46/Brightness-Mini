#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <string>
#include <cstring>

#include "resource.h"

namespace {

constexpr wchar_t kUninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\BrightnessMini";
constexpr wchar_t kRunKey[]       = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring GetInstallDir() {
    wchar_t appData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData))) {
        return std::wstring(appData) + L"\\BrightnessMini";
    }
    return L"C:\\BrightnessMini";
}

std::wstring GetStartMenuShortcutPath() {
    wchar_t programs[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, programs))) {
        return std::wstring(programs) + L"\\Brightness Mini.lnk";
    }
    return {};
}

bool CreateShortcut(const std::wstring& lnkPath, const std::wstring& targetExe, const std::wstring& desc) {
    if (lnkPath.empty()) return false;
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&psl))) || !psl) {
        return false;
    }
    psl->SetPath(targetExe.c_str());
    psl->SetDescription(desc.c_str());
    psl->SetIconLocation(targetExe.c_str(), 0);

    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

bool ExtractEmbeddedExe(HINSTANCE hInst, const std::wstring& destPath) {
    HRSRC hRes = FindResourceW(hInst, MAKEINTRESOURCEW(IDR_EMBEDDED_EXE), RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hMem = LoadResource(hInst, hRes);
    if (!hMem) return false;
    const void* data = LockResource(hMem);
    const DWORD size = SizeofResource(hInst, hRes);
    if (!data || size == 0) return false;

    HANDLE hFile = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD written = 0;
    const BOOL ok = WriteFile(hFile, data, size, &written, nullptr);
    CloseHandle(hFile);
    return ok && written == size;
}

void WriteRegSz(HKEY hKey, const wchar_t* name, const std::wstring& val) {
    RegSetValueExW(hKey, name, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(val.c_str()),
                   static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
}

void StopRunningApp() {
    HWND existing = FindWindowW(L"BrightnessMini_HostWnd", nullptr);
    if (existing) {
        PostMessageW(existing, WM_CLOSE, 0, 0);
        Sleep(350);
    }
}

bool PerformInstall(HINSTANCE hInst, bool enableStartup, bool launchAfter) {
    StopRunningApp();

    const std::wstring dir = GetInstallDir();
    CreateDirectoryW(dir.c_str(), nullptr);

    const std::wstring exePath = dir + L"\\BrightnessMini.exe";
    const std::wstring uninstPath = dir + L"\\BrightnessMiniSetup.exe";

    if (!ExtractEmbeddedExe(hInst, exePath)) {
        return false;
    }

    // Copy self into install dir so Add/Remove Programs can invoke --uninstall
    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    CopyFileW(selfPath, uninstPath.c_str(), FALSE);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CreateShortcut(GetStartMenuShortcutPath(), exePath, L"Brightness Mini - Lightweight Monitor Brightness Controller");
    CoUninitialize();

    // Register per-user Add/Remove Programs uninstall entry (zero admin required)
    HKEY hUninst = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hUninst, nullptr) == ERROR_SUCCESS) {
        WriteRegSz(hUninst, L"DisplayName", L"Brightness Mini");
        WriteRegSz(hUninst, L"DisplayVersion", L"1.0.0");
        WriteRegSz(hUninst, L"Publisher", L"Brightness Mini");
        WriteRegSz(hUninst, L"InstallLocation", dir);
        WriteRegSz(hUninst, L"DisplayIcon", exePath);
        WriteRegSz(hUninst, L"UninstallString", L"\"" + uninstPath + L"\" --uninstall");
        DWORD noMod = 1;
        RegSetValueExW(hUninst, L"NoModify", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&noMod), sizeof(noMod));
        RegSetValueExW(hUninst, L"NoRepair", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&noMod), sizeof(noMod));
        RegCloseKey(hUninst);
    }

    if (enableStartup) {
        HKEY hRun = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &hRun) == ERROR_SUCCESS) {
            WriteRegSz(hRun, L"BrightnessMini", L"\"" + exePath + L"\" --startup");
            RegCloseKey(hRun);
        }
    }

    if (launchAfter) {
        ShellExecuteW(nullptr, L"open", exePath.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    }
    return true;
}

bool PerformUninstall() {
    StopRunningApp();

    const std::wstring dir = GetInstallDir();
    DeleteFileW((dir + L"\\BrightnessMini.exe").c_str());
    DeleteFileW(GetStartMenuShortcutPath().c_str());

    RegDeleteKeyW(HKEY_CURRENT_USER, kUninstallKey);
    HKEY hRun = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &hRun) == ERROR_SUCCESS) {
        RegDeleteValueW(hRun, L"BrightnessMini");
        RegCloseKey(hRun);
    }

    // Schedule removal of setup binary & directory on reboot if currently running from install dir
    const std::wstring uninstPath = dir + L"\\BrightnessMiniSetup.exe";
    MoveFileExW(uninstPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    RemoveDirectoryW(dir.c_str());
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    const bool silent = lpCmdLine && (wcsstr(lpCmdLine, L"/S") != nullptr || wcsstr(lpCmdLine, L"--silent") != nullptr);
    const bool uninstall = lpCmdLine && (wcsstr(lpCmdLine, L"--uninstall") != nullptr || wcsstr(lpCmdLine, L"/U") != nullptr);

    if (uninstall) {
        if (!silent) {
            const int r = MessageBoxW(nullptr,
                                      L"Remove Brightness Mini from your user profile?",
                                      L"Uninstall Brightness Mini",
                                      MB_YESNO | MB_ICONQUESTION);
            if (r != IDYES) return 0;
        }
        PerformUninstall();
        if (!silent) {
            MessageBoxW(nullptr, L"Brightness Mini has been uninstalled.", L"Brightness Mini", MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }

    if (silent) {
        return PerformInstall(hInstance, true, false) ? 0 : 1;
    }

    const int res = MessageBoxW(
        nullptr,
        L"Install Brightness Mini for the current user?\n\n"
        L"Location: %LOCALAPPDATA%\\BrightnessMini\n"
        L"No administrator privileges required.\n\n"
        L"Click Yes to install and enable Run at Windows Startup.\n"
        L"Click No to install without Run at Windows Startup.\n"
        L"Click Cancel to abort.",
        L"Brightness Mini Setup",
        MB_YESNOCANCEL | MB_ICONQUESTION);

    if (res == IDCANCEL) return 0;
    const bool startup = (res == IDYES);

    if (PerformInstall(hInstance, startup, true)) {
        MessageBoxW(nullptr,
                    L"Brightness Mini has been installed and launched in the system tray.",
                    L"Brightness Mini Setup",
                    MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    MessageBoxW(nullptr,
                L"Installation failed. Please close any running instance of Brightness Mini and try again.",
                L"Brightness Mini Setup",
                MB_OK | MB_ICONERROR);
    return 1;
}
