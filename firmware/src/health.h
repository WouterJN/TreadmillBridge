#pragma once
// Crash-loop protection: if the firmware crashes (panic / watchdog) 3 times in a row before it has run 2 minutes,
// the bridge boots the previous firmware again (the other OTA slot). A normal restart or power-on resets the count.
void healthSetup();  // call first in setup()
void healthLoop();
