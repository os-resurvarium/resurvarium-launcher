// Reads the player's own game archives for the page's soldier and card, so no game file ships with the launcher.
#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace archive {

class Index {
public:
    void build(const std::filesystem::path& game_folder);
    std::string read(const std::string& path) const;
    bool empty() const { return files_.empty(); }

private:
    struct Entry {
        std::filesystem::path archive;
        uint64_t offset = 0;
        uint64_t size = 0;
    };
    std::map<std::string, Entry> files_;
};

// The page may read only the parts of the game it draws.
bool allowed(const std::string& path);

}  // namespace archive
