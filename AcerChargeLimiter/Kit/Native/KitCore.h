#pragma once
// הערכה המשותפת לתוכנות C++. אותם כללים כמו ב-src/Core, ב-C++17 ובלי ספריות מעבר ל-Windows.
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

#pragma comment(lib, "bcrypt.lib")

namespace Kit
{
    /// מי התוכנה: שם קבוע, מאגר ההפצה, שם הקובץ להורדה והגרסה שרצה. השלושה הראשונים נוצרים מ-kit.json.
    struct App
    {
        std::wstring name, repository, file, version;
        std::wstring GitHubFeed() const { return L"https://raw.githubusercontent.com/" + repository + L"/main/version.json"; }
        /// גרסאות ניסיון, רק למי שהצטרף. גרסה ותיקה לא מכירה את הקובץ הזה.
        std::wstring BetaFeed() const { return L"https://raw.githubusercontent.com/" + repository + L"/main/version.beta.json"; }
        std::wstring GitLabFeed() const { return L"https://gitlab.com/" + repository + L"/-/raw/main/version.gitlab.json"; }
    };

    /// תקלה עם מפתח לקובצי השפה. detail נכתב ליומן בלבד.
    struct Error : std::runtime_error
    {
        std::wstring key, detail;
        bool transient{ false };
        int status{ 0 };
        DWORD retryAfterMs{ 0 };
        explicit Error(std::wstring k, std::wstring d = {}, bool again = false, int code = 0)
            : std::runtime_error("kit"), key(std::move(k)), detail(std::move(d)), transient(again), status(code) {}
        std::wstring Describe() const { return detail.empty() ? key : key + L" (" + detail + L")"; }
    };

    inline std::wstring Wide(std::string_view text)
    {
        if (text.empty()) return {};
        int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
        std::wstring out(size, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size);
        return out;
    }

    inline std::string Utf8(std::wstring_view text)
    {
        if (text.empty()) return {};
        int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        std::string out(size, '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size, nullptr, nullptr);
        return out;
    }

    inline bool SameText(std::wstring_view a, std::wstring_view b)
    {
        return a.size() == b.size() && CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_EQUAL;
    }

    /// תמיד ארבעה מספרים, כך ש-1.0.1 ו-1.0.1.0 שוות, ו-1.0.1.2 חדשה משתיהן. ריק כשהטקסט אינו גרסה.
    using Version = std::array<unsigned, 4>;
    inline std::optional<Version> ParseVersion(std::wstring_view text)
    {
        if (!text.empty() && text.front() == L'v') text.remove_prefix(1);
        Version v{};
        size_t part = 0, digits = 0;
        for (wchar_t c : text)
        {
            if (c == L'.') { if (!digits || ++part > 3) return {}; digits = 0; }
            else if (c >= L'0' && c <= L'9' && ++digits <= 9) v[part] = v[part] * 10 + (c - L'0');
            else return {};
        }
        if (!digits || part < 1) return {};
        return v;
    }

    inline bool IsHash(std::wstring_view text)
    {
        if (text.size() != 64) return false;
        for (wchar_t c : text) if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) return false;
        return true;
    }

    class Sha256
    {
    public:
        Sha256()
        {
            if (BCryptOpenAlgorithmProvider(&m_algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) throw Error(L"kit.file.hash", L"SHA-256 is unavailable");
            if (BCryptCreateHash(m_algorithm, &m_hash, nullptr, 0, nullptr, 0, 0) < 0) { BCryptCloseAlgorithmProvider(m_algorithm, 0); throw Error(L"kit.file.hash", L"SHA-256 is unavailable"); }
        }
        ~Sha256() { BCryptDestroyHash(m_hash); BCryptCloseAlgorithmProvider(m_algorithm, 0); }
        Sha256(Sha256 const&) = delete;
        Sha256& operator=(Sha256 const&) = delete;

        void Add(const BYTE* data, size_t size)
        {
            if (BCryptHashData(m_hash, const_cast<PUCHAR>(data), (ULONG)size, 0) < 0) throw Error(L"kit.file.hash", L"SHA-256 failed");
        }
        std::wstring Finish()
        {
            BYTE result[32];
            if (BCryptFinishHash(m_hash, result, sizeof(result), 0) < 0) throw Error(L"kit.file.hash", L"SHA-256 failed");
            std::wstring text;
            for (BYTE b : result) { text += L"0123456789ABCDEF"[b >> 4]; text += L"0123456789ABCDEF"[b & 15]; }
            return text;
        }
    private:
        BCRYPT_ALG_HANDLE m_algorithm{};
        BCRYPT_HASH_HANDLE m_hash{};
    };

