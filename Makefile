# GRAIN - Mac (tests) and TrimUI Brick Pro (aarch64, glibc 2.33)
SRC   = src/main.c src/grain.c src/fx.c src/aout.c src/midi.c src/gfx.c
HOST ?= root@10.0.0.189
SSH   = ssh -i ~/.ssh/id_ed25519_40xxv
PAK   = /mnt/SDCARD/Tools/tg5040/TERRA.pak

build/grain: $(SRC) src/grain.h src/aout.h src/fx.h src/midi.h src/gfx.h
	@mkdir -p build
	cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation $$(sdl2-config --cflags) -o $@ $(SRC) $$(sdl2-config --libs) -lSDL2_ttf -lm -lpthread -ldl

arm64:
	@mkdir -p build-arm64
	COPYFILE_DISABLE=1 tar c src | docker run -i --rm --platform linux/arm64 ubuntu:20.04 sh -c \
	 "mkdir /w && cd /w && tar x && (apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq build-essential libsdl2-dev libsdl2-ttf-dev libasound2-dev) >&2 && \
	  cc -O2 -std=gnu11 -DHAVE_ALSA -Wall -Wno-unused-parameter \$$(sdl2-config --cflags) -o grain.elf $(SRC) \$$(sdl2-config --libs) -lSDL2_ttf -lasound -lpthread -ldl -lm >&2 && tar c grain.elf" | tar x -C build-arm64

deploy: arm64
	test -f build-arm64/grain.elf
	$(SSH) $(HOST) 'mkdir -p $(PAK)'
	cp legacy/grain-sdl.elf build-arm64/grain-sdl.elf
	COPYFILE_DISABLE=1 tar c launch.sh font.ttf -C build-arm64 grain.elf grain-sdl.elf | $(SSH) $(HOST) 'tar x -o -C $(PAK) && sync'

shot: build/grain
	GRAIN_SHOT=/tmp/grain.bmp GRAIN_DATA=/tmp/graindata GRAIN_REC=/tmp/grainrec ./build/grain
