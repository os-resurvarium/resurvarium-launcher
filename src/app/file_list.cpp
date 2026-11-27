#include "file_list.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace file_list {

namespace {

constexpr long long MAX_SIZE = 64LL << 30;  // no game file comes near this; a larger size is a broken line

bool hex64(const std::string& text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char letter) {
               return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f');
           });
}

// "https://host/a/b/": a host, then a path that ends in '/'
bool good_base(const std::string& base) {
    if (base.rfind("https://", 0) != 0 || base.back() != '/') {
        return false;
    }
    size_t slash = base.find('/', 8);
    return slash != std::string::npos && slash > 8 && base.find_first_of(" \t\"<>\\") == std::string::npos;
}

// "<sha256> <size> <path>" (one space each; the path may hold spaces)
bool read_file_line(const std::string& text, Entry& entry) {
    size_t first = text.find(' ');
    size_t second = first == std::string::npos ? first : text.find(' ', first + 1);
    if (second == std::string::npos) {
        return false;
    }
    entry.sha256 = text.substr(0, first);
    std::string size = text.substr(first + 1, second - first - 1);
    entry.path = text.substr(second + 1);
    if (size.empty() || size.size() > 12 || !std::all_of(size.begin(), size.end(), ::isdigit)) {
        return false;
    }
    entry.size = std::stoll(size);
    return hex64(entry.sha256) && entry.size <= MAX_SIZE && safe_path(entry.path);
}

std::string folded(std::string path) {
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    return path;
}

}  // namespace

bool safe_path(const std::string& path) {
    if (path.empty() || path.size() > 400 || path.front() == '/' || path.back() == '/' ||
        path.find_first_of(":\\") != std::string::npos) {
        return false;
    }
    if (std::any_of(path.begin(), path.end(), [](unsigned char letter) { return letter < 0x20 || letter == 0x7f; })) {
        return false;
    }
    std::istringstream parts(path);
    std::string part;
    while (std::getline(parts, part, '/')) {
        // Windows drops trailing dots and spaces from a name: "a." would be another name for "a"
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') {
            return false;
        }
    }
    return true;
}

bool parse(const std::string& text, List& list, std::string& error) {
    list = List();
    std::set<std::string> seen;  // Windows' names ignore case: a path may appear once
    std::istringstream lines(text);
    std::string line;
    int number = 0;
    while (std::getline(lines, line)) {
        number++;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::string where = "line " + std::to_string(number);
        if (line.rfind("base ", 0) == 0) {
            if (!list.base.empty() || !good_base(line.substr(5))) {
                error = where + ": the base must be one https address ending in /";
                return false;
            }
            list.base = line.substr(5);
            continue;
        }
        Entry entry;
        bool good = false;
        if (line[0] == '-') {
            entry.kind = Kind::removed;
            entry.path = line.substr(1);
            good = safe_path(entry.path);
        } else {
            entry.kind = line[0] == '!' ? Kind::ours : Kind::game;
            entry.keep = line[0] == '?';
            bool marked = line[0] == '!' || line[0] == '?';
            good = read_file_line(marked ? line.substr(1) : line, entry);
        }
        if (!good) {
            error = where + ": not a file line";
            return false;
        }
        if (!seen.insert(folded(entry.path)).second) {
            error = where + ": " + entry.path + " is named twice";
            return false;
        }
        list.entries.push_back(entry);
    }
    if (list.base.empty() || list.entries.empty()) {
        error = "the list has no base or no files";
        return false;
    }
    return true;
}

}  // namespace file_list