    /// טקסט מ-JSON. ריק כשהשדה חסר, null או מסוג אחר.
    inline std::wstring JsonText(winrt::Windows::Data::Json::JsonObject const& from, std::wstring_view name)
    {
        using namespace winrt::Windows::Data::Json;
        if (!from || !from.HasKey(name)) return {};
        auto value = from.GetNamedValue(name);
        return value.ValueType() == JsonValueType::String ? std::wstring(value.GetString()) : std::wstring{};
    }

    inline winrt::Windows::Data::Json::JsonObject JsonChild(winrt::Windows::Data::Json::JsonObject const& from, std::wstring_view name)
    {
        using namespace winrt::Windows::Data::Json;
        if (!from || !from.HasKey(name)) return nullptr;
        auto value = from.GetNamedValue(name);
        return value.ValueType() == JsonValueType::Object ? value.GetObject() : nullptr;
    }

    /// הטקסטים של התוכנה. קובץ JSON לכל שפה, ומשתנים בסוגריים מסולסלים: "גרסה {version}".
    /// טקסט שחסר בתרגום מוצג בעברית. לשפה שאין לה קובץ מוצגת אנגלית אם יש, ואם לא, עברית.
    class Texts
    {
    public:
        using Values = std::vector<std::pair<std::wstring, std::wstring>>;
        using Map = std::map<std::wstring, std::wstring, std::less<>>;

        static Texts& Current() { static Texts texts; return texts; }
        std::wstring language{ L"he" };
        bool RightToLeft() const { return language == L"he" || language == L"yi" || language == L"ar"; }

        static void Merge(Map& into, std::string_view json)
        {
            if (json.substr(0, 3) == "\xEF\xBB\xBF") json.remove_prefix(3);
            if (json.empty()) return;
            for (auto const& entry : winrt::Windows::Data::Json::JsonObject::Parse(Wide(json)))
                if (entry.Value().ValueType() == winrt::Windows::Data::Json::JsonValueType::String)
                    into[std::wstring(entry.Key())] = std::wstring(entry.Value().GetString());
        }

        /// הקבצים מוטמעים כ-RCDATA בשמות KIT_HE, APP_HE, KIT_EN, APP_EN. התוכנה קובעת אילו שפות יש לה.
        /// chosen: קוד השפה, או ריק כדי ללכת לפי Windows.
        static void Use(std::wstring chosen = {})
        {
            if (chosen.empty())
            {
                wchar_t name[16]{};
                if (GetLocaleInfoW(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), LOCALE_SISO639LANGNAME, name, 16)) chosen = name;
            }
            auto& texts = Current();
            auto exists = [](std::wstring const& code) { return !Resource(L"APP_" + code).empty(); };
            texts.language = exists(chosen) ? chosen : exists(L"en") ? L"en" : L"he";
            texts.own.clear(); texts.hebrew.clear();
            // תוכנה יכולה לנסח אחרת טקסט של הערכה
            for (auto owner : { L"KIT_", L"APP_" })
            {
                Merge(texts.hebrew, Resource(owner + std::wstring(L"he")));
                Merge(texts.own, Resource(owner + texts.language));
            }
        }

        /// מפתח שלא קיים בשום שפה מוחזר כמו שהוא, כדי שהתקלה תיראה ולא תפיל את התוכנה.
        std::wstring Get(std::wstring_view key, Values const& values = {}) const
        {
            auto found = own.find(key);
            if (found == own.end() || found->second.empty()) { found = hebrew.find(key); if (found == hebrew.end()) return std::wstring(key); }
            std::wstring const& text = found->second;
            std::wstring out;
            for (size_t i = 0; i < text.size();)
            {
                size_t end = text[i] == L'{' ? text.find(L'}', i) : std::wstring::npos;
                bool filled = false;
                if (end != std::wstring::npos)
                    for (auto const& [name, value] : values)
                        if (text.compare(i + 1, end - i - 1, name) == 0) { out += value; i = end + 1; filled = true; break; }
                if (!filled) out += text[i++];
            }
            return out;
        }
        Map own, hebrew;

    private:
        static std::string_view Resource(std::wstring name)
        {
            CharUpperW(name.data());
            HRSRC found = FindResourceW(nullptr, name.c_str(), MAKEINTRESOURCEW(10) /* RCDATA */);
            if (!found) return {};
            HGLOBAL loaded = LoadResource(nullptr, found);
            return loaded ? std::string_view(static_cast<const char*>(LockResource(loaded)), SizeofResource(nullptr, found)) : std::string_view{};
        }
    };

    inline std::wstring Say(std::wstring_view key, Texts::Values const& values = {}) { return Texts::Current().Get(key, values); }

    inline bool IsAdministrator()
    {
        BOOL member = FALSE;
        BYTE sid[SECURITY_MAX_SID_SIZE];
        DWORD size = sizeof(sid);
        return CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &size) && CheckTokenMembership(nullptr, sid, &member) && member;
    }
}
