// Compares a game folder with the signed file list, hashing only files that changed since the last look.
#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "file_list.h"
#include "release.h"

namespace files {

using Progress = std::function<void(long long done, long long total)>;

// Hashes remembered with each file's size and write time, so Steam's 23 GB are read only once.
class Hashes {
public:
    explicit Hashes(std::filesystem::path store);
    // "" when it cannot be read or `on_bytes` returned false.
    std::string of(const std::filesystem::path& file, const std::function<bool(long long)>& on_bytes);
    void remember(const std::filesystem::path& file, const std::string& sha256);
    void forget(const std::filesystem::path& file);
    // Without reading: "" unless size and time still match.
    std::string known(const std::filesystem::path& file) const;
    void save() const;

private:
    struct Known {
        long long size = 0;
        long long time = 0;
        std::string sha256;
    };
    std::filesystem::path store_;
    std::map<std::string, Known> files_;
};

// `on_bytes` returns false to stop.
std::string hash_file(const std::filesystem::path& file, const std::function<bool(long long)>& on_bytes);

long long size_of(const std::filesystem::path& file);  // -1 when missing

std::filesystem::path target_of(const std::filesystem::path& folder, const file_list::Entry& entry);

// Reuses the kept copy when its SHA-256 is the release's, else downloads and checks it.
bool fetch(const release::Release& release, file_list::List& list, std::string& error);

// A "?" entry counts only when missing; `full` (Repair) reads every file again; `stop` leaves a partial result.
std::vector<file_list::Entry> differing(const std::filesystem::path& folder, const file_list::List& list,
                                        Hashes& hashes, const Progress& progress, const std::atomic<bool>& stop,
                                        bool full = false);

}  // namespace files
