#include "owned.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <sstream>

#include "../core.h"
#include "disk.h"
#include "files.h"
#include "layout.h"
#include "staging.h"

namespace fs = std::filesystem;

namespace owned {

namespace {

// The wide names the folder's code uses are layout.h's, letter for letter.
constexpr bool same_name(const char* narrow, const wchar_t* wide) {
    return *narrow == *wide && (*narrow == '\0' || same_name(narrow + 1, wide + 1));
}
static_assert(same_name(layout::RECORD, RECORD) && same_name(layout::LOCK, LOCK), "owned.h names are layout.h's");
static_assert(same_name(layout::JOURNAL, staging::JOURNAL) && same_name(layout::PART, staging::PART) &&
                  same_name(layout::OLD, staging::OLD),
              "staging.h names are layout.h's");

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    return text;
}

bool ends_with(const std::string& text, const std::string& tail) {
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

// what a played install collects (in step with release.py's SKIPPED)
bool skipped(const std::string& path) {
    std::string lower = lowered(path);
    return lower == "game_log.txt" || lower.rfind("survarium_logs/", 0) == 0 || lower.rfind("temp/", 0) == 0 ||
           ends_with(lower, ".bat") || ends_with(lower, ".vbs");
}

// NN of game/resources.NN.db (two digits), else -1
int archive_number(const std::string& lower) {
    const std::string start = "game/resources.";
    bool archive = lower.size() == start.size() + 5 && lower.rfind(start, 0) == 0 &&
                   lower.compare(start.size() + 2, 3, ".db") == 0 &&
                   std::isdigit(static_cast<unsigned char>(lower[start.size()])) &&
                   std::isdigit(static_cast<unsigned char>(lower[start.size() + 1]));
    return archive ? (lower[start.size()] - '0') * 10 + (lower[start.size() + 1] - '0') : -1;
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

Lock::~Lock() {
    release();
}

Result Lock::take(const fs::path& folder) {
    release();
    std::error_code error;
    if (!fs::exists(folder / RECORD, error)) {
        return Result::success();  // not ours (yet): no file of ours goes into a folder that might be Steam's
    }
    fs::path file = folder / LOCK;
    handle = CreateFileW(file.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION) {
        return Result::failure("busy", "another launcher works on " + core::narrow(folder.wstring()) +
                                           " (another Windows user or session): nothing was changed");
    }
    return Result::success();  // any other failure: the folder's own writes report it
}

bool Lock::held() const {
    return handle != INVALID_HANDLE_VALUE;
}

void Lock::release() {
    if (held()) {
        CloseHandle(handle);
        handle = INVALID_HANDLE_VALUE;
    }
}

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

bool launcher_path(const std::string& relative) {
    std::string lower = lowered(relative);
    for (const char* file : layout::LAUNCHER_FILES) {
        if (lower == file) {
            return true;
        }
    }
    for (const char* ending : layout::LAUNCHER_ENDINGS) {
        if (ends_with(lower, ending)) {
            return true;
        }
    }
    return false;
}

bool game_path(const std::string& relative) {
    std::string lower = lowered(relative);
    if (launcher_path(lower) && lower != layout::PROXY) {
        return false;
    }
    for (const char* top : layout::GAME_TOP_FILES) {
        if (lower == top) {
            return true;
        }
    }
    for (const char* folder : layout::GAME_FOLDERS) {
        std::string prefix = std::string("game/") + folder + "/";
        if (lower.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    int archive = archive_number(lower);
    return archive >= 0 && archive <= layout::LAST_ARCHIVE;
}

namespace {

void add_game_file(const fs::path& source, const fs::path& file, std::vector<file_list::Entry>& entries) {
    std::error_code error;
    std::string relative = core::narrow(fs::relative(file, source, error).wstring());
    std::replace(relative.begin(), relative.end(), '\\', '/');
    if (error || !file_list::safe_path(relative) || skipped(relative) || !game_path(relative)) {
        return;
    }
    file_list::Entry entry;
    entry.path = relative;
    entry.size = files::size_of(file);
    entry.keep = relative == "launcher.cfg";
    entries.push_back(entry);
}

}  // namespace

std::vector<file_list::Entry> walk(const fs::path& source) {
    std::vector<file_list::Entry> entries;
    std::error_code error;
    for (const char* top : layout::GAME_TOP_FILES) {
        fs::path file = source / top;
        if (fs::is_regular_file(file, error)) {
            add_game_file(source, file, entries);
        }
    }
    // game/ itself: its archives, never its other files or folders
    for (auto item = fs::directory_iterator(source / L"game", error); !error && item != fs::end(item);
         item.increment(error)) {
        if (item->is_regular_file(error)) {
            add_game_file(source, item->path(), entries);
        }
    }
    for (const char* folder : layout::GAME_FOLDERS) {
        for (auto item = fs::recursive_directory_iterator(source / L"game" / folder, error);
             !error && item != fs::end(item); item.increment(error)) {
            if (item->is_regular_file(error)) {
                add_game_file(source, item->path(), entries);
            }
        }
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
    Lock lock;
    Result taken = lock.take(folder);
    if (!taken.ok) {
        return taken;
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
    disk::remove_empty_folders(folder);  // also those an older launcher made for files that are not the game's
    lock.release();  // its file goes with it, so the folder itself can go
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
