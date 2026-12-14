#include "Elevate.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <stdlib.h>

#pragma comment (lib, "ole32.lib")
#pragma comment (lib, "shell32.lib")

long runWithUac (const std::wstring& exe, const std::wstring& plan, unsigned long* error)
{
    // ShellExecute is called from the install thread, and the shell needs COM there to show the UAC prompt.
    const HRESULT com = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    struct Uninit { HRESULT r; ~Uninit() { if (SUCCEEDED (r)) CoUninitialize(); } } uninit { com };

    const std::wstring parameters = L"--apply \"" + plan + L"\"";

    SHELLEXECUTEINFOW info {};
    info.cbSize = sizeof (info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_HIDE;

    if (! ShellExecuteExW (&info) || info.hProcess == nullptr)
    {
        if (error != nullptr) *error = GetLastError();
        return -1;
    }

    WaitForSingleObject (info.hProcess, INFINITE);
    DWORD code = 0;
    const bool read = GetExitCodeProcess (info.hProcess, &code) != 0;
    CloseHandle (info.hProcess);
    return read ? (long) code : -1;
}

std::wstring planFromCommandLine()
{
    // (__wargv is null in a program that starts through WinMain, so ask Windows for the arguments.)
    int count = 0;
    LPWSTR* args = CommandLineToArgvW (GetCommandLineW(), &count);
    if (args == nullptr) return {};

    std::wstring plan;
    if (count == 3 && std::wstring (args[1]) == L"--apply") plan = args[2];
    LocalFree (args);
    return plan;
}
#endif
