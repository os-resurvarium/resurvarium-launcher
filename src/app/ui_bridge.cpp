#include "ui_bridge.h"

#include <algorithm>

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>

#include <thread>

#include "WebView2.h"
#include "../core.h"
#include "account.h"
#include "app_state.h"
#include "check.h"
#include "game.h"
#include "jobs.h"
#include "json.h"
#include "owned.h"
#include "play.h"
#include "resources.h"
#include "self_install.h"
#include "steam_option.h"
#include "window.h"

namespace fs = std::filesystem;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace ui {

namespace {

constexpr wchar_t ORIGIN[] = L"https://app.resurvarium/";

// Used and released on the window's thread only.
struct View {
    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> page;
};
View view;

void open_url(const std::string& url) {
    if (url.rfind("https://", 0) == 0 && url.find_first_of("\"\r\n ") == std::string::npos) {
        ShellExecuteW(app.window, L"open", core::widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

fs::path choose_folder(const wchar_t* title) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return {};
    }
    dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title);
    ComPtr<IShellItem> item;
    if (FAILED(dialog->Show(app.window)) || FAILED(dialog->GetResult(&item))) {
        return {};
    }
    PWSTR chosen = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &chosen))) {
        return {};
    }
    fs::path folder = chosen;
    CoTaskMemFree(chosen);
    return folder;
}

void pick_source() {
    fs::path folder = choose_folder(L"Survarium");
    if (folder.empty()) {
        return;
    }
    if (!game::has_game(folder) && game::has_game(folder.parent_path())) {
        folder = folder.parent_path();  // they picked the inner "game" folder
    }
    if (!game::has_game(folder)) {
        MessageBoxW(app.window, L"Survarium was not found in this folder. Choose the folder that holds launcher.cfg.",
                    L"Resurvarium", MB_ICONWARNING);
        return;
    }
    app.settings.game_path = core::narrow(folder.wstring());
    settings::save(app.settings);
    check::start();
}

// An empty folder is used as it is, else a Survarium folder inside it.
void propose_move(const relocation::Plan& plan);

void pick_place() {
    fs::path chosen = choose_folder(L"Where should the launcher keep its game folder?");
    if (chosen.empty()) {
        return;
    }
    std::error_code error;
    bool empty = fs::is_empty(chosen, error) && !error;
    fs::path target = relocation::target_of(chosen, empty);
    if (!app.pending.claimed) {
        app.settings.install_path = core::narrow(target.wstring());  // nothing set up yet
        settings::save(app.settings);
        check::start();
        return;
    }
    propose_move(jobs::plan_move(chosen));
}

// A game folder exists: nothing moves before the page has said what the move does and the player has agreed.
void propose_move(const relocation::Plan& plan) {
    ui::post("{\"type\":\"move_plan\",\"to\":" + json::quote(core::narrow(plan.target.wstring())) +
             ",\"from\":" + json::quote(core::narrow(app.folder.wstring())) +
             ",\"source\":" + json::quote(core::narrow(app.source.wstring())) +
             ",\"refusal\":" + json::quote(plan.refusal) + ",\"linked\":" + (plan.linked ? "true" : "false") +
             ",\"copy_bytes\":" + std::to_string(plan.copy_bytes) +
             ",\"needed_bytes\":" + std::to_string(plan.needed_bytes) +
             ",\"free_bytes\":" + std::to_string(plan.free_bytes) + "}");
}

