#pragma once
// המסך המשותף לתוכנות C++ (WinUI 3). אותו מבנה ואותם צבעים כמו ב-C#, כי שניהם נוצרים מ-src/Design.
// התוכנה ממלאת רק את האמצע, והפעולות שלה מגיעות דרך ShellHost.
#include "../Native/KitInstaller.h"
#include "../Native/KitSupport.h"
#include "../Native/KitUpdate.h"
#include "KitScreen.h"
#include <chrono>
#include <memory>
#include <shlobj.h>
#include <microsoft.ui.xaml.window.h>
#include <wil/cppwinrt_helpers.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Media.Animation.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.System.h>

namespace Kit
{
    /// הבחירות של המשתמש בתפריט. כל תוכנה שומרת אותן בהגדרות שלה.
    struct MenuChoices { bool autoUpdate{ false }, beta{ false }; long long debugUntil{ 0 }; std::wstring autoTried; };

    /// מה שהמסך המשותף צריך לדעת על התוכנה.
    struct ShellHost
    {
        App app;
        LogFile* log{ nullptr };
        /// לשם נכתב קובץ הדיווח.
        std::wstring folder;
        std::wstring title, subtitle;
        std::function<MenuChoices()> choices;
        std::function<void(MenuChoices const&)> save;
        /// רק בצורה הרחבה: האם המשתמש הקטין את החלון בפעם הקודמת, ושמירה של זה. בלעדיהם החלון נפתח תמיד מוגדל.
        std::function<bool()> windowed;
        std::function<void(bool)> keepWindowed;
        /// רענון מהתפריט או F5. בדיקת העדכון נעשית כאן.
        std::function<void()> refresh;
        /// רק בצורה הרחבה: מעבר למסך ההגדרות, בשביל Ctrl+, . בלעדיו הקיצור לא קיים.
        std::function<void()> openSettings;
        /// שורות על מצב התוכנה לקובץ הדיווח.
        std::function<Texts::Values()> facts;
        /// תוספת לפקודה של המתקין.
        std::function<std::wstring()> installArguments;
        /// רגע לפני שהתוכנה נסגרת בשביל עדכון.
        std::function<void()> leaving;
    };

    class Shell : public std::enable_shared_from_this<Shell>
    {
        using Object = winrt::Windows::Foundation::IInspectable;
        using Queue = winrt::Microsoft::UI::Dispatching::DispatcherQueue;

    public:
        /// פעם אחת, לפני שנוצר החלון: מכאן והלאה הסגנונות המשותפים זמינים גם ב-XAML של התוכנה.
        static void UseLook()
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            auto look = xaml::Markup::XamlReader::Load(Wide(Screen::Look)).as<xaml::ResourceDictionary>();
            xaml::Application::Current().Resources().MergedDictionaries().Append(look);
        }

        /// לוקח את תוכן החלון, ומציג אותו בתוך המסך המשותף.
        static std::shared_ptr<Shell> Attach(winrt::Microsoft::UI::Xaml::Window const& window, ShellHost host, int width = Screen::Width, int height = Screen::Height)
        {
            auto shell = std::shared_ptr<Shell>(new Shell(window, std::move(host)));
            shell->Build(width, height);
            return shell;
        }

        /// הצורה הרחבה: המסך יושב בתוך תפריט הצד של התוכנה, ומה שבשלוש הנקודות עובר למסך ההגדרות.
        static std::shared_ptr<Shell> Attach(winrt::Microsoft::UI::Xaml::Window const& window, winrt::Microsoft::UI::Xaml::Controls::NavigationView const& menu, ShellHost host)
        {
            auto shell = std::shared_ptr<Shell>(new Shell(window, std::move(host)));
            shell->m_menu = menu;
            shell->Build(Screen::WideWidth, Screen::WideHeight);
            return shell;
        }

