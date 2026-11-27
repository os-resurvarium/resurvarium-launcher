// Archive format: starts with "little-endian", the end of its file table at 0x14 (u32),
// the table's root record at 0x58 (u64). A record: +0x00 size, +0x08 data offset (a folder: its first child),
// +0x10 the original's record (a link), +0x30 next sibling, +0x48 flags (bit 0x01 = folder, except flags 0x04),
// +0x49 LINK / ERASED, +0x4B the name (zero-terminated).
#include "archive.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <regex>
#include <set>
#include <vector>

namespace fs = std::filesystem;

namespace archive {

namespace {

constexpr uint64_t MAX_FILE = 1 << 26;  // larger than any file the soldier needs
constexpr int MAX_DEPTH = 64;
constexpr int MAX_LINKS = 8;
constexpr char LINK = 0x02;    // record +0x49: the same bytes as the record at +0x10
constexpr char ERASED = 0x08;  // record +0x49: removed by this patch archive, no data
const char* const PREFIXES[] = {
    "models/character/human/",
    "models/weapons/",
    "animations/single/weapons/",     // also the lobby poses
    "textures/",
    "material_instances/",
    "animations/skeletons/",
    "flash_movies/textures/ui_backgrounds/faction_select/",
    "flash_movies/textures/ui_icons/heads/",
};
const char* const FILES[] = {
    "gameplay/game.options",
    "gameplay/bodyparts/default",
    "flash_movies/lobby_menu/lobby_menu_i56.dds",  // the lobby's atlases with the currency and Premium icons
    "flash_movies/lobby_menu/lobby_menu_i10.dds",
    "flash_movies/lobby_menu/lobby_menu_ib8.dds",
};

// One archive's file table, walked without trusting it: every read is bounds-checked.
struct Table {
    const std::string& data;
    std::map<std::string, std::pair<uint64_t, uint64_t>> files;  // path -> (offset, size)

    bool u64(uint64_t at, uint64_t& value) const {
        if (at + 8 > data.size()) {
            return false;
        }
        memcpy(&value, data.data() + at, 8);
        return true;
    }

    // false on a damaged table
    bool walk(uint64_t folder, const std::string& path, int depth) {
        uint64_t child = 0;
        std::set<uint64_t> seen;
        if (!u64(folder + 0x08, child)) {
            return false;
        }
        while (child && depth < MAX_DEPTH && seen.insert(child).second) {
            if (child + 0x4B >= data.size()) {
                return false;
            }
            unsigned char flags = (unsigned char)data[child + 0x48];
            size_t name_end = data.find('\0', child + 0x4B);
            if (name_end == std::string::npos) {
                return false;
            }
            std::string name = data.substr(child + 0x4B, name_end - child - 0x4B);
            std::string child_path = path.empty() ? name : path + "/" + name;
            if (flags & 0x01 && flags != 0x04) {
                if (!walk(child, child_path, depth + 1)) {
                    return false;
                }
            } else if (allowed(child_path)) {
                uint64_t record = child;
                for (int hop = 0; hop < MAX_LINKS && record + 0x49 < data.size() && data[record + 0x49] & LINK; hop++) {
                    if (!u64(record + 0x10, record)) {  // a link: the identical file's record
                        return false;
                    }
                }
                uint64_t offset = 0;
                uint64_t size = 0;
                if (record + 0x49 >= data.size() || !u64(record + 0x08, offset) || !u64(record, size)) {
                    return false;
                }
                if (!(data[record + 0x49] & ERASED)) {
                    files[child_path] = {offset, size};
                }
            }
            if (!u64(child + 0x30, child)) {
                return false;
            }
        }
        return true;
    }
};

// newest (highest NN) first: a later archive wins
std::vector<fs::path> archives(const fs::path& game_folder) {
    std::vector<std::pair<int, fs::path>> found;
    std::error_code error;
    std::wregex pattern(LR"(resources\.(\d+)\.db)");
    for (const auto& entry : fs::directory_iterator(game_folder / L"game", error)) {
        std::wsmatch match;
        std::wstring name = entry.path().filename().wstring();
        if (std::regex_match(name, match, pattern)) {
            found.push_back({std::stoi(match[1].str()), entry.path()});
        }
    }
    std::sort(found.begin(), found.end(), [](const auto& left, const auto& right) { return left.first > right.first; });
    std::vector<fs::path> paths;
    for (const auto& item : found) {
        paths.push_back(item.second);
    }
    return paths;
}

}  // namespace

bool allowed(const std::string& path) {
    if (path.find("..") != std::string::npos) {
        return false;
    }
    for (const char* prefix : PREFIXES) {
        if (path.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    for (const char* file : FILES) {
        if (path == file) {
            return true;
        }
    }
    return false;
}

void Index::build(const fs::path& game_folder) {
    files_.clear();
    for (const fs::path& path : archives(game_folder)) {
        std::ifstream file(path, std::ios::binary);
        std::string head(0x60, '\0');
        if (!file.read(head.data(), head.size()) || head.rfind("little-endian", 0) != 0) {
            continue;
        }
        uint32_t table_end = 0;
        memcpy(&table_end, head.data() + 0x14, 4);
        std::string data(table_end + 0x1000, '\0');
        file.clear();
        file.seekg(0);
        file.read(data.data(), data.size());
        data.resize((size_t)file.gcount());
        Table table{data};
        uint64_t root = 0;
        if (!table.u64(0x58, root) || !table.walk(root, "", 0)) {
            continue;
        }
        for (const auto& item : table.files) {
            // some rows hold no data (offset 0, a wild size); the newest archive's copy wins
            if (item.second.first && item.second.second && item.second.second <= MAX_FILE) {
                files_.insert({item.first, Entry{path, item.second.first, item.second.second}});
            }
        }
    }
}

std::string Index::read(const std::string& path) const {
    auto found = files_.find(path);
    if (found == files_.end()) {
        return "";
    }
    std::ifstream file(found->second.archive, std::ios::binary);
    std::string bytes((size_t)found->second.size, '\0');
    file.seekg((std::streamoff)found->second.offset);
    if (!file.read(bytes.data(), bytes.size())) {
        return "";
    }
    return bytes;
}

}  // namespace archive
