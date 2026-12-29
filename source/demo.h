// Class demonstrations.
// A scene's ["demo",
// class, level] dresses the hero as that class for a moment: its gear for the level, its skills learned and on the bar,
// ammunition in the bag. Everything the hero was (stats, gear, skills, talents, the bag) is kept aside and put back by
// Demo_End (the next "demo_end" step, or the scene ending or being skipped). While a demo is on, nothing is saved and
// monsters can't die (they take the hits and fill up again), so it earns no kills, EXP, drops or quest credit.
#pragma once
#include <nds.h>

void Demo_Start(u8 classId, u16 level);
void Demo_End(void);
bool Demo_Active(void);
