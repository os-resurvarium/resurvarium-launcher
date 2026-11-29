// The launcher's settings file (launcher.cfg) and its changes to the game's user.cfg, in a scratch LOCALAPPDATA:
// never the player's own.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "../../src/app/disk.h"
#include "../../src/app/game.h"
#include "../../src/app/json.h"
#include "../../src/app/kept.h"
#include "../../src/app/release.h"
#include "../../src/app/runtime_files.h"
#include "../../src/app/settings.h"
#include "../../src/common.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << data;
}

bool has_line(const std::string& text, const std::string& start) {
    return text.rfind(start, 0) == 0 || text.find("\n" + start) != std::string::npos;
}

void saved_endpoints(const fs::path& config) {
    settings::Settings values;
    settings::save(values);
    std::string text = core::read_file(config);
    expect(!has_line(text, "server =") && !has_line(text, "site ="), "the build's default site and server are not saved");

    values.server = "test.example.org:65000";
    values.site = "test.example.org";
    settings::save(values);
    text = core::read_file(config);
    settings::Settings read_back = settings::load();
    expect(has_line(text, "server = test.example.org:65000") && has_line(text, "site = test.example.org") &&
               read_back.server == values.server && read_back.site == values.site,
           "a chosen site and server are saved and read back");
}

void old_defaults_dropped(const fs::path& config) {
    if (DEFAULT_SITE[0] == '\0' || DEFAULT_SERVER[0] == '\0') {
        std::printf("skip a launcher.cfg holding the defaults: this build has none\n");
        return;
    }
    write(config, std::string("# an older launcher's file\nvoice = auto\nserver = ") + DEFAULT_SERVER + "\nsite = " +
                      DEFAULT_SITE + "\nrelease_sequence = 42\n");
    settings::Settings values = settings::load();
    std::string text = core::read_file(config);
    expect(values.server == DEFAULT_SERVER && values.site == DEFAULT_SITE && values.release_sequence == 42,
           "an older launcher.cfg with the defaults reads as before");
    expect(!has_line(text, "server =") && !has_line(text, "site =") && has_line(text, "release_sequence = 42"),
           "... and loses them, keeping the rest");
}

void checked_values(const fs::path& config) {
    expect(settings::valid_voice("auto") && settings::valid_voice("russian") && settings::valid_voice("turkish") &&
               !settings::valid_voice("english & calc") && !settings::valid_voice("") && !settings::valid_voice("Russian"),
           "voice: auto or one of the game's ten languages");
    expect(settings::valid_server("play.example.org:65000") && settings::valid_server("127.0.0.1:65000") &&
               !settings::valid_server("play.example.org") && !settings::valid_server("a.org:0") &&
               !settings::valid_server("a.org:70000") && !settings::valid_server("a.org:65000 -console") &&
               !settings::valid_server("a&calc:1") && !settings::valid_server(":65000"),
           "server: host:port only");
    expect(settings::valid_site("example.org") && !settings::valid_site("example.org/path") &&
               !settings::valid_site("example.org:443") && !settings::valid_site(""),
           "site: a host name only");

    write(config, "voice = english & calc\nserver = a.org:65000 & calc\nsite = evil.example/x\n");
    settings::Settings values = settings::load();
    expect(values.voice == "auto" && values.server == DEFAULT_SERVER && values.site == DEFAULT_SITE,
           "launcher.cfg: a bad voice, server or site is not taken");
    write(config, "voice = polish\nserver = test.example.org:1\nsite = test.example.org\n");
    values = settings::load();
    expect(values.voice == "polish" && values.server == "test.example.org:1" && values.site == "test.example.org",
           "launcher.cfg: good values are taken");
}

