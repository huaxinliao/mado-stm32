# Host simulator for the STM32469I-Discovery mado port (macOS / Linux)
#   make test   -> scripted click/drag test + screenshots (needs only a C compiler)
#   make run    -> interactive window, mouse = finger  (needs SDL2: brew install sdl2)

PRJ  := ..
FATFS := $(PRJ)/third_party/STM32CubeF4/Middlewares/Third_Party/FatFs/src
MAIN := $(PRJ)/firmware/Core/Src/main.c
CC   ?= cc
CFLAGS := -std=gnu11 -O2 -g -w -Ifake -I. -I$(PRJ) -I$(PRJ)/mado/include -I$(PRJ)/apps -I$(PRJ)/third_party/lodepng \
          -I$(PRJ)/firmware/fatfs -I$(FATFS) -DASSET_PATH='"assets/"' -Dgettimeofday=sim_gettimeofday

MADO := $(filter-out %/image-jpeg.c %/draw-pixman.c %/screen-ops.c, $(wildcard $(PRJ)/mado/src/*.c)) \
        $(PRJ)/third_party/lodepng/lodepng.c
APPS := $(wildcard $(PRJ)/apps/*.c)
SRCS := sim_common.c ff_shim.c $(PRJ)/mado/backend/backend_stm32.c $(MADO) $(APPS)

SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null || pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell sdl2-config --libs   2>/dev/null || pkg-config --libs   sdl2 2>/dev/null)

all: test

# gettimeofday() is routed to the backend's _gettimeofday() (HAL_GetTick based),
# so twin timeouts and the clock run on simulated SysTick, exactly like the board.

# load_background(), touch_poll() and init_demo_apps() are taken verbatim from firmware/Core/Src/main.c,
# so the simulator always tests the code that goes on the board.
extracted_main.inc: $(MAIN) Makefile
	sed -n '/^static twin_pixmap_t \*load_background/,/^}/p' $(MAIN) > $@
	sed -n '/^\/\* mado demo apps/,/^$$/p' $(MAIN) >> $@
	sed -n '/^static void init_demo_apps/,/^int main(void)/p' $(MAIN) | sed '$$d' >> $@
	@grep -q 'touch_poll(twin_context_t' $@ || (echo "could not find touch_poll() in $(MAIN)"; rm -f $@; exit 1)

sim_test: extracted_main.inc sim_test.c $(SRCS)
	$(CC) $(CFLAGS) sim_test.c $(SRCS) -lm -o $@

sim_sdl: extracted_main.inc sim_sdl.c $(SRCS)
	@test -n "$(SDL_LIBS)" || (echo "SDL2 not found. On macOS: brew install sdl2"; exit 1)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) sim_sdl.c $(SRCS) $(SDL_LIBS) -lm -o $@

test: sim_test
	./sim_test

run: sim_sdl
	./sim_sdl

clean:
	rm -rf sim_test sim_sdl *.dSYM extracted_main.inc *.bmp

.PHONY: all test run clean
