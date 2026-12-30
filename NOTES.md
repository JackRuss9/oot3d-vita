# How it works

Nothing of the game is in this repository. What is here is the 3DS that the game
finds around itself.

## The program (`src/program.cpp`, `src/memory.cpp`)

- The 3DS's ARM11 (ARMv6K, VFPv2) and the Vita's Cortex-A9 (ARMv7, NEON) run the
  same user code. `code.bin` is read from the player's own image at each start,
  unpacked and put in memory that may hold instructions
  (`sceKernelAllocMemBlockForVM`).
- The Vita does not give the addresses that the game was linked for (0x100000 on), so
  the program is **moved**: `src/table_eur.inc` lists the 32424 words that hold
  one of its own addresses, and 32 more that hold the 3DS's memory areas. They
  are positions only, found with `tools/mktab.py`. The words themselves come from
  the player's copy.
- `svc`, the reads of the thread's own area (`mrc p15`) and the old barriers are
  replaced by branches to small stubs, or by the ARMv7 instructions.

## The kernel (`src/kernel.cpp`, `src/start.S`)

- The game's threads are stacks of ours, all on one thread of the Vita. Another
  one comes to the front only inside a call, as on the 3DS's single core for
  programs.
- The Vita ends a program whose stack pointer is outside its thread's stack. All
  of these stacks are therefore inside the main thread's own.

## The services (`src/services.cpp`)

The files of the cartridge, saves, buttons, the screens' queue, the settings, the
sound chip's door, and `ir:rst` (the New 3DS's second stick, ZL and ZR).

The gyroscope and the accelerometer are the Vita's, turned to the 3DS's axes, at the 3DS's hundred
readings a second. Saves are written by another thread: only the program's thread that asked waits.

## The picture (`src/pica.cpp`, `src/render.cpp`, `src/shader.cpp`, `vita/gxm.cpp`)

- The game writes lists of commands for the PICA200. They are read, and each draw is
  made again with GXM at 960x544.
- The PICA200's vertex program and its six colour stages become Cg text, compiled on the
  console. `shaders.txt` lists the *settings* of the combinations the game uses
  (found by visiting every scene on a PC), so that all are ready before playing.
  Any other is written to `oot3d_new_shaders.txt`.

- On the PICA200 nothing multiplied by infinite is nothing. On other chips it is no number,
  and the draw disappears (the menus' cursor did, at depth 0). `1 / x` therefore stops at a very
  big number.
- A blend by a constant alpha, which GXM does not have, is made by giving that alpha to the
  colour.
- Large textures are kept by what is in them, because the program has the same font at two places
  and loads it again with each menu. Those with only an alpha take one byte for each point.
- Textures live in 77 MB of video memory. Those not used lately are given up when it is 80 % full.

## The sound (`src/dsp.cpp`, `vita/audio.cpp`)

The sound chip's own program is not run. What it does for the game (24 voices,
ADPCM, filters, mixing, delay) is written again and runs on another core.

## The cores

| Core | Work |
| --- | --- |
| 0 | the game |
| 1 | the picture: reading the lists, preparing the draws |
| 2 | sound, files, compiling |

## The mod for one screen (`src/mod.cpp`, `src/program.cpp`)

- The player gives the SingleScreen 3.3.1 zip, or its folder. The right `code.ips` is
  recognised by a hash. Nothing of it is in this repository.
- The patch adds 310 KB of code and data at 0x5C7000, which has to be moved like
  the rest: `src/table_mod.inc` has 2343 positions, found by comparing the
  payloads for Europe and Korea (the same source, linked at two addresses), and 40
  special ones:
  - addresses kept **divided by four** (`add r3, r0, r3; lsl r3, #2`),
  - addresses made with small numbers (`add r3, r3, #0x530000`), now made in a stub,
  - negated addresses,
  - the 3DS's shared memory.
- It stays at the same distance from the program as on the 3DS, so the branches
  between the two need no change.
- Its files are put among the cartridge's: the list of files is made again in memory
  with the new names, and reads that fall behind the cartridge's own end go to the
  mod's folder.

## Looking for errors on a PC

`pc.sh` makes the same program for Linux on ARM (`qemu-arm`), without a picture:

- `ref` has everything where the 3DS has it, and `moved` elsewhere, as on the Vita.
  Both play the same buttons (`-m seed`) and at the end all of their memory must be
  the same, but for the addresses (`CTR_STATE=file`).
- `LEARN=1` reports each use of an address that was not moved.
- `-g first:last` walks through the scenes. `-l file` keeps the recipes of the
  graphics programs, and `-d N` keeps frames that `pc/gl.cpp` draws with OpenGL.
- `-o folder` looks for the mod there.
