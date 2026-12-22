#include "pch.h"
#include "MainWindow.xaml.h"
#include "AppState.h"
#include "Elevation.h"
#include "AutoStartManager.h"
#include "resource.h"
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

    MainWindow::MainWindow()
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
                // בלי הרשאת מנהל אין מה לעשות ליד השעון
                if (!AppState::IsAdministrator() || !AutoStartManager::IsAutoStartEnabled())
                {
                    m_trayManager.RemoveTrayIcon();
                    PostQuitMessage(0);
                    return;
                }

                args.Handled(true);
                MinimizeToTray();
            });

        ToggleTitleTextBlock().Text(Kit::Say(L"app.limitToggleTitle"));
        ToggleDescTextBlock().Text(Kit::Say(L"app.limitToggleDesc"));

        AutoStartTitleTextBlock().Text(Kit::Say(L"app.autoStartTitle"));
        AutoStartDescTextBlock().Text(Kit::Say(L"app.autoStartDesc"));
        Automation::AutomationProperties::SetName(BatteryLimitToggle(), Kit::Say(L"app.limitToggleTitle"));
        Automation::AutomationProperties::SetName(AutoStartToggle(), Kit::Say(L"app.autoStartTitle"));

        ReportButtonTextBlock().Text(Kit::Say(L"app.reportDeviceTitle"));
        ReportMenuItem().Text(Kit::Say(L"app.reportDeviceTitle"));
        DontShowAgainMenuItem().Text(Kit::Say(L"app.dontShowAgainTitle"));

        ToolTipService::SetToolTip(ReportDropDownButton(), box_value(Kit::Say(L"app.reportDeviceTooltip")));

        m_isUpdatingUi = true;
        AutoStartToggle().IsOn(AutoStartManager::IsAutoStartEnabled());
        m_isUpdatingUi = false;

        UpdateSystemStatus();
        AttachShell();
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
        if (m_shell) m_shell->Used();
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
            SupportInfoBar().IsClosable(false);
            Button allow;
            allow.Content(box_value(Kit::Say(L"app.openAsAdmin")));
            allow.Click([this](IInspectable const&, RoutedEventArgs const&) { Elevation::RestartAsAdministrator(m_hwnd); });
            SupportInfoBar().ActionButton(allow);
            SupportInfoBar().IsOpen(true);

            BatteryLimitToggle().IsEnabled(false);
            AutoStartToggle().IsEnabled(false);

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

            bool is80 = (status == BatteryLimitState::Limit80);
            m_trayManager.SetState(is80, true);

            if (is80)
            {
                BatteryLimitToggle().IsOn(true);

                m_trayManager.UpdateTooltip(Kit::Say(L"tray.tooltipOptimized"));
            }
            else if (status == BatteryLimitState::Limit100)
            {
                BatteryLimitToggle().IsOn(false);

                m_trayManager.UpdateTooltip(Kit::Say(L"tray.tooltipFull"));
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

    void MainWindow::AttachShell()
    {
        Kit::ShellHost host;
        host.app = AppState::Identity();
        host.log = &AppState::Log();
        host.folder = AppState::Folder();
        host.title = Kit::Say(L"app.title");
        host.subtitle = Kit::Say(L"app.subtitle");
        host.choices = [] {
            return Kit::MenuChoices{ AppState::Number(L"AutoUpdate") != 0, AppState::Number(L"Beta") != 0, AppState::Number(L"DebugUntil"), AppState::Text(L"AutoTried") };
        };
        host.save = [](Kit::MenuChoices const& choices) {
            AppState::SetNumber(L"AutoUpdate", choices.autoUpdate);
            AppState::SetNumber(L"Beta", choices.beta);
            AppState::SetNumber(L"DebugUntil", choices.debugUntil);
            AppState::SetText(L"AutoTried", choices.autoTried);
        };
        host.refresh = [this] { UpdateSystemStatus(); };
        host.facts = [this] {
            auto status = m_batteryService.IsSupported() ? m_batteryService.GetCurrentStatus() : BatteryLimitState::Unsupported;
            auto yes = [](bool on) { return std::wstring(on ? L"yes" : L"no"); };
            return Kit::Texts::Values{
                { L"Model", GetSystemModelName() },
                { L"Limit", status == BatteryLimitState::Limit80 ? L"80" : status == BatteryLimitState::Limit100 ? L"100" : status == BatteryLimitState::Unknown ? L"unknown" : L"unsupported" },
                { L"Start with Windows", yes(AutoStartManager::IsAutoStartEnabled()) },
                { L"Automatic update", yes(AppState::Number(L"AutoUpdate") != 0) },
                { L"Trial versions", yes(AppState::Number(L"Beta") != 0) },
                { L"Language", Kit::Texts::Current().language },
            };
        };
        // מי שהתוכנה אצלו רק ליד השעון לא יקבל פתאום חלון פתוח
        host.installArguments = [this] { return std::wstring(IsWindowVisible(m_hwnd) ? L"" : L"/minimized=1"); };
        host.leaving = [this] { m_trayManager.RemoveTrayIcon(); };
        m_shell = Kit::Shell::Attach(*this, std::move(host));
    }
}
