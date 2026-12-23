// 480x272 home: Bambuddy connection, fleet counts, Printers and Assign.
#pragma once
#include "bambuddy.h"

void home_open();
void home_close();
bool home_showing();
void home_draw(const Roster &r);
bool home_assign_wanted(); // true once, after Assign is tapped
