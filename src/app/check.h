// The check at start and after every change; it writes nothing but runtime.cfg once the folder is complete.
#pragma once
#include <string>

namespace check {

struct Found;

// Starts a check unless one or a job runs.
void start(bool install_mods = false);

// On the window's thread; deletes `found`.
void apply(Found* found);

void refresh_server();

// launcher.json, or empty when the website did not answer.
std::string fetch_server(const std::string& site, const std::string& language);

}  // namespace check
