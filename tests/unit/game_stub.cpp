// A stand-in for the game in game_log_test: a windowed program that logs as the 0.69d client does, then ends or
// hangs. Like the client (its initialize_console) it attaches to its parent's console and then writes every line,
// unbuffered, to the C runtime's stdout (the handle the process was started with) and to the console's output.
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <cstring>

namespace {

FILE* console = nullptr;

void log_line(const char* text, const char* detail) {
    std::fprintf(stdout, "%s%s\n", text, detail);
    if (console) {
        std::fprintf(console, "%s%s\n", text, detail);
    }
}

}  // namespace

int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR command_line, _In_ int) {
    AttachConsole(ATTACH_PARENT_PROCESS);  // never a console of its own: a test must not open a window
    int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(GetStdHandle(STD_OUTPUT_HANDLE)), _O_TEXT);
    if (descriptor != -1) {
        console = _fdopen(descriptor, "w");
        setvbuf(console, nullptr, _IONBF, 0);
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    log_line("stub: started with ", command_line);
    if (std::strstr(command_line, "hang.example")) {
        Sleep(60000);  // a stuck game: the test ends it
    }
    Sleep(200);
    log_line("stub: ended", "");
    return 0;
}