// The Steam connection's checkbox (steam_option.h), asked on the page first. Without Steam and the game it is only the
// setting; with them Steam closes for the change, which can take a minute, so it runs beside the window, which gets the
// outcome as WM_APP_STEAM and keeps the setting only then.
void steam_connect(bool on) {
    app.steam_error.clear();
    if (!app.steam_available) {
        app.settings.steam = on;
        settings::save(app.settings);
        send_state();
        return;
    }
    app.steam_busy = true;
    app.steam_wanted = on;
    send_state();
    // the installed launcher, the one Steam finds again after updates; this exe only when none is installed
    fs::path launcher = self_install::installed_exe(self_install::standard());
    std::error_code error;
    if (!fs::exists(launcher, error)) {
        wchar_t exe[MAX_PATH * 4] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
        launcher = exe;
    }
    HWND window = app.window;
    fs::path remembered_file = settings::data_folder() / L"steam_own_options.txt";
    std::thread([window, launcher, on, remembered_file] {
        steam_option::Remembered remembered = steam_option::load_remembered(remembered_file);
        Result done = steam_option::connect(on, launcher, remembered);
        steam_option::save_remembered(remembered_file, remembered);
        log_line(std::string("Steam connection ") + (on ? "on" : "off") + ": " + (done.ok ? "done" : done.detail));
        deliver(window, WM_APP_STEAM, new std::string(done.ok ? "" : done.problem));
    }).detach();
}

void save_settings(const std::string& message) {
    std::string voice = json::string_field(message, "voice", app.settings.voice);
    if (settings::valid_voice(voice)) {  // it reaches the game's command line and two settings files
        app.settings.voice = voice;
    }
    app.settings.hide = json::bool_field(message, "hide", app.settings.hide);
    bool was_on = app.settings.visual_patch;
    app.settings.visual_patch = json::bool_field(message, "visual_patch", app.settings.visual_patch);
    std::string entry = json::string_field(message, "entry", fixed_entry().empty() ? "auto" : fixed_entry());
    bool listed = std::any_of(app.entries.begin(), app.entries.end(), [&](const entries::Entry& known) {
        return known.name == entry;
    });
    bool entry_changed = (entry == "auto" || listed) && entry != (fixed_entry().empty() ? "auto" : fixed_entry());
    if (entry_changed) {
        app.settings.entry = entry;
        if (!entries::custom_server(connection_choice(), app.entries)) {
            app.settings.server = DEFAULT_SERVER;  // a `server =` line that named an entry: the setting replaces it
        }
        app.check_connection = true;
    }
    std::string language = json::string_field(message, "ui_lang", app.settings.ui_lang);
    app.settings.ui_lang = language == "en" || language == "ru" || language == "uk" ? language : "";
    settings::save(app.settings);
    if (app.settings.visual_patch != was_on && !app.game) {
        check::start(app.settings.visual_patch);  // prove the new choice now, not at Play
    } else if (entry_changed && !app.game) {
        check::start();  // the new way in is measured now, and the page shows it
    }
}

// A check first (only changed files are hashed), then the job on what it found.
void prepare_folder() {
    if (app.game || app.checking || !app.job.empty()) {
        return;
    }
    app.start_job_after_check = true;
    check::start();
}

