// Cheats, each with a place in the menu (D-pad left and Circle): off unless the player wants them
#pragma once
struct Cheats { bool ammo, hearts, jump, keys, knife, magic, rupees, time; }; extern Cheats gCheats;
void cheatsApply(); // each 60th of a second, on the program's thread
void cheatsHooks();
void cheatsTurn(unsigned* r);
