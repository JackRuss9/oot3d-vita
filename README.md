# Ocarina of Time 3D for the PS Vita

A way to play **your own copy** of *The Legend of Zelda: Ocarina of Time 3D*
(Nintendo 3DS) on a PS Vita. It is not an emulator: the 3DS and the Vita have
processors of the same family, so the game's own ARM code runs directly on the
Vita's CPU. This project is everything the game expects to find around it: the
3DS's kernel and services, its graphics chip and its sound chip, written again
for the Vita.

**No game data is included**, here or in the VPK. The game is read from a file
that you dump yourself from your own cartridge.

> **Status: early, but it plays.** Tested on a real Vita: picture at 960x544,
> sound and a steady 30 fps (the speed of the original) in the places
> visited so far. The game has not been finished on it yet. See
> [What has been tested](#what-has-been-tested).

## What you need

- A PS Vita with HENkaku/h-encore and
  `libshacccg.suprx` installed, as many homebrew games ask for (the graphics programs are compiled on the console).
- Your own dump of the **European version, revision 1**, decrypted, as a
  `.3ds` or `.cci` file. Other versions do not work yet: the program checks it
  and stops.
- Optional: the **[SingleScreen](https://gamebanana.com/mods/695893)** mod, version **3.3.1**, to play on one screen.

## Installing

1. Install the VPK.
2. Copy your game to `ux0:data/oot3d/` (any name, ending in `.3ds` or `.cci`).
3. Optional: the mod for one screen. See [Using the mod](#using-the-mod).
4. Start it. The **first start takes about six minutes**, because the
   graphics programs are compiled then, with a bar on the screen. It happens only
   once. START skips the wait, and the rest is compiled while you play, with some
   stutter.

## One screen

The 3DS game keeps the map, the items and the equipment on its lower screen.
There are two ways to play:

- **With the [SingleScreen mod](https://gamebanana.com/mods/695893)** by M-1
  (rlgcarrot): hearts, buttons, minimap and menus on one screen, a free camera
  on the right stick, two more item buttons and a long list of options inside
  the game (*Mod Options*, in the save screen: 16:9, 60 fps with in-between frames, camera, HUD...). The mod is its
  author's work and is **not included**: get it from its author. This project
  only recognises version 3.3.1 (its "Emulator" files for Europe) and makes it
  run.
- **Without the mod**: the lower screen is drawn in a corner, large, or
  hidden (right stick to the left or right), and touched on the Vita's screen.

### Using the mod

1. Download **SingleScreen 3.3.1** from
   [its page on GameBanana](https://gamebanana.com/mods/695893).
2. Copy the zip to `ux0:data/oot3d/`, next to the game, **without unpacking it**.
3. Start the game. The first time it takes a little longer, because the files
   that are needed are taken out of the zip into `ux0:data/oot3d/mod/`. After
   that you can delete the zip.
4. To check it, `ux0:data/oot3d/oot3d_log.txt` says
   `single screen: yes, with the mod`.

Then, in the game:

- **Items on ZL and ZR**: open the Items screen, move the cursor to an item, and
  touch the left (ZL) or right (ZR) half of the rear pad or of the screen.
  The same touch uses the item while playing. X and Y work as always. If you
  touch the rear pad by accident, change *ZL and ZR* in Settings.
- **The mod's own options** (60 fps, camera, HUD, controls): *Mod Options*, in the
  screen for saving. *60 FPS Interpolation* draws in-between frames. On a
  Vita it stays near 60 in many places and falls in the heavier ones.
- **HD text** comes with the mod.
- **To play without it**, turn off *Single screen mod* in Settings and start again.

## Controls

| Vita | Game |
| --- | --- |
| Left stick | Circle Pad |
| Circle, Cross, Triangle, Square | A, B, X, Y (by their place on the 3DS) |
| L, R | L, R |
| START, SELECT, D-pad | the same |
| Right stick | with the mod: C-stick (camera). Without it: changes the lower screen |
| Rear touch or front touch, left and right half | with the mod: ZL and ZR. Without it, the front one touches the lower screen |
| Moving the console | aims in first person (bow, slingshot, hookshot, looking around), as on the 3DS |
| **D-pad right + Square** | Settings |
| **D-pad left + Circle** | Cheats |

## Settings

Opened with **D-pad right + Square**, and kept in
`ux0:data/oot3d/settings.txt`.

| Setting | Values | Default |
| --- | --- | --- |
| Capture with L and R | off, the picture, the picture and the last second | off |
| Draw solid things first (faster) | off, on | on |
| Gyroscope | off, on | on |
| HD text (without the mod, which has its own) | off, on | on |
| Keep vertices (faster) | off, on | on |
| Language (next start) | Auto (the console's), English, French, German, Italian, Spanish | Auto |
| Lower screen (without the mod) | small, large, hidden | small |
| Native textures (faster) | off, on | on |
| Screen | 5:3, 16:9 | 16:9 |
| Show FPS | off, on | off |
| Single screen mod (next start) | off, on | on |
| ZL and ZR (with the mod) | off, front touch, rear touch, front and rear | front and rear |

Captures are in `ux0:data/oot3d/captures/`. The `.bin` files there have data of the
game: do not publish them.

Saved games are in `ux0:data/oot3d/saves/`.

## Cheats

Opened with **D-pad left + Circle**, all off at first, kept with the settings.

| Cheat | What it does |
| --- | --- |
| Endless arrows, bombs, seeds... | also bombchus, sticks, nuts |
| Endless hearts |  |
| Endless magic |  |
| Fly up | L and Circle together |
| Giant's knife never breaks |  |
| Rupees, always full | as many as the wallet holds |
| Small keys: always one | in each dungeon |
| Time stands still | the day does not go on |

## What has been tested

- On a Vita: the first areas, with and without the mod for one screen: picture,
  sound, menus and speed (30 fps, and 40 to 60 with the mod's 60 fps option).
- On a PC, with the same code under `qemu-arm`: every scene of the game was
  visited as a child and as an adult, with and without the mod, looking for
  crashes and missing graphics programs. (One visit as a child that the game never
  makes ends the program, in its original place too.)

Known gaps: there is no 3D effect or StreetPass.

If something fails, the files that help are `oot3d_log.txt`, `oot3d_out.txt`
and `oot3d_new_shaders.txt`, all in `ux0:data/oot3d/`.

## How it works

See [NOTES.md](NOTES.md).

## Building

With [VitaSDK](https://vitasdk.org/) (and its `vitaShaRK` package):

```sh
cmake -S . -B build && make -C build     # build/ctr.vpk
```

`pc.sh` makes a PC program (run with `qemu-arm`) used to look for errors.
`tools/` has the scripts that made the two tables in `src/`. They need your own
`code.bin` and copy of the mod. The tables hold positions only, not data.

## Credits

[OoT3D_Randomizer](https://github.com/gamestabled/OoT3D_Randomizer) (MIT) for where the game keeps what the cheats change.

- Nintendo and Grezzo: the game.
- [Azahar](https://github.com/azahar-emu/azahar) and Citra, and
  [3dbrew](https://www.3dbrew.org/): what is known about how the 3DS works. The
  code here was written for this project and checked against them.
- [TriAevum](https://github.com/coccofresco/TriAevum): the native PC port that
  gave the idea.
- M-1 (rlgcarrot): the SingleScreen mod.
- [vitaShaRK](https://github.com/Rinnegatamante/vitaShaRK) by Rinnegatamante,
  and [VitaSDK](https://vitasdk.org/).
- Made by [JackRuss9](https://github.com/JackRuss9) with Claude (Anthropic).

## License

GPL-3.0-or-later. See [LICENSE](LICENSE). This is a fan project, not
affiliated with or endorsed by Nintendo.
