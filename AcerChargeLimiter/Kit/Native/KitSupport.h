#pragma once
// יומן, מצב דיבוג ודיווח על תקלה. הכללים זהים ל-LogFile.cs ול-Support.cs.
#include "KitCore.h"
#include <cwctype>
#include <ctime>
#include <atomic>
#include <mutex>

namespace Kit
{
    inline const wchar_t* const ReportEmail = L"talmidhon@gmail.com";

    inline std::wstring ReplaceName(std::wstring text, std::wstring const& name, std::wstring const& mark)
    {
        // שם של אות או שתיים מופיע גם בתוך מילים רגילות
        if (name.size() < 3) return text;
        auto word = [](wchar_t c) { return c == L'_' || IsCharAlphaNumericW(c); };
        for (size_t i = 0; i + name.size() <= text.size();)
        {
            size_t end = i + name.size();
            if (SameText(std::wstring_view(text).substr(i, name.size()), name) && (i == 0 || !word(text[i - 1])) && (end == text.size() || !word(text[end])))
            {
                text.replace(i, name.size(), mark);
                i += mark.size();
            }
            else i++;
        }
        return text;
    }

    /// מוחק את שם המשתמש, שם המחשב וכתובות מייל.
    inline std::wstring Scrub(std::wstring text)
    {
        for (size_t i = 0; i + 7 <= text.size(); i++)
        {
            if ((text[i] != L'\\' && text[i] != L'/') || !SameText(std::wstring_view(text).substr(i + 1, 5), L"Users") || (text[i + 6] != L'\\' && text[i + 6] != L'/')) continue;
            size_t start = i + 7, end = text.find_first_of(L"\\/\r\n\"'|:", start);
            if (end == std::wstring::npos) end = text.size();
            if (end > start) text.replace(start, end - start, L"<user>");
        }
        auto local = [](wchar_t c) { return IsCharAlphaNumericW(c) || c == L'_' || c == L'.' || c == L'+' || c == L'-'; };
        for (size_t at = 0; (at = text.find(L'@', at)) != std::wstring::npos;)
        {
            size_t start = at, end = at + 1;
            while (start > 0 && local(text[start - 1])) start--;
            while (end < text.size() && local(text[end]) && text[end] != L'+') end++;
            while (end > at + 1 && (text[end - 1] == L'.' || text[end - 1] == L'-')) end--;
            if (start == at || text.substr(at, end - at).find(L'.') == std::wstring::npos) { at++; continue; }
            text.replace(start, end - start, L"<email>");
            at = start + 7;
        }
        wchar_t name[256]{};
        DWORD size = 256;
        if (GetUserNameW(name, &size)) text = ReplaceName(std::move(text), name, L"<user>");
        size = 256;
        if (GetComputerNameW(name, &size)) text = ReplaceName(std::move(text), name, L"<computer>");
        return text;
    }

    inline std::string ReadAll(std::wstring const& path)
    {
        std::string text;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return text;
        char buffer[16384];
        DWORD read = 0;
        while (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read) text.append(buffer, read);
        CloseHandle(file);
        return text;
    }

