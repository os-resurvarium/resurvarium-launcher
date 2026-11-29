// The launcher's game-folder logic without its window, for tests/replica/replica.py. It is built from this tree and
// from an older release's tree (every call here exists since 1.2.1), so both launchers' logic runs on the same folders.
//   replica_driver update <source> <folder> <proxy dll> <hash cache>   a check's update, as the launcher runs it
//   replica_driver play <folder> <proxy dll> <runtime log>             the runtime's self-test, then runtime.cfg
//   replica_driver uninstall <folder>                                  the game folder's part of an uninstall
// Prints one line "ok ..." (exit 0) or "failed <problem>: <detail>" (exit 1). No network: a file no folder here holds
// is a failure, never a download.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "../../src/app/owned.h"
#include "../../src/app/runtime_files.h"
#include "../../src/app/update.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int no_network(const std::string&, const fs::path&, long long, const std::function<bool(long long)>&) {
    return 0;
}

int outcome(const Result& result, const std::string& counts) {
    if (!result.ok) {
        std::printf("failed %s: %s\n", result.problem.c_str(), result.detail.c_str());
        return 1;
    }
    std::printf("ok %s\n", counts.c_str());
    return 0;
}

int update_folder(const fs::path& source, const fs::path& folder, const fs::path& proxy, const fs::path& cache) {
    update::Request request;
    request.source = source;
    request.folder = folder;
    request.extras = runtime_files::extras(core::read_file(proxy));
    files::Hashes hashes(cache);
    std::atomic<bool> cancel{false};
    update::Summary summary;
    long long links_made = 0;
    long long links_planned = 0;
    auto report = [&](const char* stage, long long done, long long total) {
        if (std::string(stage) == "linking") {
            links_made = done;
            links_planned = total;
        }
    };
    Result done = update::run(request, hashes, no_network, report, cancel, summary);
    std::printf("links %lld of %lld\n", links_made, links_planned);  // made in this run, also when it failed
    std::string counts = "linked " + std::to_string(summary.linked) + " copied " + std::to_string(summary.copied) +
                         " written " + std::to_string(summary.written) + " removed " + std::to_string(summary.removed);
    if (!summary.note.empty()) {
        std::printf("note %s\n", summary.note.c_str());
    }
    return outcome(done, counts);
}

int play(const fs::path& folder, const fs::path& proxy, const fs::path& log) {
    runtime_files::Config config;
    config.log = log;
    Result tested = runtime_files::self_test(folder, config, core::sha256_hex(core::read_file(proxy)));
    if (!tested.ok) {
        return outcome(tested, "");
    }
    return outcome(runtime_files::write(folder, config), "self-test passed, runtime.cfg written");
}

int uninstall(const fs::path& folder) {
    Result restored = runtime_files::restore(folder);
    if (!restored.ok) {
        return outcome(restored, "");
    }
    std::vector<std::string> kept;
    Result removed = owned::remove_files(folder, kept);
    for (const std::string& file : kept) {
        std::printf("kept %s\n", file.c_str());
    }
    return outcome(removed, std::to_string(kept.size()) + " kept");
}

}  // namespace

int run(int count, wchar_t** arguments) {
    std::wstring command = count > 1 ? arguments[1] : L"";
    if (command == L"update" && count == 6) {
        return update_folder(arguments[2], arguments[3], arguments[4], arguments[5]);
    }
    if (command == L"play" && count == 5) {
        return play(arguments[2], arguments[3], arguments[4]);
    }
    if (command == L"uninstall" && count == 3) {
        return uninstall(arguments[2]);
    }
    std::fprintf(stderr, "replica_driver update|play|uninstall ... (see the file's head)\n");
    return 2;
}

int wmain(int count, wchar_t** arguments) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);  // no boxes from the self-test's game process
    try {
        return run(count, arguments);
    } catch (const std::exception& error) {
        std::printf("crashed %s\n", error.what());  // the launcher's job thread would end the launcher here
        return 3;
    }
}
