// Which network this PC is on, so a connection check made on one is not trusted on another.
#pragma once
#include <string>

namespace network {

// A text that changes when Windows' set of connected networks does (another Wi-Fi, a cable, a VPN on or off):
// a hash of Windows' own network ids. Empty when Windows does not say; nothing of it leaves the PC.
std::string current();

}  // namespace network
