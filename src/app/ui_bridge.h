// The WebView2 page served from this exe: {type, ...} messages out, {cmd, ...} commands in.
#pragma once
#include <string>

namespace ui {

// Once the view is ready the first check starts.
void create_view();

void resize();

void post(const std::string& message);
void send_state();
void send_server();
void send_account();

}  // namespace ui
