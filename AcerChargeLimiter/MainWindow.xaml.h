#pragma once
#include "pch.h"
#include "MainWindow.g.h"
#include "AcerBatteryService.h"
#include "TrayManager.h"
#include "AppState.h"
#include "Kit/Native/KitUpdate.h"

namespace winrt::AcerChargeLimiter::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();
        ~MainWindow();

        void OnBatteryLimitToggled(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnAutoStartToggled(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnGithubClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnMitmachimClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnUpdateNowClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnReportCompatibilityClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnDontShowAgainClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnSupportInfoBarClosed(winrt::Microsoft::UI::Xaml::Controls::InfoBar const& sender, winrt::Windows::Foundation::IInspectable const& args);

        void OnMenuClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnMenuOpening(winrt::Windows::Foundation::IInspectable const& sender, winrt::Windows::Foundation::IInspectable const& e);
        void OnRefreshClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnAutoUpdateClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        winrt::fire_and_forget OnBetaClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnDebugClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        winrt::fire_and_forget OnFaultReportClicked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);

        void RecreateTrayIcon();
        void RestoreFromTray();

    private:
        void UpdateSystemStatus();
        void MinimizeToTray();
        void InitializeMenu();
        void StartUpdates();
        void OnTimer();
        void ShowOffer();
        winrt::fire_and_forget CheckForUpdatesAsync();
        winrt::fire_and_forget InstallUpdateAsync();
        winrt::Microsoft::UI::Xaml::Controls::ContentDialog NewDialog(std::wstring const& title, std::wstring const& text);

        std::wstring GetSystemModelName();
        bool IsInternetAvailable();

        static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

        AcerBatteryService m_batteryService;
        TrayManager m_trayManager;
        HWND m_hwnd{ nullptr };
        HICON m_hIconBig{ nullptr };
        HICON m_hIconSmall{ nullptr };
        bool m_isUpdatingUi{ false };

        winrt::Microsoft::UI::Xaml::FlowDirection m_direction{ winrt::Microsoft::UI::Xaml::FlowDirection::LeftToRight };
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer m_timer{ nullptr };
        Kit::UpdateService m_updates;
        // m_updates נגיש רק לפעולה אחת בכל רגע: בדיקה או התקנה
        bool m_updateBusy{ false };
        bool m_checkAgain{ false };
        std::wstring m_shownVersion;
        ULONGLONG m_nextCheck{ 0 };
        ULONGLONG m_lastUse{ 0 };
    };
}

namespace winrt::AcerChargeLimiter::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}