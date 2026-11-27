#include "prepare.h"

#include "../core.h"
#include "disk.h"
#include "files.h"
#include "version.h"

namespace fs = std::filesystem;

namespace prepare {

namespace {

// Anything new in the key tests again.
std::string proof_key(const fs::path& folder, const std::string& proxy_sha256, const std::vector<fs::path>& packages) {
    std::string key = std::string(LAUNCHER_VERSION) + " " + proxy_sha256 + " " + core::narrow(folder.wstring());
    for (const fs::path& package : packages) {
        key += "\n" + core::narrow(package.filename().wstring()) + " " + std::to_string(files::size_of(package));
    }
    return key;
}

bool proven(const fs::path& proof, const std::string& key) {
    return core::read_file(proof).find(key + "\n---\n") != std::string::npos;
}

void remember(const fs::path& proof, const std::string& key) {
    std::string text = core::read_file(proof);
    if (text.size() > (64 << 10)) {
        text.clear();  // a few entries a release: an old pile is dropped
    }
    disk::write_whole(proof, text + key + "\n---\n");
}

Result try_config(const fs::path& folder, const runtime_files::Config& config, const std::string& proxy_sha256,
                  const fs::path& proof) {
    std::string key = proof_key(folder, proxy_sha256, config.packages);
    if (proven(proof, key)) {
        return Result::success();
    }
    Result tested = runtime_files::self_test(folder, config, proxy_sha256);
    if (tested.ok) {
        remember(proof, key);
    }
    return tested;
}

}  // namespace

Outcome runtime(const fs::path& folder, runtime_files::Config& config, const std::vector<fs::path>& packages,
                const std::string& proxy_sha256, const fs::path& proof) {
    Outcome outcome;
    config.packages = packages;
    if (!packages.empty()) {
        Result with_packages = try_config(folder, config, proxy_sha256, proof);
        if (with_packages.ok) {
            Result written = runtime_files::write(folder, config);
            outcome.runtime = outcome.packages = written.ok;
            outcome.problem = written.problem;
            outcome.note = written.detail;
            return outcome;
        }
        outcome.problem = "selftest";
        outcome.note = "with the packages: " + with_packages.detail;
        config.packages.clear();
    }
    Result plain = try_config(folder, config, proxy_sha256, proof);
    if (plain.ok) {
        Result written = runtime_files::write(folder, config);
        outcome.runtime = written.ok;
        if (!written.ok) {
            outcome.problem = written.problem;
            outcome.note = written.detail;
        }
        return outcome;
    }
    outcome.problem = "selftest";
    outcome.note += (outcome.note.empty() ? "" : "; ") + std::string("without packages: ") + plain.detail;
    runtime_files::remove(folder);  // without runtime.cfg the proxy passes everything through untouched
    return outcome;
}

}  // namespace prepare
