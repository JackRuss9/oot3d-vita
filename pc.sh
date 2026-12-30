set -e; cd /home/claude/oot3d/port/src
arm-linux-gnueabihf-g++ -std=c++17 -g -O2 -marm -march=armv7-a -mfpu=neon -Wall -Wno-psabi -static $X -Wl,-Ttext-segment=0x40000000 kernel.cpp memory.cpp program.cpp services.cpp pica.cpp dsp.cpp render.cpp shader.cpp main_pc.cpp start.S -o ../../run/${1:-host}
