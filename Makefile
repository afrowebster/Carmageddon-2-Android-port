CC ?= clang
OPT ?= -O2
# -Wno-format-truncation: the truncating snprintf calls (paths, names) are deliberate
CFLAGS = $(OPT) -g -fno-strict-aliasing -fwrapv -Wall -Wno-unused-label -Wno-unused-variable -Wno-unused-but-set-variable \
         -Wno-unused-function -Wno-parentheses-equality -Wno-format-truncation -Iruntime $(shell sdl2-config --cflags)
LDLIBS = $(shell sdl2-config --libs) -lGLESv2 -lm -lpthread -lz
GEN_SRC = $(wildcard gen/exe/*.c gen/bdd/*.c)
RT_SRC = runtime/rt.c runtime/heap.c runtime/game_glue.c $(wildcard win32/*.c) c2/gamestate.c c2/widescreen.c c2/racescreen.c c2/touchcontrols.c c2/gamecontrols.c \
         platform/plat_sdl.c platform/framepacing.c platform/settings.c platform/main_desktop.c platform/touch.c platform/audio.c
OBJ = $(patsubst %.c,build/%.o,$(GEN_SRC) $(RT_SRC))

carma2: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDLIBS)

build/gen/%.o: gen/%.c runtime/lifted.h runtime/cpu.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(dir $<) -c -o $@ $<

build/%.o: %.c runtime/*.h win32/*.h platform/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# tests of single modules, through their interfaces (no game data needed)
test: build/tests/gamestate_test build/tests/widescreen_test build/tests/racescreen_test build/tests/touchcontrols_test build/tests/gamecontrols_test build/tests/glidedraw_test build/tests/framepacing_test build/tests/framestats_test
	build/tests/gamestate_test
	build/tests/widescreen_test
	build/tests/racescreen_test
	build/tests/touchcontrols_test
	build/tests/gamecontrols_test
	build/tests/glidedraw_test
	build/tests/framepacing_test
	build/tests/framestats_test

build/tests/gamestate_test: tests/gamestate_test.c c2/gamestate.c c2/gamestate.h runtime/*.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -Iruntime -o $@ tests/gamestate_test.c c2/gamestate.c -lm

build/tests/widescreen_test: tests/widescreen_test.c c2/widescreen.c c2/widescreen.h c2/gamestate.h runtime/*.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -Iruntime -o $@ tests/widescreen_test.c c2/widescreen.c -lm

build/tests/racescreen_test: tests/racescreen_test.c c2/racescreen.c c2/racescreen.h c2/widescreen.c c2/widescreen.h c2/gamestate.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -Iruntime -o $@ tests/racescreen_test.c c2/racescreen.c c2/widescreen.c -lm

build/tests/touchcontrols_test: tests/touchcontrols_test.c c2/touchcontrols.c c2/touchcontrols.h c2/racescreen.c c2/racescreen.h c2/widescreen.c c2/widescreen.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -Iruntime -o $@ tests/touchcontrols_test.c c2/touchcontrols.c c2/racescreen.c c2/widescreen.c -lm

build/tests/gamecontrols_test: tests/gamecontrols_test.c c2/gamecontrols.c c2/gamecontrols.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -o $@ tests/gamecontrols_test.c c2/gamecontrols.c

build/tests/glidedraw_test: tests/glidedraw_test.c win32/glidedraw.c win32/glidedraw.h c2/widescreen.c c2/widescreen.h c2/gamestate.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -o $@ tests/glidedraw_test.c win32/glidedraw.c c2/widescreen.c -lm

build/tests/framepacing_test: tests/framepacing_test.c platform/framepacing.c platform/framepacing.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -o $@ tests/framepacing_test.c platform/framepacing.c

build/tests/framestats_test: tests/framestats_test.c win32/framestats.c win32/framestats.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g -Wall -o $@ tests/framestats_test.c win32/framestats.c -lm

.PHONY: test clean
clean:
	rm -rf build carma2
