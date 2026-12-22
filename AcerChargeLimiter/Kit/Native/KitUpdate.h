#pragma once
// בדיקת עדכון והורדה: קודם GitHub, ואם הוא חסום או נכשל, GitLab. הכללים זהים ל-UpdateFeed.cs ול-UpdateService.cs.
#include "KitCore.h"
#include <winhttp.h>
#include <algorithm>
#include <memory>

#pragma comment(lib, "winhttp.lib")

namespace Kit
{
    struct Reply { int status{}; std::wstring address, type; unsigned long long length{}; DWORD retryAfterMs{}; };
    /// בקשת רשת אחת. started נקרא לפני הגוף ויכול לעצור בזריקת Error, ו-body נקרא על כל חלק.
    using Fetch = std::function<void(std::wstring const& url, std::function<void(Reply const&)> const& started, std::function<void(const BYTE*, size_t)> const& body)>;

    inline std::wstring HostOf(std::wstring const& url, bool* secure = nullptr)
    {
        URL_COMPONENTS parts{ sizeof(parts) };
        parts.dwHostNameLength = (DWORD)-1;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.lpszHostName) return {};
        if (secure) *secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        CharLowerW(host.data());
        return host;
    }

    inline bool IsLoopback(std::wstring const& url)
    {
#ifdef _DEBUG
        auto host = HostOf(url);
        return host == L"127.0.0.1" || host == L"localhost";
#else
        (void)url; return false;
#endif
    }

    /// WinHTTP עם הפרוקסי והתעודות של Windows, ולכן עובד גם מאחורי סינון. נקרא מתהליכון רקע.
    inline void WebFetch(std::wstring const& url, std::function<void(Reply const&)> const& started, std::function<void(const BYTE*, size_t)> const& body)
    {
        struct Close { void operator()(void* h) const { WinHttpCloseHandle(h); } };
        using Handle = std::unique_ptr<void, Close>;
        auto fail = [&] {
            DWORD code = GetLastError();
            // תעודה פסולה לא תשתפר בניסיון חוזר
            throw Error(L"kit.net", HostOf(url) + L": WinHTTP " + std::to_wstring(code), code != ERROR_WINHTTP_SECURE_FAILURE);
        };
        URL_COMPONENTS parts{ sizeof(parts) };
        parts.dwHostNameLength = parts.dwUrlPathLength = (DWORD)-1;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) throw Error(L"kit.feed.link", L"bad address");
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength);

        Handle session(WinHttpOpen(L"talmidhon-kit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
        if (!session) fail();
        // רק קו שנעצר לגמרי נכשל, לא קו איטי
        WinHttpSetTimeouts(session.get(), 30000, 30000, 90000, 90000);
        Handle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
        if (!connection) fail();
        Handle request(WinHttpOpenRequest(connection.get(), L"GET", parts.lpszUrlPath, nullptr, nullptr, nullptr,
            WINHTTP_FLAG_REFRESH | (parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)));
        if (!request) fail();
        if (!WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request.get(), nullptr)) fail();

        auto header = [&](DWORD which) {
            wchar_t text[256]{}; DWORD size = sizeof(text);
            return WinHttpQueryHeaders(request.get(), which, nullptr, text, &size, nullptr) ? std::wstring(text) : std::wstring{};
        };
        Reply reply;
        reply.status = _wtoi(header(WINHTTP_QUERY_STATUS_CODE).c_str());
        reply.type = header(WINHTTP_QUERY_CONTENT_TYPE);
        reply.length = _wcstoui64(header(WINHTTP_QUERY_CONTENT_LENGTH).c_str(), nullptr, 10);
        reply.retryAfterMs = (DWORD)(std::min)(_wtoi(header(WINHTTP_QUERY_RETRY_AFTER).c_str()), 3600) * 1000;
        DWORD size = 0;
        WinHttpQueryOption(request.get(), WINHTTP_OPTION_URL, nullptr, &size);
        std::wstring address(size / sizeof(wchar_t), L'\0');
        if (!WinHttpQueryOption(request.get(), WINHTTP_OPTION_URL, address.data(), &size)) fail();
        reply.address = address.c_str();
        started(reply);

        std::vector<BYTE> buffer(128 * 1024);
        unsigned long long total = 0;
        for (DWORD read = 0;; total += read)
        {
            if (!WinHttpReadData(request.get(), buffer.data(), (DWORD)buffer.size(), &read)) fail();
            if (!read) break;
            body(buffer.data(), read);
        }
        if (reply.length && total < reply.length) throw Error(L"kit.net", host + L": connection closed early", true);
    }

    inline void EnsureUsable(Reply const& reply)
    {
        // הסינון ענה 418: הבקשה נחסמה בכוונה, וניסיון חוזר לא יעזור
        if (reply.status == 418) throw Error(L"kit.blocked", L"418", false, 418);
        if (reply.status < 200 || reply.status > 299)
        {
            int s = reply.status;
            Error error(L"kit.net", L"HTTP " + std::to_wstring(s), s == 408 || s == 429 || s == 500 || s == 502 || s == 503 || s == 504, s);
            error.retryAfterMs = reply.retryAfterMs;
            throw error;
        }
        auto type = reply.type.substr(0, reply.type.find(L';'));
        if (SameText(type, L"text/html") || SameText(type, L"application/xhtml+xml")) throw Error(L"kit.webpage");
    }

    /// תחילת הקובץ: תוכנה מתחילה ב-MZ, ודף מתחיל ב-"<", אולי אחרי BOM או רווחים.
    inline bool LooksLikeWebPage(const BYTE* data, size_t size)
    {
        size_t i = size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF ? 3 : 0;
        while (i < size && (data[i] == ' ' || data[i] == '\t' || data[i] == '\r' || data[i] == '\n')) i++;
        return i < size && data[i] == '<';
    }

    struct Release
    {
        std::wstring version, url, sha256, title, message, whatsNew, buttonText, buttonUrl;
        bool critical{ false };
    };

    /// קורא את קובץ העדכון ובוחר את הטקסטים לפי הגרסה המותקנת והשפה.
    inline Release ReadRelease(std::string_view json, Version installed, Texts const& texts)
    {
        using namespace winrt::Windows::Data::Json;
        if (json.substr(0, 3) == "\xEF\xBB\xBF") json.remove_prefix(3);
        JsonObject feed{ nullptr };
        if (!JsonObject::TryParse(Wide(json), feed)) throw Error(L"kit.feed.invalid", L"not JSON");
        auto items = [&](std::wstring_view name) {
            std::vector<JsonObject> found;
            if (feed.HasKey(name) && feed.GetNamedValue(name).ValueType() == JsonValueType::Array)
                for (auto const& item : feed.GetNamedArray(name)) if (item.ValueType() == JsonValueType::Object) found.push_back(item.GetObject());
            return found;
        };
        auto localized = [&](JsonObject const& from, std::wstring const& name) {
            auto own = JsonText(JsonChild(from, name + L"_i18n"), texts.language);
            return own.empty() ? JsonText(from, name) : own;
        };
        auto flag = [](JsonObject const& from, bool otherwise) {
            return from && from.HasKey(L"is_critical") && from.GetNamedValue(L"is_critical").ValueType() == JsonValueType::Boolean ? from.GetNamedBoolean(L"is_critical") : otherwise;
        };

        Release release;
        release.version = JsonText(feed, L"latest_version");
        if (!release.version.empty() && release.version[0] == L'v') release.version.erase(0, 1);
        release.url = JsonText(feed, L"download_url");
        release.sha256 = JsonText(feed, L"sha256");

        // גבול שלא ניתן לקרוא לא מתאים לאף אחד, כדי ששגיאת הקלדה לא תגיע לכולם
        JsonObject rule{ nullptr };
        for (auto const& candidate : items(L"rules"))
        {
            auto low = JsonText(candidate, L"min_version"), high = JsonText(candidate, L"max_version");
            auto min = ParseVersion(low), max = ParseVersion(high);
            if ((low.empty() || (min && installed >= *min)) && (high.empty() || (max && installed <= *max))) { rule = candidate; break; }
        }

        // כל מה שהתחדש מאז הגרסה המותקנת, מהחדש לישן
        std::vector<std::pair<Version, JsonObject>> newer;
        for (auto const& entry : items(L"history"))
            if (auto v = ParseVersion(JsonText(entry, L"version")); v && *v > installed && !localized(entry, L"text").empty()) newer.emplace_back(*v, entry);
        std::sort(newer.begin(), newer.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
        if (newer.size() > 5) newer.resize(5);
        std::wstring notes;
        for (auto const& [number, entry] : newer)
        {
            if (newer.size() > 1) notes += (notes.empty() ? L"" : L"\n\n") + texts.Get(L"kit.version", { { L"version", L"\u2066" + JsonText(entry, L"version") + L"\u2069" } }) + L"\n";
            notes += localized(entry, L"text");
        }
        if (notes.empty()) notes = localized(feed, L"whats_new");

        auto pick = [&](const wchar_t* name, std::wstring const& general) {
            auto text = JsonText(rule, name);
            if (text.empty()) text = general;
            constexpr std::wstring_view mark = L"{latest_version}";
            for (size_t at = 0; (at = text.find(mark, at)) != std::wstring::npos; at += release.version.size()) text.replace(at, mark.size(), release.version);
            return text;
        };
        release.title = pick(L"title", JsonText(feed, L"title"));
        release.message = pick(L"message", JsonText(feed, L"message"));
        release.whatsNew = pick(L"whats_new", notes);
        release.buttonText = pick(L"button_text", JsonText(feed, L"button_text"));
        release.buttonUrl = pick(L"button_url", JsonText(feed, L"button_url"));
        release.critical = flag(rule, flag(feed, false));
        return release;
    }

    class UpdateService
    {
    public:
        static constexpr size_t MaxFeedBytes = 64 * 1024;
        static constexpr unsigned long long MaxFileBytes = 512ull * 1024 * 1024;
        using Log = std::function<void(std::wstring const& message)>;

        explicit UpdateService(App app, Log log = {}, Fetch fetch = WebFetch) : m_app(std::move(app)), m_log(std::move(log)), m_fetch(std::move(fetch)) {}

        /// המשתמש הצטרף לגרסאות ניסיון. הוא מקבל גם אותן וגם כל גרסה רשמית, לפי החדשה מביניהן.
        bool beta{ false };
        /// במילישניות, בין ניסיון לניסיון. הבדיקות מאפסות.
        DWORD pause{ 300 };
        /// true כשאף מקור לא ענה, ולכן לא ידוע אם יש עדכון.
        bool failed{ false };
        /// הגרסה שמוצעת, עם הטקסטים בשפת המשתמש.
        std::optional<Release> offered;

        std::optional<Release> Check()
        {
            std::optional<Release> found;
            std::wstring from;
            failed = true;
            for (auto const& feed : Sources())
            {
                try { found = CheckFeed(feed); from = feed; failed = false; break; }
                catch (Error const& e) { Note(L"update check: " + HostOf(feed) + L": " + e.Describe()); }
            }
            if (beta)
            {
                auto feed = BetaSource();
                try
                {
                    auto trial = CheckFeed(feed);
                    if (trial && (!found || *ParseVersion(trial->version) > *ParseVersion(found->version))) { found = trial; from = feed; failed = false; }
                }
                // כשאין גרסת ניסיון, גם הקובץ עצמו לא קיים. תקלה אחרת לא פוגעת בבדיקה הרגילה.
                catch (Error const& e) { if (e.status != 404) Note(L"update check: beta: " + e.Describe()); }
            }
            m_source = from;
            return offered = found;
        }

        /// מוריד את הגרסה שהוצעה ומאמת אותה. המקור השני מתקבל רק אם הוא מציע בדיוק אותו קובץ.
        void Download(std::wstring const& path, std::function<void(double)> const& progress = {})
        {
            if (!offered) throw Error(L"kit.update.none");
            auto release = *offered;
            auto source = m_source;
            try { DownloadFrom(source, release, path, progress); return; }
            catch (Error const& first)
            {
                Note(L"update download: " + HostOf(source) + L": " + first.Describe());
                for (auto const& feed : Sources())
                {
                    if (feed == source) continue;
                    try
                    {
                        auto other = CheckFeed(feed);
                        if (!other || !SameText(other->sha256, release.sha256)) continue;
                        DownloadFrom(feed, *other, path, progress);
                        return;
                    }
                    catch (Error const& e) { Note(L"update download: " + HostOf(feed) + L": " + e.Describe()); }
                }
                throw;
            }
        }

        /// הקישור חייב להתאים בדיוק לקובץ של הגרסה הזאת במאגר ההפצה.
        void Validate(std::wstring const& feed, Release const& release) const
        {
            if (!ParseVersion(release.version) || !IsHash(release.sha256)) throw Error(L"kit.feed.invalid", L"version or hash");
            if (IsLoopback(feed) && IsLoopback(release.url)) return;
            auto expected = OnGitLab(feed)
                ? L"https://gitlab.com/" + m_app.repository + L"/-/raw/bin-" + release.version + L"/" + m_app.file
                : L"https://github.com/" + m_app.repository + L"/releases/download/v" + release.version + L"/" + m_app.file;
            if (release.url != expected) throw Error(L"kit.feed.link", release.url);
        }

    private:
        App m_app;
        Log m_log;
        Fetch m_fetch;
        std::wstring m_source;

        void Note(std::wstring const& message) const { if (m_log) m_log(message); }
        static bool OnGitLab(std::wstring const& feed) { return HostOf(feed) == L"gitlab.com"; }

        // בדיקה מול שרת מקומי בלבד. לא קיים בגרסה שמופצת.
        static std::wstring TestFeed()
        {
#ifdef _DEBUG
            wchar_t text[512]{};
            if (GetEnvironmentVariableW(L"KIT_TEST_FEED", text, 512) && IsLoopback(text)) return text;
#endif
            return {};
        }
        std::vector<std::wstring> Sources() const
        {
            if (auto test = TestFeed(); !test.empty()) return { test };
            return { m_app.GitHubFeed(), m_app.GitLabFeed() };
        }
        std::wstring BetaSource() const
        {
            if (auto test = TestFeed(); !test.empty()) return test.substr(0, test.rfind(L'/') + 1) + L"version.beta.json";
            return m_app.BetaFeed();
        }

        std::optional<Release> CheckFeed(std::wstring const& feed) const
        {
            for (int attempt = 0;; attempt++)
            {
                try { return CheckOnce(feed); }
                catch (Error const& e)
                {
                    if (!e.transient || attempt >= 2 || e.retryAfterMs > 60000) throw;
                    Sleep(e.retryAfterMs ? e.retryAfterMs : pause * (attempt + 1));
                }
            }
        }

        std::optional<Release> CheckOnce(std::wstring const& feed) const
        {
            std::string text;
            m_fetch(feed, [&](Reply const& reply) {
                EnsureUsable(reply);
                if (reply.address != feed) throw Error(L"kit.feed.redirect", HostOf(reply.address));
            }, [&](const BYTE* data, size_t size) {
                if (text.size() + size > MaxFeedBytes) throw Error(L"kit.feed.large");
                text.append(reinterpret_cast<const char*>(data), size);
            });
            auto installed = ParseVersion(m_app.version).value_or(Version{});
            auto release = ReadRelease(text, installed, Texts::Current());
            // גרסה שאינה חדשה יותר פשוט לא מוצעת. רק גרסה חדשה צריכה לעבור אימות.
            if (auto v = ParseVersion(release.version); v && *v <= installed) return {};
            Validate(feed, release);
            return release;
        }

        void DownloadFrom(std::wstring const& feed, Release const& release, std::wstring const& path, std::function<void(double)> const& progress) const
        {
            Validate(feed, release);
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) throw Error(L"kit.file.write", L"Windows " + std::to_wstring(GetLastError()));
            try
            {
                Sha256 hash;
                unsigned long long total = 0, written = 0;
                m_fetch(release.url, [&](Reply const& reply) {
                    EnsureUsable(reply);
                    bool secure = false;
                    auto host = HostOf(reply.address, &secure);
                    constexpr std::wstring_view assets = L".githubusercontent.com";
                    bool approved = OnGitLab(feed) ? host == L"gitlab.com"
                        : host == L"github.com" || (host.size() > assets.size() && host.compare(host.size() - assets.size(), assets.size(), assets) == 0);
                    if (!(secure && approved) && !(IsLoopback(feed) && IsLoopback(reply.address))) throw Error(L"kit.file.redirect", host);
                    total = reply.length;
                }, [&](const BYTE* data, size_t size) {
                    if (!written && LooksLikeWebPage(data, size)) throw Error(L"kit.webpage");
                    if ((written += size) > MaxFileBytes) throw Error(L"kit.file.large");
                    DWORD done = 0;
                    if (!WriteFile(file, data, (DWORD)size, &done, nullptr) || done != size) throw Error(L"kit.file.write", L"Windows " + std::to_wstring(GetLastError()));
                    hash.Add(data, size);
                    if (total && progress) progress((std::min)(1.0, (double)written / total));
                });
                if (!SameText(hash.Finish(), release.sha256)) throw Error(L"kit.file.hash");
                CloseHandle(file);
            }
            catch (...)
            {
                // קובץ חלקי או שגוי נמחק
                CloseHandle(file);
                DeleteFileW(path.c_str());
                throw;
            }
        }
    };

    /// האם להתקין לבד עכשיו. רק כשהמשתמש הפעיל את המתג, אין פעולה באמצע, והחלון לא בשימוש.
    /// lastTried: הגרסה שכבר נוסתה לבד. כל גרסה מנוסה פעם אחת, כדי שעדכון שנכשל לא יחזור על עצמו בלי סוף.
    inline bool ShouldInstall(bool enabled, std::wstring const& version, std::wstring const& lastTried, bool working, bool windowInUse)
    {
        return enabled && !version.empty() && version != lastTried && !working && !windowInUse;
    }
}