void on_message(const std::string& message) {
    std::string command = json::string_field(message, "cmd");
    bool idle = app.job.empty() && !app.game;
    if (command == "ready") {
        send_state();
        send_server();
        send_account();
    } else if (command == "drag") {
        ReleaseCapture();
        SendMessageW(app.window, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    } else if (command == "minimize") {
        ShowWindow(app.window, SW_MINIMIZE);
    } else if (command == "close") {
        DestroyWindow(app.window);
    } else if (command == "open_url") {
        open_url(json::string_field(message, "url"));
    } else if (command == "play") {
        play::start();
    } else if (command == "close_stuck") {
        play::close_stuck();
    } else if (command == "pick_folder" && idle) {
        pick_source();
    } else if (command == "pick_place" && idle) {
        pick_place();
    } else if (command == "join_confirm" || command == "join_cancel") {
        account::answer_join(command == "join_confirm");
    } else if (command == "move_cancel") {
        app.planned_move.clear();  // the player said no: a later confirm (from anything) has no place to go
    } else if (command == "move_confirm" && idle) {
        jobs::confirm_move();
    } else if (command == "prepare" && (app.phase == "setup" || app.phase == "update")) {
        prepare_folder();
    } else if (command == "rebuild" && idle && !app.source.empty()) {
        // beside the folder it is built from links work again: asked like any move
        propose_move(jobs::plan_move_to(owned::default_folder(app.source)));
    } else if (command == "repair" && idle && app.pending.claimed) {
        jobs::start("repair");
    } else if (command == "cancel") {
        jobs::cancel();
    } else if (command == "players") {
        account::ask_players();
    } else if (command == "open_logs") {
        ShellExecuteW(app.window, L"open", logs_folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (command == "recheck" && idle) {
        check::start();
    } else if (command == "check_connection" && idle) {
        app.check_connection = true;
        check::start();
    } else if (command == "steam_connect" && !app.steam_busy && !app.game && !app.started_by_steam) {
        steam_connect(json::bool_field(message, "on", app.settings.steam));
    } else if (command == "save") {
        save_settings(message);
    } else if (command == "update_mods" && idle) {
        check::start(true);
    } else if (command == "update_launcher") {  // a game-folder job never holds it back (jobs::update_launcher)
        jobs::update_launcher();
    } else if (command == "refresh") {
        check::refresh_server();
    } else if (command == "sign_in" && !app.signing_in) {
        account::sign_in(json::string_field(message, "email"), json::string_field(message, "password"));
    } else if (command == "sign_out") {
        account::sign_out();
    }
}

void respond(ICoreWebView2WebResourceRequestedEventArgs* args, std::string_view bytes, const std::wstring& headers) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
    ComPtr<ICoreWebView2WebResourceResponse> response;
    view.environment->CreateWebResourceResponse(stream.Get(), 200, L"OK", headers.c_str(), &response);
    args->put_Response(response.Get());
}

// Only this exe's resources and the player's own game files: nothing else is ever loaded.
void serve(ICoreWebView2WebResourceRequestedEventArgs* args) {
    ComPtr<ICoreWebView2WebResourceRequest> request;
    args->get_Request(&request);
    LPWSTR uri = nullptr;
    request->get_Uri(&uri);
    std::wstring path = uri ? uri : L"";
    CoTaskMemFree(uri);
    path = path.rfind(ORIGIN, 0) == 0 ? path.substr(wcslen(ORIGIN)) : L"";
    path = path.substr(0, path.find_first_of(L"?#"));
    std::string game_path = core::narrow(path.rfind(L"game/", 0) == 0 ? path.substr(5) : L"");
    if (app.index && archive::allowed(game_path)) {
        std::string bytes = app.index->read(game_path);
        if (!bytes.empty()) {
            bool png = game_path.size() > 4 && game_path.substr(game_path.size() - 4) == ".png";
            respond(args, bytes, png ? L"Content-Type: image/png" : L"Content-Type: application/octet-stream");
            return;
        }
    }
    std::string_view bytes;
    const wchar_t* type = nullptr;
    if (resources::page(path, bytes, type)) {
        respond(args, bytes, std::wstring(L"Content-Type: ") + type);
        return;
    }
    ComPtr<ICoreWebView2WebResourceResponse> response;
    view.environment->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"", &response);
    args->put_Response(response.Get());
}

void setup_view() {
    ComPtr<ICoreWebView2Settings> view_settings;
    view.page->get_Settings(&view_settings);
    bool developer = GetEnvironmentVariableW(L"RESURV_DEVTOOLS", nullptr, 0) > 0;
    view_settings->put_AreDevToolsEnabled(developer);
    view_settings->put_AreDefaultContextMenusEnabled(developer);
    view_settings->put_IsStatusBarEnabled(FALSE);
    view_settings->put_IsZoomControlEnabled(FALSE);
    ComPtr<ICoreWebView2Settings3> keys;
    if (SUCCEEDED(view_settings.As(&keys))) {
        keys->put_AreBrowserAcceleratorKeysEnabled(developer);
    }
    ComPtr<ICoreWebView2Controller2> colours;
    if (SUCCEEDED(view.controller.As(&colours))) {
        colours->put_DefaultBackgroundColor({255, 16, 14, 11});  // no white flash at start
    }
    std::wstring filter = std::wstring(ORIGIN) + L"*";
    view.page->AddWebResourceRequestedFilter(filter.c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    auto on_request = [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) {
        serve(args);
        return S_OK;
    };
    view.page->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(on_request).Get(),
                                        nullptr);
    // a link opens in the player's browser, never in here
    auto on_navigation = [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
        LPWSTR uri = nullptr;
        args->get_Uri(&uri);
        bool ours = uri && std::wstring(uri).rfind(ORIGIN, 0) == 0;
        CoTaskMemFree(uri);
        args->put_Cancel(!ours);
        return S_OK;
    };
    view.page->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(on_navigation).Get(),
                                      nullptr);
    auto on_new_window = [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
        args->put_Handled(TRUE);
        return S_OK;
    };
    view.page->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(on_new_window).Get(),
                                      nullptr);
    auto on_message_received = [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) {
        LPWSTR message = nullptr;
        args->get_WebMessageAsJson(&message);
        if (message) {
            on_message(core::narrow(message));
        }
        CoTaskMemFree(message);
        return S_OK;
    };
    view.page->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(on_message_received).Get(),
                                      nullptr);
    std::wstring start = std::wstring(ORIGIN) + L"index.html";
    view.page->Navigate(start.c_str());
}

