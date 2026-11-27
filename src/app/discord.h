// The player's Discord status (Rich Presence) over Discord's local pipe, without Discord's SDK.
#pragma once
#include <functional>
#include <string>

namespace discord {

// on_join(secret) runs on the connection's thread.
void start(std::function<void(const std::string&)> on_join);

// Empty clears the status; the latest call wins.
void set(const std::string& activity);

}  // namespace discord
