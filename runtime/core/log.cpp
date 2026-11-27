#include "log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <io.h>
#include <mutex>

namespace runtime::log {
namespace {

FILE* log_file = nullptr;
std::mutex write_lock;  // the game's threads log too (file opens, movie frames)

}  // namespace

void open(const std::wstring& path) {
    if (path.empty()) {
        return;
    }
    log_file = _wfopen(path.c_str(), L"a");
    // a hard link may be Steam's file, which is never written into
    BY_HANDLE_FILE_INFORMATION information{};
    HANDLE handle = log_file ? reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(log_file))) : INVALID_HANDLE_VALUE;
    if (handle != INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle, &information) &&
        information.nNumberOfLinks > 1) {
        close();
    }
}

void close() {
    if (log_file) {
        fclose(log_file);
        log_file = nullptr;
    }
}

void line(const char* format, ...) {
    if (!log_file) {
        return;
    }
    std::lock_guard<std::mutex> guard(write_lock);
    SYSTEMTIME now;
    GetLocalTime(&now);
    fprintf(log_file, "%02d:%02d:%02d.%03d ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    va_list arguments;
    va_start(arguments, format);
    vfprintf(log_file, format, arguments);
    va_end(arguments);
    fputc('\n', log_file);
    fflush(log_file);
}

}  // namespace runtime::log
