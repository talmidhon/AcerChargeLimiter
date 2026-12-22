#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include "Kit/KitIdentity.h"
#include "Kit/Native/KitSupport.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "version.lib")

// מי התוכנה, איפה היא שומרת, ההגדרות והיומן.
namespace AppState
{
    // עותק בדיקה לצד התוכנה המותקנת: בלי מנהל, בלי מגע בסוללה ובהגדרות האמיתיות. לא קיים בגרסה שמופצת.
    inline bool TestMode()
    {
#ifdef _DEBUG
        static const bool on = GetEnvironmentVariableW(L"KIT_TEST", nullptr, 0) != 0;
        return on;
#else
        return false;
#endif
    }

    inline std::wstring TestLanguage()
    {
        wchar_t code[8]{};
        if (TestMode()) GetEnvironmentVariableW(L"KIT_TEST_LANG", code, 8);
        return code;
    }

    inline bool TestDark() { return TestMode() && GetEnvironmentVariableW(L"KIT_TEST_DARK", nullptr, 0) != 0; }

    // KIT_TEST_NO_ADMIN: עותק בדיקה שבו המשתמש לא נתן אישור מנהל
    inline bool IsAdministrator() { return TestMode() ? GetEnvironmentVariableW(L"KIT_TEST_NO_ADMIN", nullptr, 0) == 0 : Kit::IsAdministrator(); }

    inline std::wstring const& Version()
    {
        static const std::wstring version = [] {
            wchar_t path[MAX_PATH]{}, * text = nullptr;
            UINT length = 0;
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::vector<BYTE> data(GetFileVersionInfoSizeW(path, nullptr));
            if (!data.empty() && GetFileVersionInfoW(path, 0, (DWORD)data.size(), data.data())
                && VerQueryValueW(data.data(), L"\\StringFileInfo\\040904b0\\ProductVersion", reinterpret_cast<void**>(&text), &length) && length)
                return std::wstring(text);
            return std::wstring(L"0.0.0");
        }();
        return version;
    }

    inline Kit::App const& Identity()
    {
        static const Kit::App app = [] {
            auto identity = Kit::Identity(Version());
            if (TestMode()) identity.name += L"_Test";
            return identity;
        }();
        return app;
    }

    inline std::wstring const& Name() { return Identity().name; }
    inline std::wstring WindowMark() { return Name() + L"_Instance"; }

    inline std::wstring const& Folder()
    {
        static const std::wstring folder = [] {
            wchar_t data[MAX_PATH]{};
            SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, data);
            auto path = std::wstring(data) + L"\\" + Name();
            CreateDirectoryW(path.c_str(), nullptr);
            return path;
        }();
        return folder;
    }

    // הגדרות: AutoUpdate, Beta, DebugUntil, AutoTried, DismissedReportPrompt
    inline std::wstring SettingsKey() { return L"Software\\" + Name(); }

    inline long long Number(const wchar_t* name)
    {
        // ערך ישן נשמר כ-32 סיביות וערך חדש כ-64
        long long value = 0;
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, SettingsKey().c_str(), name, RRF_RT_REG_DWORD | RRF_RT_REG_QWORD, nullptr, &value, &size) == ERROR_SUCCESS ? value : 0;
    }

    inline void SetNumber(const wchar_t* name, long long value)
    {
        RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey().c_str(), name, REG_QWORD, &value, sizeof(value));
    }

    inline std::wstring Text(const wchar_t* name)
    {
        wchar_t value[64]{};
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, SettingsKey().c_str(), name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS ? value : L"";
    }

    inline void SetText(const wchar_t* name, std::wstring const& value)
    {
        RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey().c_str(), name, REG_SZ, value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    }

    inline Kit::LogFile& Log()
    {
        static Kit::LogFile log(Folder() + L"\\app.log", Identity(), [] {
            wchar_t path[MAX_PATH]{};
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::wstring folder(path);
            return folder.substr(0, folder.rfind(L'\\'));
        }());
        return log;
    }

    inline bool DebugOn() { return Kit::DebugMode::IsOn(Number(L"DebugUntil"), time(nullptr)); }
}

enum class LogLevel { Info, Warning, Error };

inline void WriteLog(LogLevel level, std::wstring const& message)
{
    AppState::Log().Write((level == LogLevel::Info ? L"[INFO] " : level == LogLevel::Warning ? L"[WARN] " : L"[ERR ] ") + message);
}