        /// רק בצורה הרחבה. action: הפעולה הראשית של הדף, ליד הכותרת.
        /// דף רגיל ממלא את החלון וגולל בעצמו. דף ההגדרות גולל כולו, ומתחתיו מופיעות ההגדרות המשותפות ושורת הגרסה.
        void ShowPage(std::wstring const& title, winrt::Microsoft::UI::Xaml::UIElement const& body, winrt::Microsoft::UI::Xaml::UIElement const& action = nullptr, bool settings = false)
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            auto show = settings ? xaml::Visibility::Visible : xaml::Visibility::Collapsed;
            auto fill = xaml::GridLengthHelper::FromValueAndType(1, xaml::GridUnitType::Star);
            auto fit = xaml::GridLengthHelper::Auto();
            Find<controls::TextBlock>(L"TitleText").Text(title);
            Find<controls::ContentPresenter>(L"HeaderEndHost").Content(action);
            Find<controls::Grid>(L"EndPart").Visibility(show);
            Find<controls::StackPanel>(L"SoftwarePart").Visibility(show);
            Find<controls::RowDefinition>(L"BodyRow").Height(settings ? fit : fill);
            Find<controls::RowDefinition>(L"EndRow").Height(settings ? fill : fit);
            m_view.VerticalScrollMode(settings ? controls::ScrollMode::Auto : controls::ScrollMode::Disabled);
            m_view.VerticalScrollBarVisibility(settings ? controls::ScrollBarVisibility::Auto : controls::ScrollBarVisibility::Disabled);
            if (settings) ShowChoices();
            Find<controls::ContentPresenter>(L"BodyHost").Content(body);
            m_view.ChangeView(nullptr, 0.0, nullptr, true);
        }

        /// רק בצורה הרחבה. קיצורי המקשים של התוכנה (מקשים, תיאור), לרשימה ש-F1 מציג. הקיצורים של המסך המשותף נוספים לבד.
        std::vector<std::pair<std::wstring, std::wstring>> shortcuts;
        /// כשהתוכנה קולטת הקלדה, למשל בתרגיל: F1, F5 ו-Ctrl+, לא עושים כלום.
        bool shortcutsOff{ false };

        /// חלונית של התוכנה. נחשבת כמו חלונית של המסך המשותף, ולכן עדכון אוטומטי ממתין לה.
        winrt::Windows::Foundation::IAsyncOperation<winrt::Microsoft::UI::Xaml::Controls::ContentDialogResult> AskAsync(winrt::Microsoft::UI::Xaml::Controls::ContentDialog dialog)
        {
            auto self = shared_from_this();
            auto result = winrt::Microsoft::UI::Xaml::Controls::ContentDialogResult::None;
            if (m_asking) co_return result;
            dialog.XamlRoot(m_view.XamlRoot());
            dialog.FlowDirection(m_direction);
            dialog.RequestedTheme(m_view.ActualTheme());
            m_asking = true;
            try { result = co_await dialog.ShowAsync(); }
            catch (winrt::hresult_error const& e) { m_host.log->Write(L"[ERR ] Dialog: " + std::wstring(e.message())); }
            m_asking = false;
            co_return result;
        }

        /// הודעת התקלה שמעל התוכן.
        void ShowProblem(std::wstring const& title, std::wstring const& message = {})
        {
            auto bar = Find<winrt::Microsoft::UI::Xaml::Controls::InfoBar>(L"ProblemBar");
            bar.Title(title); bar.Message(message); bar.IsOpen(true);
        }

        /// המשתמש חזר לחלון, ולכן עדכון אוטומטי ימתין.
        void Used() { m_lastUse = GetTickCount64(); }

        /// חלונית אחת בכל רגע. חלונית שנייה מוחזרת כאילו נסגרה.
        winrt::Windows::Foundation::IAsyncOperation<winrt::Microsoft::UI::Xaml::Controls::ContentDialogResult> AskAsync(std::wstring title, std::wstring text, std::wstring close, std::wstring action = {}, bool preferAction = false)
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            xaml::Controls::TextBlock block;
            block.Text(text);
            block.TextWrapping(xaml::TextWrapping::Wrap);
            block.IsTextSelectionEnabled(true);
            xaml::Controls::ScrollViewer scroll;
            scroll.Content(block);
            xaml::Controls::ContentDialog dialog;
            dialog.Title(winrt::box_value(title));
            dialog.Content(scroll);
            dialog.CloseButtonText(close);
            dialog.PrimaryButtonText(action);
            dialog.DefaultButton(preferAction ? xaml::Controls::ContentDialogButton::Primary : xaml::Controls::ContentDialogButton::Close);
            co_return co_await AskAsync(dialog);
        }

        winrt::fire_and_forget CheckUpdateAsync()
        {
            auto self = shared_from_this();
            if (m_busy) { m_again = true; co_return; }
            auto queue = m_queue;
            m_busy = true;
            m_updates.beta = m_host.choices().beta;

            co_await winrt::resume_background();
            try { InstallerUpdate::Clean(m_host.app); m_updates.Check(); }
            catch (Error const& e) { m_host.log->Write(L"[ERR ] Update check: " + e.Describe()); }
            catch (...) { m_host.log->Write(L"[ERR ] Update check: " + std::wstring(winrt::to_message())); }
            m_host.log->Detail(L"Update check: " + (m_updates.failed ? L"no source answered" : m_updates.offered ? L"offered " + m_updates.offered->version : L"up to date"));
            co_await wil::resume_foreground(queue);

            m_busy = false;
            m_nextCheck = GetTickCount64() + (m_updates.failed ? 30ull : 12ull * 60) * 60 * 1000;
            ShowOffer();
            if (m_again) { m_again = false; CheckUpdateAsync(); }
        }

    private:
        Shell(winrt::Microsoft::UI::Xaml::Window const& window, ShellHost host)
            : m_host(std::move(host)), m_window(window), m_queue(Queue::GetForCurrentThread()),
              m_updates(m_host.app, [log = m_host.log](std::wstring const& message) { log->Write(L"[WARN] " + message); },
                  // במצב דיבוג נרשמת כל בקשת רשת, בלי התוכן
                  [log = m_host.log](std::wstring const& url, auto const& started, auto const& body) {
                      WebFetch(url, [&](Reply const& reply) {
                          log->Detail(url + L" -> " + std::to_wstring(reply.status) + L" " + reply.type + L" " + std::to_wstring(reply.length) + L" bytes");
                          started(reply);
                      }, body);
                  }) {}

        static std::wstring Isolated(std::wstring const& text) { return L"\u2066" + text + L"\u2069"; }

        static void ReplaceAll(std::wstring& text, std::wstring_view from, std::wstring_view to)
        {
            for (size_t at = 0; (at = text.find(from, at)) != std::wstring::npos; at += to.size()) text.replace(at, from.size(), to);
        }

        /// {kit:Word Key=...} ב-XAML הוא טקסט מקובץ השפה, כמו ב-C#.
        static std::wstring Markup()
        {
            auto text = Wide(Screen::Shell);
            constexpr std::wstring_view open = L"{kit:Word Key=";
            for (size_t at = 0; (at = text.find(open, at)) != std::wstring::npos;)
            {
                size_t start = at + open.size(), end = text.find(L'}', start);
                auto word = Say(text.substr(start, end - start));
                ReplaceAll(word, L"&", L"&amp;"); ReplaceAll(word, L"<", L"&lt;"); ReplaceAll(word, L"\"", L"&quot;");
                if (!word.empty() && word.front() == L'{') word = L"{}" + word;
                text.replace(at, end + 1 - at, word);
                at += word.size();
            }
            if (!Texts::Current().RightToLeft()) ReplaceAll(text, L"RightToLeft", L"LeftToRight");
            return text;
        }

        template <typename T> T Find(wchar_t const* name) const { return m_view.FindName(name).as<T>(); }

        void Build(int width, int height)
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            bool rtl = Texts::Current().RightToLeft();
            m_direction = rtl ? xaml::FlowDirection::RightToLeft : xaml::FlowDirection::LeftToRight;
            m_view = xaml::Markup::XamlReader::Load(Markup()).as<controls::ScrollViewer>();

            if (m_menu)
            {
                auto content = m_window.Content().as<xaml::FrameworkElement>();
                content.FlowDirection(m_direction);
                content.Language(rtl ? L"he-IL" : L"en-US");
                m_menu.Content(m_view);
                m_host.subtitle.clear();
            }
            else
            {
                auto body = m_window.Content();
                m_window.Content(nullptr);
                Find<controls::ContentPresenter>(L"BodyHost").Content(body);
                m_window.Content(m_view);
            }

            std::wstring command = GetCommandLineW();
            for (auto [word, theme] : { std::pair{ L"--theme=light", xaml::ElementTheme::Light }, std::pair{ L"--theme=dark", xaml::ElementTheme::Dark } })
                if (command.find(word) != std::wstring::npos) m_window.Content().as<xaml::FrameworkElement>().RequestedTheme(theme);

            m_window.Title(m_host.title);
            Find<controls::TextBlock>(L"TitleText").Text(m_host.title);
            Find<controls::TextBlock>(L"SubtitleText").Text(m_host.subtitle);
            Find<controls::TextBlock>(L"VersionText").Text(Say(L"kit.version", { { L"version", m_host.app.version } }));
            if (m_host.subtitle.empty()) Find<controls::TextBlock>(L"SubtitleText").Visibility(xaml::Visibility::Collapsed);

            winrt::check_hresult(m_window.as<IWindowNative>()->get_WindowHandle(&m_hwnd));
            // הופך את שורת הכותרת של Windows: אייקון ושם מימין, כפתורים משמאל
            auto style = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
            SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, rtl ? style | WS_EX_LAYOUTRTL : style & ~(LONG_PTR)WS_EX_LAYOUTRTL);
            SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

            if (m_menu) OpenWide(width, height);

            // השורה התחתונה נשארת בתחתית החלון
            m_view.SizeChanged([grid = Find<controls::Grid>(L"Root")](auto&&, xaml::SizeChangedEventArgs const& args) { grid.MinHeight(args.NewSize().Height); });
            auto weak = weak_from_this();
            m_view.Loaded([weak, width, height](auto&&, auto&&) { if (auto self = weak.lock()) self->Fit(width, height); });

            Wire();
            if (m_menu) WireWide();
            Log().detailed = DebugMode::IsOn(m_host.choices().debugUntil, time(nullptr));
            m_lastUse = GetTickCount64();
            m_timer = m_queue.CreateTimer();
            m_timer.Interval(std::chrono::seconds(20));
            m_timer.Tick([weak](auto&&, auto&&) { if (auto self = weak.lock()) self->Tick(); });
            m_timer.Start();
            CheckUpdateAsync();
        }

        LogFile& Log() { return *m_host.log; }

        /// נפתח מוגדל, או כמו שהמשתמש השאיר. הגודל הרגיל נקבע קודם, במרכז, בשביל מי שמקטין.
        void OpenWide(int width, int height)
        {
            namespace windowing = winrt::Microsoft::UI::Windowing;
            auto window = m_window.AppWindow();
            double scale = GetDpiForWindow(m_hwnd) / 96.0;
            auto area = windowing::DisplayArea::GetFromWindowId(window.Id(), windowing::DisplayAreaFallback::Primary).WorkArea();
            int w = (std::min)((int)(width * scale), area.Width - 24), h = (std::min)((int)(height * scale), area.Height - 24);
            window.MoveAndResize({ area.X + (area.Width - w) / 2, area.Y + (area.Height - h) / 2, w, h });
            auto presenter = window.Presenter().try_as<windowing::OverlappedPresenter>();
            // לצילום התוכנה: תמיד באותו גודל, בלי לשנות את הבחירה השמורה
            if (!presenter || std::wstring(GetCommandLineW()).find(L"--windowed") != std::wstring::npos) return;
            if (!m_host.windowed || !m_host.windowed()) presenter.Maximize();
            if (!m_host.windowed || !m_host.keepWindowed) return;
            window.Changed([presenter, read = m_host.windowed, keep = m_host.keepWindowed](auto&&, windowing::AppWindowChangedEventArgs const& args) {
                if (!args.DidSizeChange() || presenter.State() == windowing::OverlappedPresenterState::Minimized) return;
                bool windowed = presenter.State() == windowing::OverlappedPresenterState::Restored;
                if (read() != windowed) keep(windowed);
            });
        }

        /// הגדלים בעיצוב הם לפני ההגדלה של Windows.
        void Fit(int width, int height)
        {
            if (m_fitted) return;
            m_fitted = true;
            namespace windowing = winrt::Microsoft::UI::Windowing;
            auto window = m_window.AppWindow();
            double scale = m_view.XamlRoot().RasterizationScale();
            auto area = windowing::DisplayArea::GetFromWindowId(window.Id(), windowing::DisplayAreaFallback::Primary).WorkArea();
            auto wide = [&](int size) { return (std::min)((int)(size * scale), area.Width - 24); };
            auto high = [&](int size) { return (std::min)((int)(size * scale), area.Height - 24); };
            if (!m_menu) window.Resize({ wide(width), high(height) });
            if (auto presenter = window.Presenter().try_as<windowing::OverlappedPresenter>())
            {
                presenter.PreferredMinimumWidth(wide(m_menu ? Screen::WideMinWidth : Screen::MinWidth));
                presenter.PreferredMinimumHeight(high(m_menu ? Screen::WideMinHeight : Screen::MinHeight));
            }
            // בלי מסגרת מיקוד על כפתור לפני שהמשתמש פעל
            m_view.Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
            m_view.ChangeView(nullptr, 0.0, nullptr, true);
        }

        void Wire()
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            namespace primitives = controls::Primitives;
            auto weak = weak_from_this();
            auto on = [weak](auto action) { return [weak, action](Object const&, xaml::RoutedEventArgs const&) { if (auto self = weak.lock()) action(*self); }; };

            Find<controls::Button>(L"MenuButton").Click(on([](Shell& self) {
                primitives::FlyoutShowOptions options;
                options.Placement(self.m_direction == xaml::FlowDirection::RightToLeft ? primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft : primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);
                self.Find<controls::MenuFlyout>(L"SideMenu").ShowAt(self.Find<controls::Button>(L"MenuButton"), options);
            }));
            Find<controls::MenuFlyout>(L"SideMenu").Opening([weak](auto&&, auto&&) {
                auto self = weak.lock();
                if (!self) return;
                auto choices = self->m_host.choices();
                self->Toggle(L"AutoToggle").IsChecked(choices.autoUpdate);
                self->Toggle(L"BetaToggle").IsChecked(choices.beta);
                self->Toggle(L"DebugToggle").IsChecked(DebugMode::IsOn(choices.debugUntil, time(nullptr)));
            });
            Find<controls::MenuFlyoutItem>(L"RefreshItem").Click(on([](Shell& self) {
                if (self.m_host.refresh) self.m_host.refresh();
                self.CheckUpdateAsync();
            }));
            Toggle(L"AutoToggle").Click(on([](Shell& self) {
                auto choices = self.m_host.choices();
                choices.autoUpdate = self.Toggle(L"AutoToggle").IsChecked();
                self.m_host.save(choices);
            }));
            Toggle(L"DebugToggle").Click(on([](Shell& self) {
                auto choices = self.m_host.choices();
                choices.debugUntil = self.Toggle(L"DebugToggle").IsChecked() ? DebugMode::Until(time(nullptr)) : 0;
                self.m_host.save(choices);
                self.Log().detailed = choices.debugUntil != 0;
            }));
            Toggle(L"BetaToggle").Click(on([](Shell& self) { self.BetaAsync(self.Toggle(L"BetaToggle").IsChecked()); }));
            Find<controls::MenuFlyoutItem>(L"ReportItem").Click(on([](Shell& self) { self.ReportAsync(); }));
            Find<controls::Button>(L"UpdateButton").Click(on([](Shell& self) { self.InstallAsync(); }));
            Find<controls::HyperlinkButton>(L"WhatsNewButton").Click(on([](Shell& self) {
                if (!self.m_busy && self.m_updates.offered) self.AskAsync(Say(L"kit.update.whatsNew"), self.m_updates.offered->whatsNew, Say(L"kit.close"));
            }));
            Find<controls::Button>(L"GithubButton").Click(on([](Shell&) { Open(L"https://github.com/talmidhon"); }));
            Find<controls::Button>(L"ForumButton").Click(on([](Shell&) { Open(L"https://mitmachim.top/user/%D7%AA%D7%9C%D7%9E%D7%99%D7%93%D7%94%D7%95%D7%9F"); }));
        }

        winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem Toggle(wchar_t const* name) const { return Find<winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem>(name); }

        static void Open(wchar_t const* address) { winrt::Windows::System::Launcher::LaunchUriAsync(winrt::Windows::Foundation::Uri(address)); }

        /// מה שבצורה הצרה נמצא בתפריט שלוש הנקודות
        void WireWide()
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            Find<controls::Button>(L"MenuButton").Visibility(xaml::Visibility::Collapsed);
            m_view.ContextFlyout(nullptr);
            m_view.Background(nullptr);
            xaml::Media::Animation::EntranceThemeTransition entrance;
            entrance.FromHorizontalOffset(0);
            entrance.FromVerticalOffset(12);
            xaml::Media::Animation::TransitionCollection transitions;
            transitions.Append(entrance);
            Find<controls::ContentPresenter>(L"BodyHost").ContentTransitions(transitions);

            auto weak = weak_from_this();
            using winrt::Windows::System::VirtualKey;
            using winrt::Windows::System::VirtualKeyModifiers;
            AddShortcut(VirtualKey::F5, VirtualKeyModifiers::None, [](Shell& self) {
                if (self.m_host.refresh) self.m_host.refresh();
                self.CheckUpdateAsync();
            });
            AddShortcut(VirtualKey::F1, VirtualKeyModifiers::None, [](Shell& self) { self.ShowShortcutsAsync(); });
            // VK_OEM_COMMA: אין לו שם ב-VirtualKey
            if (m_host.openSettings) AddShortcut(static_cast<VirtualKey>(VK_OEM_COMMA), VirtualKeyModifiers::Control, [](Shell& self) { self.m_host.openSettings(); });
            auto root = Find<controls::Grid>(L"Root");
            root.KeyboardAcceleratorPlacementMode(xaml::Input::KeyboardAcceleratorPlacementMode::Hidden);

            auto on = [weak](auto action) { return [weak, action](Object const&, xaml::RoutedEventArgs const&) { if (auto self = weak.lock(); self && !self->m_showing) action(*self); }; };
            Switch(L"AutoSwitch").Toggled(on([](Shell& self) {
                auto choices = self.m_host.choices();
                choices.autoUpdate = self.Switch(L"AutoSwitch").IsOn();
                self.m_host.save(choices);
            }));
            Switch(L"DebugSwitch").Toggled(on([](Shell& self) {
                auto choices = self.m_host.choices();
                choices.debugUntil = self.Switch(L"DebugSwitch").IsOn() ? DebugMode::Until(time(nullptr)) : 0;
                self.m_host.save(choices);
                self.Log().detailed = choices.debugUntil != 0;
            }));
            Switch(L"BetaSwitch").Toggled(on([](Shell& self) { self.BetaAsync(self.Switch(L"BetaSwitch").IsOn()); }));
            Find<controls::Button>(L"ReportButton").Click(on([](Shell& self) { self.ReportAsync(); }));
        }

        template <typename Action> void AddShortcut(winrt::Windows::System::VirtualKey key, winrt::Windows::System::VirtualKeyModifiers modifiers, Action action)
        {
            namespace input = winrt::Microsoft::UI::Xaml::Input;
            input::KeyboardAccelerator accelerator;
            accelerator.Key(key);
            accelerator.Modifiers(modifiers);
            accelerator.Invoked([weak = weak_from_this(), action](auto&&, input::KeyboardAcceleratorInvokedEventArgs const& args) {
                args.Handled(true);
                if (auto self = weak.lock(); self && !self->shortcutsOff && !self->m_asking) action(*self);
            });
            Find<winrt::Microsoft::UI::Xaml::Controls::Grid>(L"Root").KeyboardAccelerators().Append(accelerator);
        }

        winrt::fire_and_forget ShowShortcutsAsync()
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            auto self = shared_from_this();
            auto rows = shortcuts;
            if (m_host.openSettings) rows.emplace_back(L"Ctrl+,", Say(L"kit.shortcuts.settings"));
            rows.emplace_back(L"F5", Say(L"kit.refresh"));
            rows.emplace_back(L"F1", Say(L"kit.shortcuts"));

            controls::Grid table;
            table.ColumnSpacing(32);
            table.RowSpacing(8);
            table.MinWidth(280);
            controls::ColumnDefinition first, second;
            first.Width(xaml::GridLengthHelper::FromValueAndType(1, xaml::GridUnitType::Star));
            second.Width(xaml::GridLengthHelper::Auto());
            table.ColumnDefinitions().Append(first);
            table.ColumnDefinitions().Append(second);
            for (int row = 0; row < (int)rows.size(); row++)
            {
                controls::RowDefinition line;
                line.Height(xaml::GridLengthHelper::Auto());
                table.RowDefinitions().Append(line);
                controls::TextBlock text, keys;
                text.Text(rows[row].second);
                text.TextWrapping(xaml::TextWrapping::Wrap);
                // שמות מקשים נקראים משמאל לימין
                keys.Text(rows[row].first);
                keys.FlowDirection(xaml::FlowDirection::LeftToRight);
                keys.Opacity(0.7);
                controls::Grid::SetRow(text, row);
                controls::Grid::SetRow(keys, row);
                controls::Grid::SetColumn(keys, 1);
                table.Children().Append(text);
                table.Children().Append(keys);
            }
            controls::ScrollViewer scroll;
            scroll.Content(table);
            controls::ContentDialog dialog;
            dialog.Title(winrt::box_value(Say(L"kit.shortcuts")));
            dialog.Content(scroll);
            dialog.CloseButtonText(Say(L"kit.close"));
            dialog.DefaultButton(controls::ContentDialogButton::Close);
            co_await AskAsync(dialog);
        }

        winrt::Microsoft::UI::Xaml::Controls::ToggleSwitch Switch(wchar_t const* name) const { return Find<winrt::Microsoft::UI::Xaml::Controls::ToggleSwitch>(name); }

        /// המתגים מראים את מה שנשמר, גם כשהמשתמש ביטל.
        void ShowChoices()
        {
            auto choices = m_host.choices();
            m_showing = true;
            Switch(L"AutoSwitch").IsOn(choices.autoUpdate);
            Switch(L"BetaSwitch").IsOn(choices.beta);
            Switch(L"DebugSwitch").IsOn(DebugMode::IsOn(choices.debugUntil, time(nullptr)));
            m_showing = false;
        }

        winrt::fire_and_forget BetaAsync(bool join)
        {
            auto self = shared_from_this();
            if (join && co_await AskAsync(Say(L"kit.beta"), Say(L"kit.beta.text"), Say(L"kit.cancel"), Say(L"kit.beta.join")) != winrt::Microsoft::UI::Xaml::Controls::ContentDialogResult::Primary)
            {
                if (m_menu) ShowChoices();
                co_return;
            }
            auto choices = m_host.choices();
            choices.beta = join;
            m_host.save(choices);
            CheckUpdateAsync();
        }

        winrt::fire_and_forget ReportAsync()
        {
            auto self = shared_from_this();
            std::wstring path, text;
            try
            {
                path = CreateReport(m_host.folder, m_host.app, Log(), m_host.facts ? m_host.facts() : Texts::Values{});
                text = Say(L"kit.report.text", { { L"file", Isolated(path.substr(path.rfind(L'\\') + 1)) }, { L"email", Isolated(ReportEmail) } });
            }
            catch (Error const& e)
            {
                Log().Write(L"[ERR ] " + e.Describe());
                path.clear();
                text = Say(L"kit.report.failed");
            }
            if (co_await AskAsync(Say(L"kit.report"), text, Say(L"kit.close"), path.empty() ? L"" : Say(L"kit.report.show"), !path.empty()) != winrt::Microsoft::UI::Xaml::Controls::ContentDialogResult::Primary) co_return;
            if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str()))
            {
                SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                ILFree(item);
            }
        }

        // ---- עדכון. m_updates נגיש רק לפעולה אחת בכל רגע: בדיקה או התקנה.

        void Tick()
        {
            auto now = GetTickCount64();
            if (GetForegroundWindow() == m_hwnd) m_lastUse = now;
            auto choices = m_host.choices();
            // מצב דיבוג נכבה לבד גם כשהתוכנה פתוחה כל השבוע
            Log().detailed = DebugMode::IsOn(choices.debugUntil, time(nullptr));
            // תוכנה שנשארת ליד השעון ימים שלמים בודקת גם אחרי הפתיחה
            if (now >= m_nextCheck) { CheckUpdateAsync(); return; }

            bool inUse = IsWindowVisible(m_hwnd) && now - m_lastUse < 60000;
            auto version = !m_busy && m_updates.offered ? m_updates.offered->version : std::wstring{};
            if (!ShouldInstall(choices.autoUpdate, version, choices.autoTried, m_busy || m_asking, inUse)) return;
            Log().Write(L"[INFO] Automatic update to " + version);
            // נשמר לפני הניסיון: גרסה שלא עולה לא מותקנת לבד שוב ושוב
            choices.autoTried = version;
            m_host.save(choices);
            InstallAsync();
        }

        void ShowOffer()
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            auto show = [](bool visible) { return visible ? xaml::Visibility::Visible : xaml::Visibility::Collapsed; };
            auto bar = Find<controls::InfoBar>(L"UpdateBar");
            if (!m_updates.offered)
            {
                m_announced.clear();
                bar.IsOpen(false);
                return;
            }
            // הודעה שנסגרה לא קופצת שוב על אותה גרסה
            auto const& update = *m_updates.offered;
            if (update.version == m_announced) return;
            m_announced = update.version;

            bar.Severity(update.critical ? controls::InfoBarSeverity::Error : controls::InfoBarSeverity::Informational);
            bar.IsClosable(!update.critical);
            bar.Title(update.title.empty() ? Say(L"kit.update.title") : update.title);
            bar.Message(update.message.empty() ? Say(L"kit.version", { { L"version", Isolated(update.version) } }) : update.message);
            // כפתור נוסף, רק כשיש לו כיתוב וכתובת מאובטחת
            bool secure = false;
            bool link = !update.buttonText.empty() && !HostOf(update.buttonUrl, &secure).empty() && secure;
            auto button = Find<controls::HyperlinkButton>(L"UpdateLink");
            if (link)
            {
                button.Content(winrt::box_value(update.buttonText));
                button.NavigateUri(winrt::Windows::Foundation::Uri(update.buttonUrl));
            }
            button.Visibility(show(link));
            Find<controls::HyperlinkButton>(L"WhatsNewButton").Visibility(show(!update.whatsNew.empty()));
            Find<controls::StackPanel>(L"UpdateLinks").Visibility(show(link || !update.whatsNew.empty()));
            bar.IsOpen(true);
        }

        winrt::fire_and_forget InstallAsync()
        {
            namespace xaml = winrt::Microsoft::UI::Xaml;
            namespace controls = xaml::Controls;
            if (m_busy || !m_updates.offered) co_return;
            auto self = shared_from_this();
            auto queue = m_queue;
            auto bar = Find<controls::InfoBar>(L"UpdateBar");
            auto button = Find<controls::Button>(L"UpdateButton");
            auto progress = Find<controls::ProgressBar>(L"UpdateProgress");
            m_busy = true;
            button.IsEnabled(false);
            bar.IsClosable(false);
            progress.IsIndeterminate(true);
            progress.Visibility(xaml::Visibility::Visible);
            auto hash = m_updates.offered->sha256;
            bool critical = m_updates.offered->critical;
            auto arguments = m_host.installArguments ? m_host.installArguments() : std::wstring{};

            co_await winrt::resume_background();
            std::wstring failure;
            try
            {
                auto path = (InstallerUpdate::CreateDownloadFolder(m_host.app) / m_host.app.file).wstring();
                int shown = -1;
                m_updates.Download(path, [&](double part) {
                    if (int percent = (int)(part * 100); percent != shown)
                    {
                        shown = percent;
                        queue.TryEnqueue([progress, part] { progress.IsIndeterminate(false); progress.Value(part); });
                    }
                });
                InstallerUpdate::Launch(path, hash, arguments);
            }
            catch (Error const& e) { failure = e.key; Log().Write(L"[ERR ] Update: " + e.Describe()); }
            catch (...) { failure = L"kit.net"; Log().Write(L"[ERR ] Update: " + std::wstring(winrt::to_message())); }
            co_await wil::resume_foreground(queue);

            if (failure.empty())
            {
                Log().Write(L"[INFO] The installer started. Closing.");
                if (m_host.leaving) m_host.leaving();
                xaml::Application::Current().Exit();
                co_return;
            }
            m_busy = false;
            progress.Visibility(xaml::Visibility::Collapsed);
            button.IsEnabled(true);
            bar.IsClosable(!critical);
            bar.Severity(controls::InfoBarSeverity::Error);
            bar.Message(Say(failure));
            bar.IsOpen(true);
        }

        ShellHost m_host;
        winrt::Microsoft::UI::Xaml::Window m_window;
        winrt::Microsoft::UI::Xaml::Controls::ScrollViewer m_view{ nullptr };
        /// רק בצורה הרחבה
        winrt::Microsoft::UI::Xaml::Controls::NavigationView m_menu{ nullptr };
        winrt::Microsoft::UI::Xaml::FlowDirection m_direction{ winrt::Microsoft::UI::Xaml::FlowDirection::RightToLeft };
        Queue m_queue;
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer m_timer{ nullptr };
        HWND m_hwnd{ nullptr };
        UpdateService m_updates;
        std::wstring m_announced;
        bool m_busy{ false }, m_again{ false }, m_asking{ false }, m_fitted{ false }, m_showing{ false };
        ULONGLONG m_nextCheck{ 0 }, m_lastUse{ 0 };
    };
}
