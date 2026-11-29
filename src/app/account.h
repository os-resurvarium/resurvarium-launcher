// The player's account on the website: sign-in, the card, the players list, Discord's status and Join.
#pragma once
#include <string>

namespace account {

struct Reply;  // delivered to the window as WM_APP_ACCOUNT

void apply(Reply* reply);  // on the window's thread; deletes `reply`

void sign_in(const std::string& email, std::string password);
void sign_out();
void refresh_profile();
void refresh_presence();
void ask_players();

// A Join clicked in Discord: the game starts if it can, then the squad leader's invitation reaches it.
void join(const std::string& secret);  // a Discord Join: the page asks before anything starts
void answer_join(bool yes);
void send_join();  // retried by the window's timer until the server has sent the invitation

// Tells the server which signed release the game files are. Fire and forget: a start never waits for it.
void report_start(long long release);

void clear_presence();

}  // namespace account
