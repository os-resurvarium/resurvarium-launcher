#include "files.h"

#include <windows.h>
#include <bcrypt.h>

#include <fstream>
#include <sstream>

#include "../core.h"
#include "disk.h"
#include "net.h"
#include "settings.h"

namespace fs = std::filesystem;

namespace files {

namespace {

constexpr DWORD HASH_CHUNK = 4 << 20;

long long time_of(const fs::path& file) {
    std::error_code error;
    return static_cast<long long>(fs::last_write_time(file, error).time_since_epoch().count());
}

std::string key_of(const fs::path& file) {
    return core::narrow(file.wstring());
}

}  // namespace

Hashes::Hashes(fs::path store) : store_(std::move(store)) {
    // "<sha256> <size> <time> <full path>" per file
    std::ifstream in(store_, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream fields(line);
        Known entry;
        std::string path;
        if (fields >> entry.sha256 >> entry.size >> entry.time && std::getline(fields >> std::ws, path)) {
            files_[path] = entry;
        }
    }
}

std::string Hashes::of(const fs::path& file, const std::function<bool(long long)>& on_bytes) {
    std::string remembered = known(file);
    if (!remembered.empty()) {
        return remembered;
    }
    long long size = size_of(file);
    long long time = time_of(file);
    std::string sha256 = hash_file(file, on_bytes);
    if (!sha256.empty()) {
        files_[key_of(file)] = Known{size, time, sha256};
    }
    return sha256;
}

void Hashes::forget(const fs::path& file) {
    files_.erase(key_of(file));
}

void Hashes::remember(const fs::path& file, const std::string& sha256) {
    files_[key_of(file)] = Known{size_of(file), time_of(file), sha256};
}

std::string Hashes::known(const fs::path& file) const {
    auto found = files_.find(key_of(file));
    if (found == files_.end() || found->second.size != size_of(file) || found->second.time != time_of(file)) {
        return "";
    }
    return found->second.sha256;
}

void Hashes::save() const {
    std::string text;
    for (const auto& [path, entry] : files_) {
        text += entry.sha256 + " " + std::to_string(entry.size) + " " + std::to_string(entry.time) + " " + path + "\n";
    }
    disk::write_whole(store_, text);  // a cache: when it cannot be written, files are only read again next time
}

std::string hash_file(const fs::path& file, const std::function<bool(long long)>& on_bytes) {
    HANDLE in = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) {
        return "";
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) != 0) {
        CloseHandle(in);
        return "";
    }
    std::vector<unsigned char> buffer(HASH_CHUNK);
    DWORD read = 0;
    bool whole = true;
    while (true) {
        if (!ReadFile(in, buffer.data(), HASH_CHUNK, &read, nullptr)) {
            whole = false;
            break;
        }
        if (read == 0) {
            break;
        }
        if (BCryptHashData(hash, buffer.data(), read, 0) != 0 || !on_bytes(read)) {
            whole = false;
            break;
        }
    }
    unsigned char digest[32] = {};
    whole = BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0 && whole;
    BCryptDestroyHash(hash);
    CloseHandle(in);
    if (!whole) {
        return "";
    }
    char hex[65] = {};
    for (int index = 0; index < 32; index++) {
        sprintf_s(hex + index * 2, 3, "%02x", digest[index]);
    }
    return hex;
}

long long size_of(const fs::path& file) {
    std::error_code error;
    auto size = fs::file_size(file, error);
    return error ? -1 : static_cast<long long>(size);
}

fs::path target_of(const fs::path& folder, const file_list::Entry& entry) {
    return (folder / fs::u8path(entry.path)).make_preferred();
}

bool fetch(const release::Release& release, file_list::List& list, std::string& error) {
    fs::path kept = settings::data_folder() / L"game_files.txt";
    std::string text = core::read_file(kept);
    if (core::sha256_hex(text) != release.files_sha256) {
        std::wstring host;
        std::wstring path;
        if (!net::split_url(release.files_url, host, path)) {
            error = "bad file list address " + release.files_url;
            return false;
        }
        int status = 0;
        text = net::download(host, path, static_cast<size_t>(release.files_size), status);
        if (status != 200 || static_cast<long long>(text.size()) != release.files_size ||
            core::sha256_hex(text) != release.files_sha256) {
            error = "the game's file list could not be downloaded (HTTP " + std::to_string(status) + ", " +
                    std::to_string(text.size()) + " of " + std::to_string(release.files_size) + " bytes)";
            return false;
        }
        disk::write_whole(kept, text);
    }
    std::string why;
    if (!file_list::parse(text, list, why)) {
        error = "the game's file list is malformed (" + why + ")";
        return false;
    }
    return true;
}

std::vector<file_list::Entry> differing(const fs::path& folder, const file_list::List& list, Hashes& hashes,
                                        const Progress& progress, const std::atomic<bool>& stop, bool full) {
    std::vector<file_list::Entry> out;
    std::vector<const file_list::Entry*> to_hash;
    long long total = 0;
    for (const file_list::Entry& entry : list.entries) {
        if (entry.kind == file_list::Kind::removed) {
            continue;
        }
        fs::path target = target_of(folder, entry);
        long long size = size_of(target);
        if (size < 0 || (!entry.keep && size != entry.size)) {
            out.push_back(entry);  // missing, or another size: no need to read it
            continue;
        }
        if (entry.keep || entry.sha256.empty()) {
            continue;  // a "?" file, or one found without a list: only a missing one counts
        }
        std::string known = full ? "" : hashes.known(target);
        if (!known.empty()) {
            if (known != entry.sha256) {
                out.push_back(entry);
            }
            continue;
        }
        to_hash.push_back(&entry);
        total += size;
    }
    long long done = 0;
    for (const file_list::Entry* entry : to_hash) {
        fs::path target = target_of(folder, *entry);
        if (full) {
            hashes.forget(target);  // Repair: read it again
        }
        std::string sha256 = hashes.of(target, [&](long long bytes) {
            done += bytes;
            progress(done, total);
            return !stop;
        });
        if (stop) {
            break;
        }
        if (sha256 != entry->sha256) {
            out.push_back(*entry);
        }
    }
    hashes.save();
    return out;
}

}  // namespace files
