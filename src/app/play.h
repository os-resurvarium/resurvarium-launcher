// Play: the release report, runtime.cfg, then the game from the launcher's own folder.
#pragma once

namespace play {

void start();  // a quick check first, which repairs what changed, then launch()
void launch();
void watch();  // the window's timer
void close_stuck();

}  // namespace play
