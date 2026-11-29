#include "disk.h"

#include <cstdio>
#include <fstream>
#include <vector>

#include "../core.h"
#include "layout.h"

namespace fs = std::filesystem;

namespace disk {

namespace {

std::wstring volume_of(const fs::path& path) {
    wchar_t volume[MAX_PATH] = {};
    fs::path existing = path;
    std::error_code ignored;
    while (!existing.empty() && !fs::exists(existing, ignored) && existing != existing.parent_path()) {
        existing = existing.parent_path();
    }
    if (!GetVolumePathNameW(existing.c_str(), volume, MAX_PATH)) {
        return L"";
    }
    return volume;
}

struct CopyState {
    const std::function<bool(long long)>* on_bytes;
};

DWORD CALLBACK copy_progress(LARGE_INTEGER, LARGE_INTEGER transferred, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD,
                             HANDLE, HANDLE, LPVOID data) {
    auto* state = static_cast<CopyState*>(data);
    return (*state->on_bytes)(transferred.QuadPart) ? PROGRESS_CONTINUE : PROGRESS_CANCEL;
}

}  // namespace

std::string write_reason(DWORD code) {
    switch (code) {
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_USER_MAPPED_FILE:
            return "in_use";
        case ERROR_ACCESS_DENIED:
        case ERROR_WRITE_PROTECT:
            return "denied";
        case ERROR_FILENAME_EXCED_RANGE:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_BAD_PATHNAME:
            return "too_long";
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL:
            return "full";
        default:
            return "other";
    }
}

std::string windows_error(DWORD code) {
    wchar_t* text = nullptr;
    DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                      FORMAT_MESSAGE_IGNORE_INSERTS,
                                  nullptr, code, 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    std::wstring message = length ? std::wstring(text, length) : L"";
    LocalFree(text);
    while (!message.empty() && (message.back() == L'\n' || message.back() == L'\r' || message.back() == L' ')) {
        message.pop_back();
    }
    return "Windows error " + std::to_string(code) + (message.empty() ? "" : " (" + core::narrow(message) + ")");
}

bool can_link(const fs::path& source_folder, const fs::path& target_folder) {
    std::wstring source_volume = volume_of(source_folder);
    if (source_volume.empty() || _wcsicmp(source_volume.c_str(), volume_of(target_folder).c_str()) != 0) {
        return false;
    }
    DWORD flags = 0;
    if (!GetVolumeInformationW(source_volume.c_str(), nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)) {
        return false;
    }
    return (flags & FILE_SUPPORTS_HARD_LINKS) != 0;
}

Result place(const fs::path& source, const fs::path& target, bool allow_link,
             const std::function<bool(long long)>& on_bytes, bool& linked) {
    linked = false;
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    if (allow_link && CreateHardLinkW(target.c_str(), source.c_str(), nullptr)) {
        linked = true;
        return Result::success();
    }
    DWORD link_error = allow_link ? GetLastError() : ERROR_SUCCESS;
    // only a volume that cannot link this file falls back to a copy; any other refusal is a real failure
    bool copy_instead = !allow_link || link_error == ERROR_NOT_SAME_DEVICE || link_error == ERROR_INVALID_FUNCTION ||
                        link_error == ERROR_TOO_MANY_LINKS || link_error == ERROR_NOT_SUPPORTED;
    if (!copy_instead) {
        Result failed = Result::failure("write", "cannot link " + core::narrow(target.wstring()) + " to " +
                                                     core::narrow(source.wstring()) + ": " + windows_error(link_error));
        failed.subject = core::narrow(source.filename().wstring());
        failed.reason = write_reason(link_error);
        return failed;
    }
    fs::path copy = target;
    copy += layout::COPY;
    disk::remove(copy);
    CopyState state{&on_bytes};
    if (!CopyFileExW(source.c_str(), copy.c_str(), copy_progress, &state, nullptr, COPY_FILE_FAIL_IF_EXISTS)) {
        DWORD code = GetLastError();
        disk::remove(copy);
        if (code == ERROR_REQUEST_ABORTED) {
            return Result::stopped();
        }
        bool full = code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL;
        return Result::failure(full ? "space" : "write", "cannot copy " + core::narrow(source.wstring()) + " to " +
                                                             core::narrow(copy.wstring()) + ": " + windows_error(code));
    }
    if (!disk::rename(copy, target)) {
        DWORD code = GetLastError();
        disk::remove(copy);
        return Result::failure("write", "cannot rename " + core::narrow(copy.wstring()) + ": " + windows_error(code));
    }
    return Result::success();
}

bool remove(const fs::path& file) {
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    }
    HANDLE handle = CreateFileW(file.c_str(), DELETE | FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    // removes this name only, read-only or not, without touching the attributes the other names share (Windows 10 1809+)
    FILE_DISPOSITION_INFO_EX disposition{};
    disposition.Flags = FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                        FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE;
    bool gone = SetFileInformationByHandle(handle, FileDispositionInfoEx, &disposition, sizeof(disposition)) != 0;
    BY_HANDLE_FILE_INFORMATION information{};
    bool single = GetFileInformationByHandle(handle, &information) && information.nNumberOfLinks <= 1;
    CloseHandle(handle);
    if (gone) {
        return true;
    }
    // an older Windows or another file system: a plain delete; the read-only flag is cleared only on a file of its own
    if (single) {
        DWORD attributes = GetFileAttributesW(file.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)) {
            SetFileAttributesW(file.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
        }
    }
    return DeleteFileW(file.c_str()) != 0;
}

bool rename(const fs::path& from, const fs::path& to) {
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
}

Result write_whole(const fs::path& file, const std::string& bytes) {
    fs::path temporary = file;
    temporary += layout::NEW;
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    disk::remove(temporary);  // a leftover is never opened for writing: it could be a link
    HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return Result::failure("write", "cannot write " + core::narrow(temporary.wstring()) + ": " +
                                            windows_error(GetLastError()));
    }
    DWORD written = 0;
    // on the disk before the rename: after a power cut NTFS may otherwise keep the new name with no data
    bool stored = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                  written == bytes.size() && FlushFileBuffers(handle);
    DWORD write_error = GetLastError();
    CloseHandle(handle);
    if (!stored) {
        disk::remove(temporary);
        return Result::failure("write", "cannot write " + core::narrow(temporary.wstring()) + ": " +
                                            windows_error(write_error));
    }
    // a rename replaces the name only: an old file linked elsewhere keeps its data
    if (!MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD code = GetLastError();
        disk::remove(temporary);
        return Result::failure("write", "cannot replace " + core::narrow(file.wstring()) + ": " + windows_error(code));
    }
    return Result::success();
}

