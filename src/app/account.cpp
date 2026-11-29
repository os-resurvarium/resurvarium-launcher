#include "account.h"

#include <ctime>
#include <memory>
#include <thread>

#include "../core.h"
#include "app_state.h"
#include "discord.h"
#include "json.h"
#include "net.h"
#include "play.h"
#include "ui_bridge.h"
#include "window.h"

namespace account {

struct Reply {
    std::string call;  // login, profile, logout, presence, players, join, started
    std::string email;
    int status = 0;
    std::string body;
};

namespace {

constexpr ULONGLONG JOIN_MS = 180000;  // a Join is tried this long while the game starts and signs in

void call(const std::string& name, const std::string& email, const std::string& body) {
    std::string site = app.settings.site;
    HWND window = app.window;
    std::thread([name, email, body, site, window] {
        auto* reply = new Reply{name, email};
        reply->body = net::post_json(core::widen(site), core::widen("/launcher/" + name), body, reply->status);
        deliver(window, WM_APP_ACCOUNT, reply);
    }).detach();
}

std::string token_body() {
    return "{\"email\":" + json::quote(app.settings.email) + ",\"token\":" + json::quote(app.settings.token) + "}";
}

std::string token_body_with(const std::string& extra) {
    std::string body = token_body();
    body.pop_back();
    return body + "," + extra + "}";
}

void forget() {
    app.settings.token.clear();
    app.profile.clear();
    settings::save(app.settings);
}

// Discord's minimum and maximum text length; anything else makes it refuse the whole status
bool discord_text(const std::string& text) {
    return text.size() >= 2 && text.size() <= 128;
}

// Type 5 shows a ranked match as "Competing"; Discord counts down to `end` itself.
std::string activity(const std::string& presence) {
    std::string build = json::string_field(app.server, "build", "0.69d");
    std::string assets = "\"large_image\":\"logo\",\"large_text\":" + json::quote("Resurvarium v" + build);
    long long faction = json::int_field(presence, "faction", 0);
    std::string faction_name = json::string_field(presence, "faction_name");
    if (faction >= 1 && faction <= 4 && discord_text(faction_name)) {
        assets += ",\"small_image\":\"faction_" + std::to_string(faction) + "\",\"small_text\":" + json::quote(faction_name);
    }
    bool in_match = json::value_at(presence, "map") != std::string::npos;  // match null: the lobby
    std::string party_id = json::string_field(presence, "id");                // party null: the game is still starting
    std::string details = party_id.empty() ? "Starting the game" : "In the lobby";
    std::string state;
    std::string extra;
    if (in_match) {
        std::string mode = json::string_field(presence, "mode");
        details = discord_text(mode) ? mode : "In a match";
        state = json::string_field(presence, "map");
        long long now = static_cast<long long>(time(nullptr));
        long long left = json::int_field(presence, "left", -1);
        long long elapsed = json::int_field(presence, "elapsed", -1);
        if (left >= 0) {
            extra += ",\"timestamps\":{\"end\":" + std::to_string(now + left) + "}";
        } else if (elapsed >= 0) {
            extra += ",\"timestamps\":{\"start\":" + std::to_string(now - elapsed) + "}";
        }
        if (json::bool_field(presence, "ranked", false)) {
            extra += ",\"type\":5";
        }
    }
    long long size = json::int_field(presence, "size", 0);
    long long most = json::int_field(presence, "max", 0);
    if (!party_id.empty() && size >= 1 && most >= size) {
        if (!in_match) {
            state = size > 1 ? "In a squad" : "Solo";
        }
        extra += ",\"party\":{\"id\":" + json::quote(party_id) + ",\"size\":[" + std::to_string(size) + "," +
                 std::to_string(most) + "]}";
        std::string secret = json::string_field(presence, "secret");
        if (!secret.empty()) {
            extra += ",\"secrets\":{\"join\":" + json::quote(secret) + "}";
        }
    }
    std::string out = "{\"assets\":{" + assets + "},\"details\":" + json::quote(details);
    if (discord_text(state)) {
        out += ",\"state\":" + json::quote(state);
    }
    return out + extra + "}";
}

bool answered(const Reply& reply) {
    return reply.status == 200 && !reply.body.empty() && reply.body[0] == '{';
}

}  // namespace

void apply(Reply* reply) {
    std::unique_ptr<Reply> owner(reply);
    if (reply->call == "presence") {  // nothing for the interface; a game that ended meanwhile keeps its status cleared
        static std::string last_problem;  // logged once per change, not at every refresh
        std::string problem = !app.game        ? "the game is not running"
                              : answered(*reply) ? ""
                                                 : "the server answered HTTP " + std::to_string(reply->status);
        if (problem != last_problem) {
            last_problem = problem;
            log_line(problem.empty() ? "presence: the server answered" : "presence not used: " + problem);
        }
        if (problem.empty()) {
            discord::set(activity(reply->body));
        }
        return;
    }
    if (reply->call == "players") {  // the Players tab: the server's list as it is, null when it did not answer
        ui::post(json::text_message("players", "data", answered(*reply) ? reply->body : std::string()));
        return;
    }
    if (reply->call == "join") {  // sent, or never will be (expired, squad full, blocked): only "offline" is retried
        if (json::string_field(reply->body, "error") != "offline") {
            app.join_secret.clear();
        }
        return;
    }
    if (reply->call == "started") {
        if (reply->status != 200 && reply->status != 404) {
            log_line("release report: the server answered HTTP " + std::to_string(reply->status));
        }
        return;
    }
    std::string error = json::string_field(reply->body, "error");
    if (reply->call == "login") {
        app.signing_in = false;
        std::string token = json::string_field(reply->body, "token");
        if (answered(*reply) && !token.empty()) {
            app.settings.email = reply->email;
            app.settings.token = token;
            app.account_error.clear();
            settings::save(app.settings);
            refresh_profile();
        } else {
            app.account_error = reply->status == 403 && !error.empty() ? error : "server";
        }
    } else if (reply->call == "profile" && reply->email == app.settings.email && !app.settings.token.empty()) {
        if (answered(*reply)) {
            app.profile = reply->body;
        } else if (reply->status == 403) {  // signed out elsewhere (new password, ban): sign in again
            app.account_error = error == "banned" ? error : "expired";
            forget();
        }  // the server not reachable: the last card stays
    }
    ui::send_account();
}

void sign_in(const std::string& email, std::string password) {
    std::string address = email.substr(0, 254);
    app.signing_in = true;
    app.account_error.clear();
    ui::send_account();
    std::string body = "{\"email\":" + json::quote(address) + ",\"password\":" + json::quote(password) + "}";
    call("login", address, body);
    SecureZeroMemory(password.data(), password.size());
    SecureZeroMemory(body.data(), body.size());
}

void sign_out() {
    if (!app.settings.token.empty()) {  // the server forgets the token too; nothing waits for its answer
        call("logout", app.settings.email, token_body());
    }
    forget();
    app.account_error.clear();
    ui::send_account();
}

void refresh_profile() {
    if (!app.settings.token.empty()) {
        call("profile", app.settings.email, token_body());
    }
}

void refresh_presence() {
    if (app.game && !app.settings.token.empty()) {
        call("presence", app.settings.email, token_body());
    }
}

void ask_players() {
    if (!app.settings.token.empty()) {
        call("players", app.settings.email, token_body());
    }
}

void join(const std::string& secret) {
    app.join_secret = secret;
    app.join_until = GetTickCount64() + JOIN_MS;
    if (app.game) {
        send_join();  // the game runs: the invitation reaches it there
        return;
    }
    // nothing starts before the player said yes on the page (join_confirm); no answer lets the secret expire
    app.join_asked = true;
    ShowWindow(app.window, SW_SHOW);
    SetForegroundWindow(app.window);
    ui::post("{\"type\":\"join_ask\"}");
}

void answer_join(bool yes) {
    if (!app.join_asked) {
        return;  // only an asked Join is answered
    }
    app.join_asked = false;
    if (!yes) {
        app.join_secret.clear();
        return;
    }
    app.join_until = GetTickCount64() + JOIN_MS;
    play::start();  // only when ready; otherwise the window shows why
    send_join();
}

void send_join() {
    if (app.join_asked) {
        return;  // not before the player's yes
    }
    if (app.join_secret.empty() || GetTickCount64() > app.join_until || app.settings.token.empty()) {
        app.join_secret.clear();
        return;
    }
    call("join", app.settings.email, token_body_with("\"secret\":" + json::quote(app.join_secret)));
}

void report_start(long long release) {
    if (!app.settings.token.empty()) {
        call("started", app.settings.email, token_body_with("\"sequence\":" + std::to_string(release)));
    }
}

void clear_presence() {
    discord::set("");
}

}  // namespace account