    inline bool WriteAll(std::wstring const& path, std::string const& text, bool append)
    {
        HANDLE file = CreateFileW(path.c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, append ? OPEN_ALWAYS : CREATE_ALWAYS, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD done = 0;
        bool ok = WriteFile(file, text.data(), (DWORD)text.size(), &done, nullptr) && done == text.size();
        CloseHandle(file);
        return ok;
    }

    /// יומן אחד לתוכנה. המשתמש עשוי לשלוח אותו, ולכן שמות ופרטים אישיים נמחקים לפני הכתיבה.
    class LogFile
    {
    public:
        static constexpr long long MaxBytes = 512 * 1024;
        LogFile(std::wstring path, App app, std::wstring root = {}) : path(std::move(path)), m_app(std::move(app)), m_root(std::move(root))
        {
            while (!m_root.empty() && m_root.back() == L'\\') m_root.pop_back();
        }
        const std::wstring path;
        std::wstring PreviousPath() const { return path + L".previous"; }
        /// מצב דיבוג: נרשמות גם השורות של Detail.
        std::atomic<bool> detailed{ false };

        void Detail(std::wstring const& message) { if (detailed) Write(message); }
        void Write(std::wstring message)
        {
            if (message.size() > 2000) message.resize(2000);
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t time[32];
            swprintf_s(time, L"[%04u-%02u-%02u %02u:%02u:%02u] ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            std::lock_guard lock(m_gate);
            WIN32_FILE_ATTRIBUTE_DATA info{};
            if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) && (((long long)info.nFileSizeHigh << 32) | info.nFileSizeLow) > MaxBytes)
                MoveFileExW(path.c_str(), PreviousPath().c_str(), MOVEFILE_REPLACE_EXISTING);
            auto line = Clean((m_introduced ? L"" : Intro()) + time + message + L"\n");
            if (WriteAll(path, Utf8(line), true)) m_introduced = true;
        }

        std::wstring Clean(std::wstring text) const
        {
            if (m_root.size() > 3)
                for (size_t i = 0; i + m_root.size() <= text.size(); i++)
                    if (SameText(std::wstring_view(text).substr(i, m_root.size()), m_root)) text.replace(i, m_root.size(), L"<app>");
            return Scrub(std::move(text));
        }

    private:
        App m_app;
        std::wstring m_root;
        std::mutex m_gate;
        bool m_introduced{ false };

        std::wstring Intro() const
        {
            OSVERSIONINFOW os{ sizeof(os) };
            using Get = LONG(WINAPI*)(OSVERSIONINFOW*);
            if (auto get = reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) get(&os);
            // הנתיב עצמו אישי, אבל חשוב לדעת אם זה התקן נייד, כונן רשת או המחשב
            static const wchar_t* const kinds[] = { L"Unknown", L"NoRoot", L"Removable", L"Fixed", L"Network", L"CDRom", L"Ram" };
            UINT kind = m_root.size() > 2 && m_root[1] == L':' ? GetDriveTypeW(m_root.substr(0, 3).c_str()) : 0;
            return L"--- " + m_app.name + L" " + m_app.version + L" | Windows " + std::to_wstring(os.dwMajorVersion) + L"." + std::to_wstring(os.dwMinorVersion)
                + L"." + std::to_wstring(os.dwBuildNumber) + L" | " + kinds[kind < 7 ? kind : 0] + L"\n";
        }
    };

    /// מצב דיבוג: המשתמש מפעיל, והוא נכבה לבד אחרי שבוע. הזמנים בשניות (time_t).
    namespace DebugMode
    {
        constexpr long long Length = 7 * 24 * 60 * 60;
        inline long long Until(long long now) { return now + Length; }
        /// תאריך רחוק משבוע פירושו שהשעון במחשב השתנה, ואז המצב כבוי ולא נשאר דלוק לתמיד.
        inline bool IsOn(long long until, long long now) { return until > now && until <= now + Length; }
    }

    /// דיווח על תקלה: מכין קובץ אחד מהיומן, והמשתמש שולח אותו בעצמו. התוכנה לא שולחת כלום.
    inline std::wstring CreateReport(std::wstring const& folder, App const& app, LogFile const& log, Texts::Values const& facts)
    {
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t time[32];
        swprintf_s(time, L"%04u-%02u-%02u %02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
        std::wstring text = app.name + L" " + app.version + L"\n" + time + L"\n";
        for (auto const& [name, value] : facts) text += name + L": " + (value.empty() ? L"-" : value) + L"\n";
        for (auto const& file : { log.PreviousPath(), log.path })
            if (auto content = ReadAll(file); !content.empty()) text += L"\n===== " + file.substr(file.rfind(L'\\') + 1) + L"\n" + Wide(content);
        auto path = folder + L"\\" + app.name + L"-report.txt";
        // עם BOM, כדי שגם פנקס רשימות ישן יציג עברית
        if (!WriteAll(path, "\xEF\xBB\xBF" + Utf8(log.Clean(text)), false)) throw Error(L"kit.report.failed", L"Windows " + std::to_wstring(GetLastError()));
        return path;
    }
}
