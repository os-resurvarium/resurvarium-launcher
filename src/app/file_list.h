// The signed list of the game's files; its format is in docs/release.md.
#pragma once
#include <string>
#include <vector>

namespace file_list {

enum class Kind { game, ours, removed };

struct Entry {
    Kind kind = Kind::game;
    std::string sha256;  // empty for `removed`, and for files found by walking a folder without a list
    long long size = 0;
    std::string path;    // relative, '/' between folders
    bool keep = false;   // "?": written only when missing, never compared
};

struct List {
    std::string base;  // https://<host>/<folder>/
    std::vector<Entry> entries;
};

// One bad line refuses the whole list.
bool parse(const std::string& text, List& list, std::string& error);

// A relative path that stays inside the game folder.
bool safe_path(const std::string& path);

}  // namespace file_list