long long free_bytes(const fs::path& folder) {
    fs::path existing = folder;
    std::error_code ignored;
    while (!existing.empty() && !fs::exists(existing, ignored) && existing != existing.parent_path()) {
        existing = existing.parent_path();
    }
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(existing.c_str(), &available, nullptr, nullptr)) {
        return -1;
    }
    return static_cast<long long>(available.QuadPart);
}

namespace {

bool identity(const fs::path& file, BY_HANDLE_FILE_INFORMATION& information) {
    HANDLE handle = CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                                nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool read = GetFileInformationByHandle(handle, &information) != 0;
    CloseHandle(handle);
    return read;
}

}  // namespace

bool same_file(const fs::path& left, const fs::path& right) {
    BY_HANDLE_FILE_INFORMATION one{};
    BY_HANDLE_FILE_INFORMATION other{};
    return identity(left, one) && identity(right, other) && one.dwVolumeSerialNumber == other.dwVolumeSerialNumber &&
           one.nFileIndexHigh == other.nFileIndexHigh && one.nFileIndexLow == other.nFileIndexLow;
}

unsigned link_count(const fs::path& file) {
    HANDLE handle = CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                                nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION information{};
    unsigned count = GetFileInformationByHandle(handle, &information) ? information.nNumberOfLinks : 0;
    CloseHandle(handle);
    return count;
}

void remove_empty_folders(const fs::path& folder) {
    std::vector<fs::path> folders;
    std::error_code error;
    for (auto item = fs::recursive_directory_iterator(folder, error); !error && item != fs::end(item);
         item.increment(error)) {
        if (item->is_directory(error) && !item->is_symlink(error)) {
            folders.push_back(item->path());
        }
    }
    // a folder is listed before what it holds
    for (auto inner = folders.rbegin(); inner != folders.rend(); ++inner) {
        RemoveDirectoryW(inner->c_str());
    }
}

}  // namespace disk
