#include "pch.h"
#include "MainWindow.xaml.h"
#include "RtlHelper.h"
#include "AppState.h"
#include "AutoStartManager.h"
#include "resource.h"
#include "Kit/Native/KitInstaller.h"
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <microsoft.ui.xaml.window.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <commctrl.h>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "comctl32.lib")

#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;

namespace winrt::AcerChargeLimiter::implementation
{
    static UINT g_wmTaskbarCreated = 0;
    static UINT g_wmShowApp = 0;

    LRESULT CALLBACK MainWindow::SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
    {
        if (g_wmShowApp != 0 && msg == g_wmShowApp)
        {
            auto self = reinterpret_cast<MainWindow*>(dwRefData);
            if (self)
            {
                WriteLog(LogLevel::Info, L"IPC show window request received. Restoring window.");
                self->RestoreFromTray();
            }
            return 0;
        }

        if (g_wmTaskbarCreated != 0 && msg == g_wmTaskbarCreated)
        {
            auto self = reinterpret_cast<MainWindow*>(dwRefData);
            if (self)
            {
                WriteLog(LogLevel::Info, L"TaskbarCreated message received. Recreating tray icon.");
                self->RecreateTrayIcon();
            }
            return 0;
        }

        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, MainWindow::SubclassProc, uIdSubclass);
        }

        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    void MainWindow::RecreateTrayIcon()
    {
        m_trayManager.RecreateIcon();
    }

    std::wstring MainWindow::GetSystemModelName()
    {
        HKEY hKey;
        wchar_t modelBuffer[256] = { 0 };
        DWORD bufferSize = sizeof(modelBuffer);

        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
        {
            RegQueryValueExW(hKey, L"SystemProductName", NULL, NULL, (LPBYTE)modelBuffer, &bufferSize);
            RegCloseKey(hKey);
        }

        std::wstring model(modelBuffer);
        return model.empty() ? L"Unknown Acer Model" : model;
    }

    bool MainWindow::IsInternetAvailable()
    {
        try
        {
            auto profile = winrt::Windows::Networking::Connectivity::NetworkInformation::GetInternetConnectionProfile();
            return profile != nullptr &&
                profile.GetNetworkConnectivityLevel() == winrt::Windows::Networking::Connectivity::NetworkConnectivityLevel::InternetAccess;
        }
        catch (...)
        {
            return false;
        }
    }

    static std::wstring Isolated(std::wstring const& text) { return L"\u2066" + text + L"\u2069"; }

    MainWindow::MainWindow()
        : m_updates(AppState::Identity(), [](std::wstring const& message) { WriteLog(LogLevel::Warning, message); },
            // במצב דיבוג נרשמת כל בקשת רשת, בלי התוכן
            [](std::wstring const& url, auto const& started, auto const& body) {
                Kit::WebFetch(url, [&](Kit::Reply const& reply) {
                    AppState::Log().Detail(url + L" -> " + std::to_wstring(reply.status) + L" " + reply.type + L" " + std::to_wstring(reply.length) + L" bytes");
                    started(reply);
                }, body);
            })
    {
        InitializeComponent();
        WriteLog(LogLevel::Info, L"=== Application Started ===");

        g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        g_wmShowApp = RegisterWindowMessageW(L"AcerChargeLimiter_ShowAppWindow");

        auto windowNative = try_as<::IWindowNative>();

        if (windowNative && SUCCEEDED(windowNative->get_WindowHandle(&m_hwnd)) && m_hwnd != nullptr)
        {
            SetPropW(m_hwnd, AppState::WindowMark().c_str(), (HANDLE)1);

            ChangeWindowMessageFilterEx(m_hwnd, g_wmShowApp, MSGFLT_ALLOW, NULL);

            SetWindowSubclass(m_hwnd, MainWindow::SubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));

            HINSTANCE hInstance = GetModuleHandle(NULL);

            m_hIconBig = (HICON)LoadImageW(
                hInstance, MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON,
                GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);

            m_hIconSmall = (HICON)LoadImageW(
                hInstance, MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON,
                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);

            if (m_hIconBig) SendMessage(m_hwnd, WM_SETICON, ICON_BIG, (LPARAM)m_hIconBig);
            if (m_hIconSmall) SendMessage(m_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)m_hIconSmall);

            m_trayManager.Initialize(
                m_hwnd,
                m_hIconSmall ? m_hIconSmall : m_hIconBig,
                [this]() {
                    OnBatteryLimitToggled(nullptr, nullptr);
                },
                [this]() {
                    RestoreFromTray();
                },
                [this]() {
                    m_trayManager.RemoveTrayIcon();
                    PostQuitMessage(0);
                }
            );
        }

        this->Closed([this](IInspectable const&, WindowEventArgs const& args)
            {
                if (!AutoStartManager::IsAutoStartEnabled())
                {
                    m_trayManager.RemoveTrayIcon();
                    PostQuitMessage(0);
                    return;
                }

                args.Handled(true);
                MinimizeToTray();
            });

        bool isRtl = Kit::Texts::Current().RightToLeft();
        m_direction = isRtl ? FlowDirection::RightToLeft : FlowDirection::LeftToRight;
        RtlHelper::SetWindowLayoutDirection(*this, isRtl);
        RootGrid().FlowDirection(m_direction);

        this->Title(Kit::Say(L"app.title"));

        TitleTextBlock().Text(Kit::Say(L"app.title"));
        SubtitleTextBlock().Text(Kit::Say(L"app.subtitle"));
        ToggleTitleTextBlock().Text(Kit::Say(L"app.limitToggleTitle"));
        ToggleDescTextBlock().Text(Kit::Say(L"app.limitToggleDesc"));

        AutoStartTitleTextBlock().Text(Kit::Say(L"app.autoStartTitle"));
        AutoStartDescTextBlock().Text(Kit::Say(L"app.autoStartDesc"));

        BatteryLimitToggle().OnContent(box_value(Kit::Say(L"app.toggleOn")));
        BatteryLimitToggle().OffContent(box_value(Kit::Say(L"app.toggleOff")));

        AutoStartToggle().OnContent(box_value(Kit::Say(L"app.toggleOn")));
        AutoStartToggle().OffContent(box_value(Kit::Say(L"app.toggleOff")));

        DevelopedByTextBlock().Text(Kit::Say(L"app.developedBy"));
        ReportButtonTextBlock().Text(Kit::Say(L"app.reportDeviceTitle"));
        ReportMenuItem().Text(Kit::Say(L"app.reportDeviceTitle"));
        DontShowAgainMenuItem().Text(Kit::Say(L"app.dontShowAgainTitle"));

        AppVersionTextBlock().Text(Kit::Say(L"app.version", { { L"version", AppState::Version() } }));
        InitializeMenu();

        ToolTipService::SetToolTip(GithubButton(), box_value(Kit::Say(L"app.githubTooltip")));
        ToolTipService::SetToolTip(MitmachimButton(), box_value(Kit::Say(L"app.mitmachimTooltip")));
        ToolTipService::SetToolTip(ReportDropDownButton(), box_value(Kit::Say(L"app.reportDeviceTooltip")));

        m_isUpdatingUi = true;
        AutoStartToggle().IsOn(AutoStartManager::IsAutoStartEnabled());
        m_isUpdatingUi = false;

        UpdateSystemStatus();
        StartUpdates();
    }

    MainWindow::~MainWindow()
    {
        if (m_hIconBig) DestroyIcon(m_hIconBig);
        if (m_hIconSmall) DestroyIcon(m_hIconSmall);
    }

    void MainWindow::OnReportCompatibilityClicked(IInspectable const&, RoutedEventArgs const&)
    {

        std::wstring model = GetSystemModelName();
        bool isSupported = m_batteryService.IsSupported();

        std::wstring statusStr = isSupported ?
            L"Working (Battery charge cap works properly)" :
            L"Unsupported (WMI interface error / does not change charge limit)";

        winrt::hstring escapedModel = winrt::Windows::Foundation::Uri::EscapeComponent(model);
        winrt::hstring escapedStatus = winrt::Windows::Foundation::Uri::EscapeComponent(statusStr);

        std::wstring fullUrl = L"https://docs.google.com/forms/d/e/1FAIpQLSciGvmEg3534ZYSrjAgbXgm6SNcC4MLma2QdZRSeORI4eRJWw/viewform?usp=pp_url";
        fullUrl += L"&entry.559081186=" + std::wstring(escapedModel.c_str());
        fullUrl += L"&entry.888550639=" + std::wstring(escapedStatus.c_str());

        WriteLog(LogLevel::Info, L"Opening browser form for model compatibility: " + model);

        winrt::Windows::System::Launcher::LaunchUriAsync(winrt::Windows::Foundation::Uri(fullUrl));
    }

    void MainWindow::OnDontShowAgainClicked(IInspectable const&, RoutedEventArgs const&)
    {
        WriteLog(LogLevel::Info, L"User selected 'Don't show again' for compatibility report.");
        AppState::SetNumber(L"DismissedReportPrompt", 1);
        SupportInfoBar().IsOpen(false);
    }

    void MainWindow::OnSupportInfoBarClosed(InfoBar const&, IInspectable const&)
    {
        WriteLog(LogLevel::Info, L"SupportInfoBar closed for current session.");
    }

    void MainWindow::RestoreFromTray()
    {
        m_lastUse = GetTickCount64();
        if (m_hwnd)
        {
            ShowWindow(m_hwnd, SW_SHOW);
            ShowWindow(m_hwnd, SW_RESTORE);
            SetForegroundWindow(m_hwnd);
        }
        this->Activate();
    }

    void MainWindow::MinimizeToTray()
    {
        if (m_hwnd)
        {
            ShowWindow(m_hwnd, SW_HIDE);
        }
    }

    void MainWindow::UpdateSystemStatus()
    {
        m_isUpdatingUi = true;


        bool canShowReportPrompt = IsInternetAvailable() && !AppState::Number(L"DismissedReportPrompt");
        ReportDropDownButton().Visibility(canShowReportPrompt ? Visibility::Visible : Visibility::Collapsed);

        if (!AppState::IsAdministrator())
        {
            WriteLog(LogLevel::Warning, L"Application running without Administrator privileges.");
            SupportInfoBar().Title(Kit::Say(L"app.noAdminTitle"));
            SupportInfoBar().Message(Kit::Say(L"app.noAdminMsg"));
            SupportInfoBar().Severity(InfoBarSeverity::Warning);
            SupportInfoBar().IsOpen(true);

            BatteryLimitToggle().IsEnabled(false);
            AutoStartToggle().IsEnabled(false);

            StatusCard().Visibility(Visibility::Visible);
            StatusIcon().Glyph(L"\xE7BA");
            StatusTextBlock().Text(Kit::Say(L"app.noAdminTitle"));

            m_trayManager.SetState(false, false);
            m_trayManager.UpdateTooltip(Kit::Say(L"tray.tooltipAdmin"));
            m_isUpdatingUi = false;
            return;
        }
        else
        {
            AutoStartToggle().IsEnabled(true);
        }

        if (!m_batteryService.IsSupported())
        {
            WriteLog(LogLevel::Error, L"Hardware or WMI driver unsupported on this machine.");
            SupportInfoBar().Title(Kit::Say(L"app.deviceUnsupportedTitle"));
            SupportInfoBar().Message(Kit::Say(L"app.deviceUnsupportedMsg"));
            SupportInfoBar().Severity(InfoBarSeverity::Error);
            SupportInfoBar().IsOpen(true);

            BatteryLimitToggle().IsEnabled(false);
            StatusCard().Visibility(Visibility::Visible);

            StatusIcon().Glyph(L"\xEC02");
            StatusTextBlock().Text(Kit::Say(L"app.deviceUnsupportedTitle"));

            m_trayManager.SetState(false, false);
            m_trayManager.UpdateTooltip(Kit::Say(L"tray.tooltipUnsupported"));
        }
        else
        {
            SupportInfoBar().Title(Kit::Say(L"app.deviceSupportedTitle"));
            SupportInfoBar().Message(Kit::Say(L"app.deviceSupportedMsg"));
            SupportInfoBar().Severity(InfoBarSeverity::Success);
            // "אל תציג הודעה זו שוב" חל על ההודעה כולה, לא רק על הכפתור שבה
            SupportInfoBar().IsOpen(!AppState::Number(L"DismissedReportPrompt"));

            BatteryLimitState status = m_batteryService.GetCurrentStatus();
            BatteryLimitToggle().IsEnabled(true);
            StatusCard().Visibility(Visibility::Visible);

            bool is80 = (status == BatteryLimitState::Limit80);
            m_trayManager.SetState(is80, true);

            if (is80)
            {
                BatteryLimitToggle().IsOn(true);
                StatusTextBlock().Text(Kit::Say(L"app.statusOptimized"));

                StatusIcon().Glyph(L"\xEBBE");
                m_trayManager.UpdateTooltip(Kit::Say(L"tray.tooltipOptimized"));
            }
            else if (status == BatteryLimitState::Limit100)
            {
                BatteryLimitToggle().IsOn(false);
                StatusTextBlock().Text(Kit::Say(L"app.statusFullCharge"));

                StatusIcon().Glyph(L"\xEBAA");
                m_trayManager.UpdateTooltip(Kit::Say(L"tray.tooltipFull"));
            }
            else
            {
                StatusIcon().Glyph(L"\xEC02");
            }
        }

        m_isUpdatingUi = false;
    }

    void MainWindow::OnBatteryLimitToggled(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (m_isUpdatingUi) return;

        bool enable80 = !BatteryLimitToggle().IsOn();
        if (sender != nullptr) {
            enable80 = BatteryLimitToggle().IsOn();
        }

        WriteLog(LogLevel::Info, L"Toggling optimization switch to: " + std::wstring(enable80 ? L"ON" : L"OFF"));

        bool success = m_batteryService.SetBatteryLimit(enable80);

        if (success)
        {
            UpdateSystemStatus();
        }
        else
        {
            WriteLog(LogLevel::Error, L"Failed to update battery limit state.");
            m_isUpdatingUi = true;
            BatteryLimitToggle().IsOn(!enable80);
            m_isUpdatingUi = false;
        }
    }

    void MainWindow::OnAutoStartToggled(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_isUpdatingUi) return;

        bool enableAutoStart = AutoStartToggle().IsOn();
        WriteLog(LogLevel::Info, L"AutoStart toggle changed to: " + std::wstring(enableAutoStart ? L"ENABLED" : L"DISABLED"));

        bool success = AutoStartManager::SetAutoStart(enableAutoStart);

        if (!success)
        {
            WriteLog(LogLevel::Error, L"Failed to update Registry for AutoStart.");
            m_isUpdatingUi = true;
            AutoStartToggle().IsOn(!enableAutoStart);
            m_isUpdatingUi = false;
        }
    }

    void MainWindow::OnGithubClicked(IInspectable const&, RoutedEventArgs const&)
    {
        WriteLog(LogLevel::Info, L"GitHub link clicked.");
        winrt::Windows::System::Launcher::LaunchUriAsync(winrt::Windows::Foundation::Uri(L"https://github.com/talmidhon"));
    }

    void MainWindow::OnMitmachimClicked([[maybe_unused]] IInspectable const& sender, [[maybe_unused]] RoutedEventArgs const& e)
    {
        WriteLog(LogLevel::Info, L"Mitmachim Top link clicked.");
        winrt::Windows::System::Launcher::LaunchUriAsync(winrt::Windows::Foundation::Uri(L"https://mitmachim.top/user/%D7%AA%D7%9C%D7%9E%D7%99%D7%93%D7%94%D7%95%D7%9F"));
    }

    // ---- תפריט

    void MainWindow::InitializeMenu()
    {
        RefreshMenuItem().Text(Kit::Say(L"menu.refresh"));
        AutoUpdateMenuItem().Text(Kit::Say(L"kit.update.auto"));
        BetaMenuItem().Text(Kit::Say(L"kit.beta"));
        DebugMenuItem().Text(Kit::Say(L"kit.debug"));
        FaultReportMenuItem().Text(Kit::Say(L"kit.report"));
        Automation::AutomationProperties::SetName(MenuButton(), Kit::Say(L"menu.open"));

        // תפריט נפתח מעל החלון ולא יורש ממנו את הכיוון
        Style style(xaml_typename<MenuFlyoutPresenter>());
        style.BasedOn(Application::Current().Resources().Lookup(box_value(L"DefaultMenuFlyoutPresenterStyle")).as<Style>());
        style.Setters().Append(Setter(FrameworkElement::FlowDirectionProperty(), box_value(m_direction)));
        SideMenu().MenuFlyoutPresenterStyle(style);
    }

    void MainWindow::OnMenuClicked(IInspectable const&, RoutedEventArgs const&)
    {
        Primitives::FlyoutShowOptions options;
        options.Placement(m_direction == FlowDirection::RightToLeft ? Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft : Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);
        SideMenu().ShowAt(MenuButton(), options);
    }

    void MainWindow::OnMenuOpening(IInspectable const&, IInspectable const&)
    {
        AutoUpdateMenuItem().IsChecked(AppState::Number(L"AutoUpdate") != 0);
        BetaMenuItem().IsChecked(AppState::Number(L"Beta") != 0);
        DebugMenuItem().IsChecked(AppState::DebugOn());
    }

    void MainWindow::OnRefreshClicked(IInspectable const&, RoutedEventArgs const&)
    {
        UpdateSystemStatus();
        CheckForUpdatesAsync();
    }

    void MainWindow::OnAutoUpdateClicked(IInspectable const&, RoutedEventArgs const&)
    {
        AppState::SetNumber(L"AutoUpdate", AutoUpdateMenuItem().IsChecked());
    }

    void MainWindow::OnDebugClicked(IInspectable const&, RoutedEventArgs const&)
    {
        AppState::SetNumber(L"DebugUntil", DebugMenuItem().IsChecked() ? Kit::DebugMode::Until(time(nullptr)) : 0);
        AppState::Log().detailed = AppState::DebugOn();
    }

    ContentDialog MainWindow::NewDialog(std::wstring const& title, std::wstring const& text)
    {
        TextBlock block;
        block.Text(text);
        block.TextWrapping(TextWrapping::Wrap);
        block.IsTextSelectionEnabled(true);
        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.FlowDirection(m_direction);
        dialog.Title(box_value(title));
        dialog.Content(block);
        return dialog;
    }

    winrt::fire_and_forget MainWindow::OnBetaClicked(IInspectable const&, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();
        bool join = BetaMenuItem().IsChecked();
        if (join)
        {
            auto dialog = NewDialog(Kit::Say(L"kit.beta"), Kit::Say(L"kit.beta.text"));
            dialog.PrimaryButtonText(Kit::Say(L"kit.beta.join"));
            dialog.CloseButtonText(Kit::Say(L"kit.cancel"));
            dialog.DefaultButton(ContentDialogButton::Close);
            if (co_await dialog.ShowAsync() != ContentDialogResult::Primary) co_return;
        }
        AppState::SetNumber(L"Beta", join);
        CheckForUpdatesAsync();
    }

    winrt::fire_and_forget MainWindow::OnFaultReportClicked(IInspectable const&, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();
        std::wstring path, text;
        try
        {
            auto status = m_batteryService.IsSupported() ? m_batteryService.GetCurrentStatus() : BatteryLimitState::Unsupported;
            auto yes = [](bool on) { return std::wstring(on ? L"yes" : L"no"); };
            path = Kit::CreateReport(AppState::Folder(), AppState::Identity(), AppState::Log(), {
                { L"Model", GetSystemModelName() },
                { L"Limit", status == BatteryLimitState::Limit80 ? L"80" : status == BatteryLimitState::Limit100 ? L"100" : status == BatteryLimitState::Unknown ? L"unknown" : L"unsupported" },
                { L"Start with Windows", yes(AutoStartManager::IsAutoStartEnabled()) },
                { L"Automatic update", yes(AppState::Number(L"AutoUpdate") != 0) },
                { L"Trial versions", yes(AppState::Number(L"Beta") != 0) },
                { L"Language", Kit::Texts::Current().language },
            });
            text = Kit::Say(L"kit.report.text", { { L"file", Isolated(path.substr(path.rfind(L'\\') + 1)) }, { L"email", Isolated(Kit::ReportEmail) } });
        }
        catch (Kit::Error const& e)
        {
            WriteLog(LogLevel::Error, e.Describe());
            path.clear();
            text = Kit::Say(L"kit.report.failed");
        }
        auto dialog = NewDialog(Kit::Say(L"kit.report"), text);
        dialog.CloseButtonText(Kit::Say(L"kit.close"));
        if (!path.empty())
        {
            dialog.PrimaryButtonText(Kit::Say(L"kit.report.show"));
            dialog.DefaultButton(ContentDialogButton::Primary);
        }
        if (co_await dialog.ShowAsync() != ContentDialogResult::Primary) co_return;
        if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str()))
        {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
        }
    }

    // ---- עדכון

    void MainWindow::StartUpdates()
    {
        AppState::Log().detailed = AppState::DebugOn();
        m_lastUse = GetTickCount64();
        UpdateActionButton().Content(box_value(Kit::Say(L"kit.update.button")));
        m_timer = DispatcherQueue().CreateTimer();
        m_timer.Interval(std::chrono::seconds(20));
        m_timer.Tick([weak = get_weak()](auto&&, auto&&) { if (auto self = weak.get()) self->OnTimer(); });
        m_timer.Start();
        CheckForUpdatesAsync();
    }

    void MainWindow::OnTimer()
    {
        auto now = GetTickCount64();
        if (GetForegroundWindow() == m_hwnd) m_lastUse = now;
        // מצב דיבוג נכבה לבד גם כשהתוכנה פתוחה כל השבוע
        AppState::Log().detailed = AppState::DebugOn();
        // התוכנה נשארת ליד השעון ימים שלמים, ולכן בודקים גם אחרי הפתיחה
        if (now >= m_nextCheck) { CheckForUpdatesAsync(); return; }

        bool inUse = IsWindowVisible(m_hwnd) && now - m_lastUse < 60000;
        auto version = !m_updateBusy && m_updates.offered ? m_updates.offered->version : std::wstring{};
        if (Kit::ShouldInstall(AppState::Number(L"AutoUpdate") != 0, version, AppState::Text(L"AutoTried"), m_updateBusy, inUse))
        {
            WriteLog(LogLevel::Info, L"Automatic update to " + version);
            AppState::SetText(L"AutoTried", version);
            InstallUpdateAsync();
        }
    }

    winrt::fire_and_forget MainWindow::CheckForUpdatesAsync()
    {
        if (m_updateBusy) { m_checkAgain = true; co_return; }
        auto lifetime = get_strong();
        auto queue = DispatcherQueue();
        m_updateBusy = true;
        m_updates.beta = AppState::Number(L"Beta") != 0;

        co_await winrt::resume_background();
        try { Kit::InstallerUpdate::Clean(AppState::Identity()); m_updates.Check(); }
        catch (Kit::Error const& e) { WriteLog(LogLevel::Error, L"Update check: " + e.Describe()); }
        catch (...) { WriteLog(LogLevel::Error, L"Update check: " + std::wstring(winrt::to_message())); }
        AppState::Log().Detail(L"Update check: " + (m_updates.failed ? L"no source answered" : m_updates.offered ? L"offered " + m_updates.offered->version : L"up to date"));
        co_await wil::resume_foreground(queue);

        m_updateBusy = false;
        m_nextCheck = GetTickCount64() + (m_updates.failed ? 30ull : 12ull * 60) * 60 * 1000;
        ShowOffer();
        if (m_checkAgain) { m_checkAgain = false; CheckForUpdatesAsync(); }
    }

    void MainWindow::ShowOffer()
    {
        if (!m_updates.offered)
        {
            m_shownVersion.clear();
            UpdateInfoBar().IsOpen(false);
            return;
        }
        // הודעה שנסגרה לא קופצת שוב על אותה גרסה
        auto const& update = *m_updates.offered;
        if (update.version == m_shownVersion) return;
        m_shownVersion = update.version;

        auto message = update.message.empty() ? Kit::Say(L"kit.version", { { L"version", Isolated(update.version) } }) : update.message;
        if (!update.whatsNew.empty()) message += L"\n" + update.whatsNew;
        UpdateInfoBar().Title(update.title.empty() ? Kit::Say(L"kit.update.title") : update.title);
        UpdateInfoBar().Message(message);
        UpdateInfoBar().Severity(update.critical ? InfoBarSeverity::Error : InfoBarSeverity::Informational);

        // כפתור נוסף, רק כשיש לו כיתוב וכתובת מאובטחת
        bool secure = false;
        bool link = !update.buttonText.empty() && !Kit::HostOf(update.buttonUrl, &secure).empty() && secure;
        if (link)
        {
            UpdateLinkButton().Content(box_value(update.buttonText));
            UpdateLinkButton().NavigateUri(winrt::Windows::Foundation::Uri(update.buttonUrl));
        }
        UpdateLinkButton().Visibility(link ? Visibility::Visible : Visibility::Collapsed);
        UpdateInfoBar().IsOpen(true);
    }

    void MainWindow::OnUpdateNowClicked(IInspectable const&, RoutedEventArgs const&)
    {
        WriteLog(LogLevel::Info, L"Update was requested.");
        InstallUpdateAsync();
    }

    winrt::fire_and_forget MainWindow::InstallUpdateAsync()
    {
        if (m_updateBusy || !m_updates.offered) co_return;
        auto lifetime = get_strong();
        auto queue = DispatcherQueue();
        m_updateBusy = true;
        UpdateActionButton().IsEnabled(false);
        UpdateInfoBar().IsClosable(false);
        UpdateProgress().IsIndeterminate(true);
        UpdateProgress().Visibility(Visibility::Visible);
        auto hash = m_updates.offered->sha256;
        // מי שהתוכנה אצלו רק ליד השעון לא יקבל פתאום חלון פתוח
        std::wstring arguments = IsWindowVisible(m_hwnd) ? L"" : L"/minimized=1";

        co_await winrt::resume_background();
        std::wstring failure;
        try
        {
            auto path = (Kit::InstallerUpdate::CreateDownloadFolder(AppState::Identity()) / AppState::Identity().file).wstring();
            int shown = -1;
            m_updates.Download(path, [&](double part) {
                if (int percent = (int)(part * 100); percent != shown)
                {
                    shown = percent;
                    queue.TryEnqueue([this, lifetime, part] { UpdateProgress().IsIndeterminate(false); UpdateProgress().Value(part); });
                }
            });
            Kit::InstallerUpdate::Launch(path, hash, arguments);
        }
        catch (Kit::Error const& e) { failure = e.key; WriteLog(LogLevel::Error, L"Update: " + e.Describe()); }
        catch (...) { failure = L"kit.net"; WriteLog(LogLevel::Error, L"Update: " + std::wstring(winrt::to_message())); }
        co_await wil::resume_foreground(queue);

        if (failure.empty())
        {
            WriteLog(LogLevel::Info, L"The installer started. Closing.");
            m_trayManager.RemoveTrayIcon();
            Application::Current().Exit();
            co_return;
        }
        m_updateBusy = false;
        UpdateProgress().Visibility(Visibility::Collapsed);
        UpdateActionButton().IsEnabled(true);
        UpdateInfoBar().IsClosable(true);
        UpdateInfoBar().Severity(InfoBarSeverity::Error);
        UpdateInfoBar().Message(Kit::Say(failure));
    }
}