void crash_safe_writes(const fs::path& root, const fs::path& config) {
    settings::Settings values;
    values.release_sequence = 7;
    expect(settings::save(values).ok && settings::load().release_sequence == 7 &&
               !fs::exists(config.wstring() + L".resurvarium-new"),
           "settings are saved whole through a temporary file");

    SetFileAttributesW(config.c_str(), FILE_ATTRIBUTE_READONLY);
    values.release_sequence = 8;
    Result refused = settings::save(values);
    SetFileAttributesW(config.c_str(), FILE_ATTRIBUTE_NORMAL);
    expect(!refused.ok && settings::load().release_sequence == 7, "a save that cannot replace the file says so and keeps it");

    fs::path victim = root / L"victim.txt";
    fs::path target = root / L"target.txt";
    write(victim, "not ours");
    CreateHardLinkW((target.wstring() + L".resurvarium-new").c_str(), victim.c_str(), nullptr);
    expect(disk::write_whole(target, "ours").ok && core::read_file(target) == "ours" &&
               core::read_file(victim) == "not ours",
           "a leftover temporary that is a link is never written through");
}

// The game's own layout: the login first, settings and key bindings after (values made up).
const std::string USER_CFG =
    "account_digest 0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d\n"
    "account_name old.player@example.org\n"
    "account_signin_type 1\n"
    "bind kActionForward kKeyW\n"
    "logging_rule  info\n"
    "sn_account_name Old Player\n"
    "store_user_password on\n";

std::string crlf(const std::string& text) {
    std::string out;
    for (char letter : text) {
        out += letter == '\n' ? std::string("\r\n") : std::string(1, letter);
    }
    return out;
}

void login_rewrite() {
    expect(game::with_login(USER_CFG, "OLD.Player@example.org") == USER_CFG,
           "user.cfg: the same login (letter case aside) stays untouched, its remember token too");

    std::string changed = game::with_login(USER_CFG, "new@example.org");
    std::string expected = USER_CFG.substr(USER_CFG.find('\n') + 1);
    expected.replace(0, expected.find('\n'), "account_name new@example.org");
    expect(changed == expected, "user.cfg: another login is replaced and the old remember token removed, nothing else");

    std::string bare = "bind kActionForward kKeyW\nsn_account_name Old Player\n";
    expect(game::with_login(bare, "new@example.org") == "account_name new@example.org\n" + bare,
           "user.cfg without a login: the login is added, the rest stays");

    expect(game::with_login(crlf(USER_CFG), "new@example.org") == crlf(expected),
           "user.cfg with Windows line breaks keeps them");

    for (const std::string& unsafe : {std::string("a@b.org\nlogging_rule debug"), std::string("a b@c.org"),
                                      std::string("no-at-sign"), std::string()}) {
        expect(game::with_login(USER_CFG, unsafe) == USER_CFG, "user.cfg: no plain address, no change");
    }
}

void login_on_disk(const fs::path& root) {
    fs::path file = root / L"Survarium-Steam" / L"user.cfg";
    expect(game::remember_login("new@example.org").empty() && !fs::exists(file),
           "no user.cfg yet: none is made (the game writes its own at its first start)");

    write(file, crlf(USER_CFG));
    std::string note = game::remember_login("new@example.org");
    std::string text = core::read_file(file);
    expect(!note.empty() && text.find("account_name new@example.org\r\n") != std::string::npos &&
               text.find("account_digest") == std::string::npos && text.find("store_user_password on\r\n") != std::string::npos,
           "user.cfg on disk: the launcher's login written, the token gone, the rest as it was");
    expect(note.find('@') == std::string::npos, "the log note names no address");
    expect(!fs::exists(root / L"Survarium-Steam" / L"user.cfg.resurvarium-new"), "no temporary file is left");
    expect(game::remember_login("NEW@example.org").empty() && core::read_file(file) == text,
           "the next Play with the same account leaves user.cfg alone");
}

