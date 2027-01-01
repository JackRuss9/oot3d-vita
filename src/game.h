// What is this game's own in the parts that all of these ports have alike (pica, render, shader, gxm, moment)
#pragma once
#define GAME_LOWER_FIRST 0     // the lower screen is drawn before the upper one: a picture is complete only with the upper one
#define GAME_LOWER_AS_UPPER 0  // something on the lower screen is drawn as if it were the upper one
#define GAME_KEEP_DEPTH 1      // the upper screen is often gone on with after something was drawn elsewhere
#define GAME_SMALLS 0          // the last pictures, small, are kept to be looked at (17 MB, and 18 for what was drawn): with the mod there is no place for it
#define GAME_MAIN_SHOWN 1      // it clears by drawing, not by filling: its upper screen is where it is shown from
#define GAME_UNNOTICED 1       // vertices written with no notice: the pieces of the file menu and others
