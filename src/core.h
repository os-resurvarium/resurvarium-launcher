// Helpers shared by the starter and the launcher.
#pragma once
#include <filesystem>
#include <string>

namespace core {

std::wstring widen(const std::string& text);
std::string narrow(const std::wstring& text);
std::filesystem::path own_folder();
std::string read_file(const std::filesystem::path& path);
std::string sha256_hex(const std::string& data);
// The voice-over language the original launcher chose, as -localization takes it.
std::string language_of(const std::filesystem::path& launcher_cfg);
// One of the ten names language_of returns.
bool known_language(const std::string& name);

}  // namespace core
