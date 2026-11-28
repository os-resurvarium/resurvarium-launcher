#include "build.h"

#include <windows.h>

#include "../../src/common.h"

namespace runtime::build {

bool headers_match(const void* image) {
    const auto* bytes = static_cast<const unsigned char*>(image);
    const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(image);
    if (!image || dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return false;
    }
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(bytes + dos->e_lfanew);
    return headers->Signature == IMAGE_NT_SIGNATURE &&
           headers->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
           headers->FileHeader.TimeDateStamp == KNOWN_EXE_TIMESTAMP &&
           headers->OptionalHeader.SizeOfImage == KNOWN_EXE_IMAGE_SIZE;
}

bool known() {
    const void* exe = GetModuleHandleW(nullptr);
    return exe == reinterpret_cast<const void*>(IMAGE_BASE) && headers_match(exe);
}

}  // namespace runtime::build