// The signed release's switched-off features, by launcher version; what runtime.cfg then says; the kept release.
void release_sections() {
    std::string body = "{\"format\":1,\"sequence\":9,\"packages\":[],\"features_off\":["
                       "{\"name\":\"victory_banner\"},"
                       "{\"name\":\"old_only\",\"to\":\"1.2.1\"},"
                       "{\"name\":\"new_only\",\"from\":\"1.3.0\"},"
                       "{\"name\":\"window\",\"from\":\"1.2.2\",\"to\":\"1.2.9\"},"
                       "{\"name\":\"Bad Name\"},{\"from\":\"1.0\"}]}";
    using Names = std::vector<std::string>;
    expect(release::features_off(body, "1.2.1") == Names({"victory_banner", "old_only"}),
           "features off for launcher 1.2.1: those without a range and those whose range holds it");
    expect(release::features_off(body, "1.2.2") == Names({"victory_banner", "window"}), "for 1.2.2: both bounds inclusive");
    expect(release::features_off(body, "1.3.0") == Names({"victory_banner", "new_only"}), "for 1.3.0");
    expect(release::features_off("{\"format\":1,\"packages\":[]}", "1.2.2").empty() && release::features_off("", "1").empty(),
           "a release without the section switches nothing off");
    runtime_files::Config config;
    config.server = "play.example.org:27015";
    config.features_off = {"victory_banner", "window"};
    std::string text = runtime_files::text(L"C:\\Game", config);
    expect(has_line(text, "feature_off = victory_banner") && has_line(text, "feature_off = window") &&
               has_line(text, "server = play.example.org:27015"),
           "runtime.cfg names each switched-off feature and the chosen entry's sign-in address");
    std::string answer = "{\"status\":{},\"signed\":\"{\\\"format\\\":1,\\\"sequence\\\":9}\",\"signature\":\"abc+/=\"}";
    kept::write(answer);
    std::string copy = kept::read();
    expect(json::string_field(copy, "signed") == "{\"format\":1,\"sequence\":9}" && json::string_field(copy, "signature") == "abc+/=",
           "the kept release holds the signed text and its signature exactly, and nothing else of the answer");
    expect(copy.find("status") == std::string::npos, "the unsigned parts of the answer are not kept");
}

// The support zip's copy of user.cfg names no account and holds no token or ticket; the game's settings stay.
void support_copy() {
    std::string text = "account_name player@example.org\r\naccount_digest 00ff\r\naccount_signin_type 1\r\n"
                       "fov 75\r\nsn_account_id 7656\r\nsn_account_name steamname\r\napp_ticket 1404\r\n"
                       "app_ticket_unsecured_data 0\r\nr_resolution 1920x1080\r\nlogging_rule info";
    std::string copy = game::for_support(text);
    expect(copy == "fov 75\r\nr_resolution 1920x1080\r\nlogging_rule info",
           "user.cfg for support: no e-mail, token, Steam account or ticket, every other line as it was: " + copy);
}

// Play's expected build: a verified release's exe, else the known 0.69d exe, never an unsigned answer's value.
void expected_build() {
    release::Release refused;
    refused.exe_sha256 = std::string(64, 'a');  // as an unverified answer could say
    release::Release verified;
    verified.valid = true;
    verified.exe_sha256 = std::string(64, 'b');
    expect(release::expected_exe(refused) == KNOWN_EXE_SHA256 && release::expected_exe(verified) == verified.exe_sha256,
           "the expected build comes from a verified release or the built-in known hash");
}

// A server's body reaches the page as one JSON string: no body adds fields to the message (another "type").
void server_text_to_the_page() {
    std::string hostile = "{\"x\":1},\"type\":\"move_plan\",\"to\":\"D:\\\\\"";
    std::string message = json::text_message("server", "data", hostile);
    expect(json::string_field(message, "type") == "server" && json::string_field(message, "data") == hostile &&
               message.find("\"type\"", message.find("\"data\"")) == std::string::npos,
           "a server text with its own \"type\" stays inside the data string: " + message);
    expect(json::text_message("players", "data", "") == "{\"type\":\"players\",\"data\":null}",
           "no answer is null");
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / L"resurvarium_config_files_test";
    fs::remove_all(root);
    fs::create_directories(root);
    SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());
    fs::path config = settings::data_folder() / L"launcher.cfg";

    saved_endpoints(config);
    old_defaults_dropped(config);
    checked_values(config);
    crash_safe_writes(root, config);
    login_rewrite();
    release_sections();
    login_on_disk(root);
    server_text_to_the_page();
    support_copy();
    expected_build();

    fs::remove_all(root);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
