#pragma once
#include <windows.h>
#include <shellapi.h>
#include <string>
#include "AppState.h"

// מופע יחיד, ופתיחה מחדש כמנהל.
namespace Elevation
{
    inline HANDLE& InstanceMutex() { static HANDLE handle = nullptr; return handle; }

    /// false כשכבר יש עותק פתוח.
    inline bool TakeInstance()
    {
        SECURITY_DESCRIPTOR sd;
        InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
        SetSecurityDescriptorDacl(&sd, TRUE, NULL, FALSE);
        SECURITY_ATTRIBUTES sa{ sizeof(sa), &sd, FALSE };

        InstanceMutex() = CreateMutexW(&sa, FALSE, (L"Local\\" + AppState::Name() + L"_SingleInstance_Mutex").c_str());
        const DWORD error = GetLastError();
        return error != ERROR_ALREADY_EXISTS && error != ERROR_ACCESS_DENIED;
    }

    /// מבקש אישור מנהל ופותח מחדש. חוזר רק כשהאישור לא ניתן, ואז העותק הזה ממשיך לעבוד.
    inline void RestartAsAdministrator(HWND owner = nullptr)
    {
        WriteLog(LogLevel::Info, L"Not running as admin. Asking for elevation.");
        DWORD error = ERROR_CANCELLED;
        if (!AppState::TestMode())
        {
            wchar_t path[MAX_PATH]{};
            GetModuleFileNameW(nullptr, path, MAX_PATH);

            // משחררים קודם, אחרת העותק החדש עלול לחשוב שהתוכנה כבר פתוחה ולהיסגר
            if (InstanceMutex()) { CloseHandle(InstanceMutex()); InstanceMutex() = nullptr; }

            SHELLEXECUTEINFOW sei{ sizeof(sei) };
            sei.lpVerb = L"runas";
            sei.lpFile = path;
            sei.hwnd = owner;
            sei.nShow = SW_NORMAL;
            if (ShellExecuteExW(&sei)) ExitProcess(0);
            error = GetLastError();
            TakeInstance();
        }
        WriteLog(LogLevel::Warning, L"Elevation was not granted: " + std::to_wstring(error));
    }
}
