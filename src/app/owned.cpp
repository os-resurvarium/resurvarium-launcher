#include "owned.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <sstream>

#include "../core.h"
#include "disk.h"
#include "files.h"
#include "staging.h"

namespace fs = std::filesystem;

namespace owned {

namespace {

// what a played install collects (in step with release.py's SKIPPED)
bool skipped(const std::string& path) {
    std::string lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    auto ends_with = [&](const std::string& tail) {
        return lower.size() >= tail.size() && lower.compare(lower.size() - tail.size(), tail.size(), tail) == 0;
    };
    return lower == "game_log.txt" || lower.rfind("survarium_logs/", 0) == 0 || lower.rfind("temp/", 0) == 0 ||
           ends_with(".bat") || ends_with(".vbs") || lower.find(".resurvarium") != std::string::npos ||
           lower == "resurvarium_install.txt" || lower == "resurvarium_swap.txt" ||
           lower == "game/binaries/x64/runtime.cfg" || lower == "game/binaries/x64/runtime_selftest.cfg";
}

std::wstring comparable(const fs::path& folder) {
    std::error_code error;
    std::wstring text = fs::weakly_canonical(fs::absolute(folder, error), error).wstring();
    std::transform(text.begin(), text.end(), text.begin(), ::towlower);
    if (text.empty() || text.back() != L'\\') {
        text += L'\\';
    }
    return text;
}

bool inside(const std::wstring& inner, const std::wstring& outer) {
    return inner.size() >= outer.size() && inner.compare(0, outer.size(), outer) == 0;
}

}  // namespace

fs::path default_folder(const fs::path& source) {
    return source.root_path() / L"Resurvarium" / L"Survarium";
}

bool read(const fs::path& folder, Record& record) {
    record = Record();
    std::string text = core::read_file(folder / RECORD);
    if (text.rfind("# Resurvarium", 0) != 0) {
        return false;
    }
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("source = ", 0) == 0) {
            record.source = fs::u8path(line.substr(9));
        } else if (line.rfind("file ", 0) == 0 && file_list::safe_path(line.substr(5))) {
            record.files.insert(line.substr(5));
        }
    }
    return true;
}

Result write(const fs::path& folder, const Record& record) {
    std::string text = "# Resurvarium Launcher: the files it put in this folder (an uninstall removes these)\n";
    text += "source = " + core::narrow(record.source.wstring()) + "\n";
    for (const std::string& file : record.files) {
        text += "file " + file + "\n";
    }
    return disk::write_whole(folder / RECORD, text);
}

Result claim(const fs::path& folder, const fs::path& source, Record& record) {
    std::wstring mine = comparable(folder);
    std::wstring theirs = comparable(source);
    if (inside(mine, theirs) || inside(theirs, mine)) {
        return Result::failure("folder", "the game folder " + core::narrow(folder.wstring()) +
                                             " overlaps the source " + core::narrow(source.wstring()));
    }
    if (read(folder, record)) {
        if (record.source != source) {
            record.source = source;
            return write(folder, record);
        }
        return Result::success();
    }
    std::error_code error;
    if (fs::exists(folder, error) && !fs::is_empty(folder, error)) {
        return Result::failure("folder", core::narrow(folder.wstring()) +
                                             " already holds files the launcher did not make: choose an empty folder");
    }
    fs::create_directories(folder, error);
    if (error) {
        return Result::failure("folder", "cannot create " + core::narrow(folder.wstring()) + ": " + error.message());
    }
    record = Record();
    record.source = source;
    return write(folder, record);
}

std::vector<file_list::Entry> walk(const fs::path& source) {
    std::vector<file_list::Entry> entries;
    std::error_code error;
    for (auto item = fs::recursive_directory_iterator(source, error); !error && item != fs::end(item);
         item.increment(error)) {
        if (!item->is_regular_file(error)) {
            continue;
        }
        std::string relative = core::narrow(fs::relative(item->path(), source, error).wstring());
        std::replace(relative.begin(), relative.end(), '\\', '/');
        if (error || !file_list::safe_path(relative) || skipped(relative)) {
            continue;
        }
        file_list::Entry entry;
        entry.path = relative;
        entry.size = files::size_of(item->path());
        entry.keep = relative == "launcher.cfg";
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(),
              [](const file_list::Entry& left, const file_list::Entry& right) { return left.path < right.path; });
    return entries;
}

Result remove_files(const fs::path& folder, std::vector<std::string>& kept) {
    Record record;
    if (!read(folder, record)) {
        return Result::failure("folder", core::narrow(folder.wstring()) + " is not a folder the launcher made");
    }
    std::string note;
    staging::recover(folder, note);
    std::set<fs::path> parents;
    std::vector<std::string> failed;
    for (const std::string& file : record.files) {
        fs::path target = (folder / fs::u8path(file)).make_preferred();
        disk::remove(staging::part_of(target));
        if (!disk::remove(target)) {
            failed.push_back(file);
        }
        for (fs::path parent = target.parent_path(); parent != folder && parent.has_parent_path();
             parent = parent.parent_path()) {
            parents.insert(parent);
        }
    }
    if (!failed.empty()) {
        record.files = std::set<std::string>(failed.begin(), failed.end());
        write(folder, record);
        return Result::failure("write", std::to_string(failed.size()) + " files could not be removed, the first " +
                                            failed.front() + " (the game may still run)");
    }
    disk::remove(folder / RECORD);
    // deepest folders first; a folder that still holds anything stays
    for (auto parent = parents.rbegin(); parent != parents.rend(); ++parent) {
        RemoveDirectoryW(parent->c_str());
    }
    std::error_code error;
    for (auto item = fs::recursive_directory_iterator(folder, error); !error && item != fs::end(item);
         item.increment(error)) {
        if (item->is_regular_file(error)) {
            std::string relative = core::narrow(fs::relative(item->path(), folder, error).wstring());
            kept.push_back(relative);
        }
    }
    RemoveDirectoryW(folder.c_str());
    if (folder == default_folder(record.source)) {
        RemoveDirectoryW(folder.parent_path().c_str());  // <drive>\Resurvarium, when nothing else is in it
    }
    return Result::success();
}

}  // namespace owned
