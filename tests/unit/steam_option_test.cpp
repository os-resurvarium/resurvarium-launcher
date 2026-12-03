// Steam's launch option for Survarium in a localconfig.vdf text (src/app/steam_option.h): what is ours, the connection
// turned on and off, a player's own option kept and given back.
// By hand only, against this PC's real Steam (it closes and restarts Steam):
//   steam_option_test --live on <launcher exe> <remembered file> | off <remembered file>
#include <windows.h>

#include <cstdio>
#include <string>

#include "../../src/app/steam_option.h"

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

// Steam's layout: tabs, two tabs between key and value, other apps around ours.
std::string config(const std::string& survarium_block) {
    return "\"UserLocalConfigStore\"\n{\n\t\"Software\"\n\t{\n\t\t\"Valve\"\n\t\t{\n\t\t\t\"Steam\"\n\t\t\t{\n"
           "\t\t\t\t\"apps\"\n\t\t\t\t{\n\t\t\t\t\t\"354850\"\n\t\t\t\t\t{\n\t\t\t\t\t\t\"LaunchOptions\"\t\t\"-novid\"\n"
           "\t\t\t\t\t}\n" +
           survarium_block + "\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n}\n";
}

std::string survarium(const std::string& lines) {
    return "\t\t\t\t\t\"355840\"\n\t\t\t\t\t{\n\t\t\t\t\t\t\"Playtime\"\t\t\"2100\"\n" + lines + "\t\t\t\t\t}\n";
}

std::string option_line(const std::string& escaped) {
    return "\t\t\t\t\t\t\"LaunchOptions\"\t\t\"" + escaped + "\"\n";
}

}  // namespace

int main(int argc, char** argv) {
    using namespace steam_option;
    if (argc > 3 && std::string(argv[1]) == "--live") {
        std::string action = argv[2];
        bool on = action == "on" && argc > 4;
        std::filesystem::path file = std::filesystem::u8path(argv[on ? 4 : 3]);
        Remembered remembered = load_remembered(file);
        Result done = connect(on, on ? std::filesystem::u8path(argv[3]) : std::filesystem::path(), remembered);
        save_remembered(file, remembered);
        std::printf("%s: %s %s; ours set %d, steam running %d\n", action.c_str(), done.ok ? "ok" : "FAILED",
                    done.detail.c_str(), ours_set(), steam_running());
        return done.ok ? 0 : 1;
    }
    const std::string ours = "\"C:\\Users\\Player\\AppData\\Local\\Programs\\Resurvarium\\ResurvariumLauncher.exe\" %command%";
    const std::string ours_escaped =
        "\\\"C:\\\\Users\\\\Player\\\\AppData\\\\Local\\\\Programs\\\\Resurvarium\\\\ResurvariumLauncher.exe\\\" %command%";

    // what counts as ours: exactly the launcher and %command%, any folder, any case; nothing that merely names us
    expect(is_ours(ours), "ours");
    expect(is_ours("\"D:\\bin\\RESURVARIUM.exe\" %command%"), "an older test build's option is ours");
    expect(!is_ours("-dx11 +exec G:\\Resurvarium\\autoexec.cfg"), "an own option naming a Resurvarium folder is not ours");
    expect(!is_ours("\"G:\\Resurvarium\\tool.exe\" %command%"), "another program in a Resurvarium folder is not ours");
    expect(!is_ours(ours + " -dx11"), "ours with more behind it is not ours (the player changed it)");
    expect(!is_ours(""), "nothing is not ours");

    // on and off where there was no option: one line, then the file as it was
    std::string plain = config(survarium(""));
    std::string own;
    std::string on = connected(plain, true, ours, own);
    expect(on == config(survarium(option_line(ours_escaped))) && own.empty(), "on: one line in Steam's layout, nothing else");
    expect(connected(on, true, ours, own) == on, "on twice: no change");
    expect(connected(on, false, "", own) == plain, "off: the file as it was");
    expect(connected(plain, false, "", own) == plain, "off without ours: no change");

    // a player's own option: remembered when ours replaces it, given back when ours goes
    std::string theirs = config(survarium(option_line("-dx11 -high")));
    std::string replaced = connected(theirs, true, ours, own);
    expect(option_of(replaced) == ours && own == "-dx11 -high", "on: an own option is remembered and replaced");
    std::string back = connected(replaced, false, "", own);
    expect(back == theirs && own.empty(), "off: the own option comes back, exactly, and is forgotten");
    std::string odd = config(survarium(option_line("-a\\t-b")));
    std::string kept_odd;
    expect(connected(odd, true, ours, kept_odd) == odd && kept_odd.empty(), "an own option that cannot be remembered stays");
    std::string changed_by_player = config(survarium(option_line("-novid")));
    own = "-dx11";
    expect(connected(changed_by_player, false, "", own) == changed_by_player && own == "-dx11",
           "off: an option the player set meanwhile is not ours and stays");

    // no Survarium block, or no apps block
    std::string missing = config("");
    std::string created = connected(missing, true, ours, own = "");
    expect(option_of(created) == ours, "no Survarium block yet: made in apps");
    expect(option_of(connected(created, false, "", own)).empty(), "and taken away again");
    expect(option_of(missing).empty(), "another app's option is not Survarium's");
    std::string no_apps = "\"UserLocalConfigStore\"\n{\n\t\"Broadcast\"\n\t{\n\t}\n}\n";
    expect(connected(no_apps, true, ours, own) == no_apps, "no apps block: no change");
    expect(connected("", true, ours, own).empty(), "an empty file stays empty");

    // the remembered own options survive the file they are kept in
    std::filesystem::path file = std::filesystem::temp_directory_path() / L"steam_option_test_remembered.txt";
    save_remembered(file, {{"41007311", "-dx11 -high"}, {"77", "+fps_max 141"}});
    Remembered read = load_remembered(file);
    expect(read.size() == 2 && read["41007311"] == "-dx11 -high" && read["77"] == "+fps_max 141", "remembered options read back");
    save_remembered(file, {});
    expect(!std::filesystem::exists(file), "nothing to remember: no file");

    // a real Steam file, when given (steam_option_test <copy of localconfig.vdf>): only read
    if (argc > 1) {
        std::FILE* real_file = std::fopen(argv[1], "rb");
        std::string real;
        for (int c; real_file && (c = std::fgetc(real_file)) != EOF;) {
            real += (char)c;
        }
        if (real_file) {
            std::fclose(real_file);
        }
        std::string real_own;
        std::string real_on = connected(real, true, ours, real_own);
        expect(option_of(real_on) == ours, "a real file: on");
        // (a file that already has ours loses it when turned off: it never had an option of the player's)
        expect(is_ours(option_of(real)) || connected(real_on, false, "", real_own) == real,
               "a real file: off gives it back as it was");
    }

    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
