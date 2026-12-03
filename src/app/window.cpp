#include "window.h"

#include <dwmapi.h>

#include <memory>

#include "account.h"
#include "app_state.h"
#include "check.h"
#include "jobs.h"
#include "json.h"
#include "play.h"
#include "resource.h"
#include "steam_option.h"
#include "ui_bridge.h"

namespace window {

namespace {

constexpr wchar_t WINDOW_CLASS[] = L"ResurvariumLauncher";
constexpr int WIDTH = 1080;
constexpr int HEIGHT = 640;
constexpr UINT_PTR TIMER_WATCH = 1;
constexpr UINT_PTR TIMER_SERVER = 2;
constexpr UINT_PTR TIMER_PRESENCE = 3;
constexpr UINT WATCH_MS = 2000;
constexpr UINT SERVER_MS = 60000;
constexpr UINT PRESENCE_MS = 15000;

void on_timer(WPARAM timer) {
    if (timer == TIMER_WATCH) {
        play::watch();
    } else if (timer == TIMER_SERVER) {
        check::refresh_server();
        account::refresh_profile();
    } else if (timer == TIMER_PRESENCE) {
        account::refresh_presence();
        account::send_join();
    }
}

void on_server(std::string* body) {
    std::unique_ptr<std::string> owner(body);
    app.server = *body;
    bool before = launcher_update_available();
    take_release(release::verify(*body, app.settings.release_sequence), *body);
    ui::send_server();
    if (launcher_update_available() != before) {
        ui::send_state();
    }
}

LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_SIZE:
            ui::resize();
            return 0;
        case WM_DPICHANGED: {
            auto* suggested = reinterpret_cast<RECT*>(lparam);
            SetWindowPos(handle, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_TIMER:
            on_timer(wparam);
            return 0;
        case WM_APP_CHECKED:
            check::apply(reinterpret_cast<check::Found*>(lparam));
            return 0;
        case WM_APP_SERVER:
            on_server(reinterpret_cast<std::string*>(lparam));
            return 0;
        case WM_APP_UPDATED:
            jobs::apply_launcher_update(reinterpret_cast<std::string*>(lparam));
            return 0;
        case WM_APP_LOGS:
            check::start();
            return 0;
        case WM_APP_PROGRESS: {
            std::unique_ptr<std::string> progress(reinterpret_cast<std::string*>(lparam));
            ui::post(*progress);
            return 0;
        }
        case WM_APP_JOB:
            jobs::apply(reinterpret_cast<jobs::Done*>(lparam));
            return 0;
        case WM_APP_STEAM: {  // the Steam connection's change ended: kept only when Steam's files took it
            std::unique_ptr<std::string> error(reinterpret_cast<std::string*>(lparam));
            app.steam_busy = false;
            app.steam_error = *error;
            if (error->empty()) {
                app.settings.steam = app.steam_wanted;
                settings::save(app.settings);
            }
            ui::send_state();
            return 0;
        }
        case WM_APP_ACCOUNT:
            account::apply(reinterpret_cast<account::Reply*>(lparam));
            return 0;
        case WM_APP_JOIN: {
            std::unique_ptr<std::string> secret(reinterpret_cast<std::string*>(lparam));
            account::join(*secret);
            return 0;
        }
        case WM_DESTROY:
            app.cancel = true;  // a job stops at its next safe point; staged files stay for the next start
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(handle, message, wparam, lparam);
    }
}

}  // namespace

HWND create(HINSTANCE instance, int show) {
    WNDCLASSEXW window_class{sizeof(window_class)};
    window_class.lpfnWndProc = procedure;
    window_class.hInstance = instance;
    window_class.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    window_class.hIconSm = window_class.hIcon;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = CreateSolidBrush(RGB(16, 14, 11));
    window_class.lpszClassName = WINDOW_CLASS;
    RegisterClassExW(&window_class);
    UINT dpi = GetDpiForSystem();
    int width = MulDiv(WIDTH, static_cast<int>(dpi), 96);
    int height = MulDiv(HEIGHT, static_cast<int>(dpi), 96);
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int left = work.left + (work.right - work.left - width) / 2;
    int top = work.top + (work.bottom - work.top - height) / 2;
    HWND handle = CreateWindowExW(WS_EX_APPWINDOW, WINDOW_CLASS, L"Resurvarium", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                                  left, top, width, height, nullptr, nullptr, instance, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(handle, 20, &dark, sizeof(dark));  // DWMWA_USE_IMMERSIVE_DARK_MODE
    int corners = 2;
    DwmSetWindowAttribute(handle, 33, &corners, sizeof(corners));  // DWMWA_WINDOW_CORNER_PREFERENCE: round
    MARGINS shadow = {1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(handle, &shadow);  // the system's shadow around a borderless window
    ShowWindow(handle, show);
    UpdateWindow(handle);
    SetTimer(handle, TIMER_WATCH, WATCH_MS, nullptr);
    SetTimer(handle, TIMER_SERVER, SERVER_MS, nullptr);
    SetTimer(handle, TIMER_PRESENCE, PRESENCE_MS, nullptr);
    return handle;
}

bool show_running() {
    HWND running = FindWindowW(WINDOW_CLASS, nullptr);
    if (!running) {
        return false;
    }
    ShowWindow(running, SW_SHOW);
    ShowWindow(running, SW_RESTORE);
    SetForegroundWindow(running);
    return true;
}

}  // namespace window

update::Report progress_reporter(HWND window) {
    constexpr ULONGLONG INTERVAL_MS = 250;
    auto last = std::make_shared<ULONGLONG>(0);
    auto last_stage = std::make_shared<std::string>();
    return [window, last, last_stage](const char* stage, long long done, long long total) {
        bool new_stage = *last_stage != stage;
        if (!new_stage && done != total && GetTickCount64() - *last < INTERVAL_MS) {
            return;
        }
        *last = GetTickCount64();
        *last_stage = stage;
        deliver(window, WM_APP_PROGRESS,
                new std::string("{\"type\":\"progress\",\"stage\":" + json::quote(stage) + ",\"done\":" +
                                std::to_string(done) + ",\"total\":" + std::to_string(total) + "}"));
    };
}
