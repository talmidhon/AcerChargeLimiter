#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "AppState.h"
#include "Elevation.h"

#if __has_include("App.g.cpp")
#include "App.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::AcerChargeLimiter::implementation
{
    struct EnumWindowData {
        HWND hwnd{ nullptr };
    };

    static BOOL CALLBACK EnumInstanceWindowsProc(HWND hwnd, LPARAM lParam) {
        if (GetPropW(hwnd, AppState::WindowMark().c_str()) == (HANDLE)1) {
            auto pData = reinterpret_cast<EnumWindowData*>(lParam);
            pData->hwnd = hwnd;
            return FALSE;
        }
        return TRUE;
    }

    static HWND FindExistingInstanceWindow() {
        EnumWindowData data;
        EnumWindows(EnumInstanceWindowsProc, reinterpret_cast<LPARAM>(&data));
        return data.hwnd;
    }

    App::App()
    {
        if (AppState::TestDark()) RequestedTheme(ApplicationTheme::Dark);
#if defined _DEBUG && !defined DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
            {
                if (IsDebuggerPresent())
                {
                    auto errorMessage = e.Message();
                    __debugbreak();
                }
            });
#endif
    }

    void App::OnLaunched([[maybe_unused]] LaunchActivatedEventArgs const& e)
    {
        Kit::Texts::Use(AppState::TestLanguage());

        if (!Elevation::TakeInstance())
        {
            WriteLog(LogLevel::Info, L"An instance is already running. Requesting existing instance to restore window...");

            UINT wmShowApp = RegisterWindowMessageW(L"AcerChargeLimiter_ShowAppWindow");

            HWND existingHwnd = FindExistingInstanceWindow();

            if (existingHwnd)
            {
                DWORD processId = 0;
                GetWindowThreadProcessId(existingHwnd, &processId);
                if (processId != 0)
                {
                    AllowSetForegroundWindow(processId);
                }

                SendNotifyMessageW(existingHwnd, wmShowApp, 0, 0);
            }

            Exit();
            return;
        }

        // בלי אישור מנהל החלון נפתח בכל זאת, ומסביר מה חסר
        const bool administrator = AppState::IsAdministrator();
        if (!administrator) Elevation::RestartAsAdministrator();

        Kit::Shell::UseLook();
        window = make<MainWindow>();

        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        bool startMinimized = false;

        if (argv) {
            for (int i = 1; i < argc; ++i) {
                if (wcscmp(argv[i], L"--minimized") == 0) {
                    startMinimized = true;
                    break;
                }
            }
            LocalFree(argv);
        }

        if (!startMinimized || !administrator) {
            window.Activate();
        }
    }
}