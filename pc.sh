# The program on a PC with qemu-arm, for looking at it with no console: pc.sh ref (where the 3DS has it), X=-DCTR_MOVED pc.sh moved (elsewhere, as on the Vita)
set -e; cd "$(dirname "$0")/src"; mkdir -p ../../run
arm-linux-gnueabihf-g++ -std=c++17 -g -O2 -marm -march=armv7-a -mfpu=neon -Wall -Wno-psabi -static $X -Wl,-Ttext-segment=0x40000000 kernel.cpp memory.cpp program.cpp mod.cpp services.cpp pica.cpp dsp.cpp render.cpp shader.cpp text.cpp cheats.cpp main_pc.cpp start.S -o ../../run/${1:-host}
