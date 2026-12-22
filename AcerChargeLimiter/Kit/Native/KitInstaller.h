#pragma once
// עדכון לתוכנה עם מתקין (Inno Setup). הכללים זהים ל-InstallerUpdate.cs.
#include "KitCore.h"
#include <shellapi.h>
#include <sddl.h>
#include <filesystem>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")

namespace Kit::InstallerUpdate
{
    inline const wchar_t* const Arguments = L"/SILENT /NORESTART /CLOSEAPPLICATIONS /relaunch=1";
    /// רק מנהלים ו-SYSTEM, בלי הרשאות שעוברות מהתיקייה שמעל.
    inline const wchar_t* const ProtectedFolder = L"D:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)";

    inline std::filesystem::path SharedRoot(App const& app)
    {
        wchar_t data[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"ProgramData", data, MAX_PATH)) throw Error(L"kit.file.write", L"ProgramData");
        return std::filesystem::path(data) / app.name;
    }

    inline void CreateProtected(std::filesystem::path const& path)
    {
        SECURITY_ATTRIBUTES security{ sizeof(security) };
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(ProtectedFolder, SDDL_REVISION_1, &security.lpSecurityDescriptor, nullptr))
            throw Error(L"kit.file.write", L"Windows " + std::to_wstring(GetLastError()));
        BOOL ok = CreateDirectoryW(path.c_str(), &security);
        DWORD code = GetLastError();
        LocalFree(security.lpSecurityDescriptor);
        // תיקייה שכבר קיימת אינה שלנו, ולכן גם היא כישלון
        if (!ok) throw Error(L"kit.file.write", L"Windows " + std::to_wstring(code));
    }

    /// תיקייה חדשה להורדה. כשהתוכנה רצה כמנהל רק מנהלים יכולים לכתוב בה,
    /// כדי שתוכנה אחרת לא תחליף את הקובץ לפני שהוא רץ כמנהל.
    inline std::filesystem::path CreateDownloadFolder(App const& app)
    {
        GUID id{};
        wchar_t text[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, text, 40)) throw Error(L"kit.file.write", L"GUID");
        std::wstring name = L"update-" + std::wstring(text + 1, 36);
        if (IsAdministrator())
        {
            auto root = SharedRoot(app);
            CreateDirectoryW(root.c_str(), nullptr);
            CreateProtected(root / name);
            return root / name;
        }
        wchar_t temp[MAX_PATH + 1]{};
        GetTempPathW(MAX_PATH, temp);
        auto path = std::filesystem::path(temp) / (app.name + L"-" + name);
        if (!CreateDirectoryW(path.c_str(), nullptr)) throw Error(L"kit.file.write", L"Windows " + std::to_wstring(GetLastError()));
        return path;
    }

    /// מאמת שוב ומפעיל. הקובץ מוחזק פתוח עד שהמתקין עלה, ולכן מה שרץ הוא מה שאומת.
    /// אחרי הקריאה התוכנה נסגרת, והמתקין פותח אותה מחדש.
    inline void Launch(std::wstring const& path, std::wstring const& sha256, std::wstring const& more = {})
    {
        HANDLE held = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (held == INVALID_HANDLE_VALUE) throw Error(L"kit.file.hash", L"Windows " + std::to_wstring(GetLastError()));
        try
        {
            Sha256 hash;
            std::vector<BYTE> buffer(128 * 1024);
            DWORD read = 0;
            for (;;)
            {
                if (!ReadFile(held, buffer.data(), (DWORD)buffer.size(), &read, nullptr)) throw Error(L"kit.file.hash", L"Windows " + std::to_wstring(GetLastError()));
                if (!read) break;
                hash.Add(buffer.data(), read);
            }
            if (!SameText(hash.Finish(), sha256)) throw Error(L"kit.file.hash");
            auto arguments = Arguments + (more.empty() ? L"" : L" " + more);
            SHELLEXECUTEINFOW run{ sizeof(run) };
            run.fMask = SEE_MASK_NOASYNC;
            run.lpFile = path.c_str();
            run.lpParameters = arguments.c_str();
            run.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&run)) throw Error(L"kit.start.installer", L"Windows " + std::to_wstring(GetLastError()));
            CloseHandle(held);
        }
        catch (...) { CloseHandle(held); throw; }
    }

    /// מוחק הורדות של עדכונים קודמים. קובץ שעדיין בשימוש נשאר לפעם הבאה.
    inline void Clean(App const& app)
    {
        namespace fs = std::filesystem;
        wchar_t temp[MAX_PATH + 1]{};
        GetTempPathW(MAX_PATH, temp);
        std::pair<fs::path, std::wstring> places[] = { { SharedRoot(app), L"update-" }, { temp, app.name + L"-update-" } };
        for (auto const& [root, prefix] : places)
        {
            std::error_code ignored;
            for (fs::directory_iterator it(root, ignored), end; !ignored && it != end; it.increment(ignored))
            {
                auto attributes = GetFileAttributesW(it->path().c_str());
                if (it->path().filename().wstring().rfind(prefix, 0) != 0 || attributes == INVALID_FILE_ATTRIBUTES
                    || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                std::error_code inUse;
                fs::remove_all(it->path(), inUse);
            }
        }
    }
}