HRESULT on_controller(HRESULT done, ICoreWebView2Controller* controller) {
    if (FAILED(done) || !controller) {
        return done;
    }
    view.controller = controller;
    view.controller->get_CoreWebView2(&view.page);
    resize();
    setup_view();
    check::start();
    return S_OK;
}

HRESULT on_environment(HRESULT result, ICoreWebView2Environment* environment) {
    if (FAILED(result) || !environment) {
        return result;
    }
    view.environment = environment;
    return environment->CreateCoreWebView2Controller(
        app.window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(on_controller).Get());
}

}  // namespace

void create_view() {
    // RivaTuner's overlay crashes WebView2 once WebGL uses the GPU; software drawing is enough for one still picture
    SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", L"--disable-gpu --enable-unsafe-swiftshader");
    std::wstring user_data = (settings::data_folder() / L"webview").wstring();
    HRESULT created = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, user_data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(on_environment).Get());
    if (FAILED(created)) {
        // shortcut: no WebView2 runtime (old Windows 10, Wine) gets a message, until a native fallback exists
        MessageBoxW(nullptr,
                    L"The Resurvarium launcher needs Microsoft Edge WebView2, which is part of Windows 10 and 11.\n"
                    L"It opens the download page now. On Linux, use the start script from the project's website instead.",
                    L"Resurvarium", MB_ICONWARNING);
        ShellExecuteW(nullptr, L"open", L"https://developer.microsoft.com/microsoft-edge/webview2/", nullptr, nullptr,
                      SW_SHOWNORMAL);
        PostQuitMessage(1);
    }
}

void resize() {
    if (view.controller) {
        RECT bounds;
        GetClientRect(app.window, &bounds);
        view.controller->put_Bounds(bounds);
    }
}

void post(const std::string& message) {
    if (view.page) {
        view.page->PostWebMessageAsJson(core::widen(message).c_str());
    }
}

void send_state() {
    post(state_json());
}

void send_server() {
    post(json::text_message("server", "data", app.server));
}

void send_account() {
    std::string email = app.settings.token.empty() ? "" : app.settings.email;
    std::string profile = app.profile.empty() ? std::string("null") : json::quote(app.profile);  // text: the page parses it
    post("{\"type\":\"account\",\"email\":" + json::quote(email) + ",\"profile\":" + profile +
         ",\"error\":" + json::quote(app.account_error) + ",\"busy\":" + (app.signing_in ? "true" : "false") + "}");
}

}  // namespace ui
