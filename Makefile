# NumPlay (light edition): one launcher app with 22 games, for the NumWorks.
#
#   make            build/data/NumPlay.nwa
#   make check      link NumPlay like the calculator does: its size (<= SIZE_LIMIT) and every game's RAM
#   make test       every game's unit tests on this computer, and the launcher's
#   make emu        run NumPlay.nwa in the ARM emulator (tools/emu.py)
#   make clean
#
# Needs arm-none-eabi-gcc (with newlib), Node.js for nwlink and Python 3 with Pillow (python3 tools/setup.py).

NWLINK ?= npx --yes -- nwlink@1.0.0
ARM_CC = arm-none-eabi-gcc
ARM_LD = arm-none-eabi-ld
ARM_OBJCOPY = arm-none-eabi-objcopy
PY ?= python3
B = build/data
# Conventional games honor a configurable output directory; special layouts are kept local.
GAMES_REDIRECT = amongus angrybirds blockblast breakout chess coreball dinorun dune flappybird g2048 hillclimb numblocks pacman polytrack snake stickmanhook subway suika towerblock
GAMES_OUT = dinorun
GAME_REDIRECT_ARG = $(if $(filter $(1),$(GAMES_OUT)),OUT=../../$(B)/games/$(1),BUILD_DIR=../../$(B)/games/$(1))
# the RAM the oldest calculator software that runs apps gives them (23.2), and custom builds of 25.2
RAM_LIMIT = 148928
CUSTOM_RAM = 133652
# NumPlay.nwa must stay under 1900 KB once installed
SIZE_LIMIT = 1945600

EADK_CFLAGS := $(shell $(NWLINK) eadk-cflags-device)

.DEFAULT_GOAL := all
.SECONDEXPANSION:

# Per-game facts (order, colours) come from games/games.json.
$(B)/games.mk: games/games.json tools/games_mk.py | $(B)
	$(PY) tools/games_mk.py $< > $@
-include $(B)/games.mk
# the big games that build as a NumPlay module (a `module` target in their Makefile): they share the launcher's
# C library, maths, C++ runtime, drawing and fonts (the kit's base.o); the others still come from their own .nwa
XL_NWA := $(foreach g,$(XL_GAMES),$(if $(shell grep -qE '^module:' games/$(g)/Makefile && echo y),,$(g)))

LAUNCHER_SRC = $(wildcard launcher/src/*.c)
LAUNCHER_H = $(wildcard launcher/src/*.h games/common/*.h)
VERSION := $(shell cat VERSION)
ARM_CFLAGS = -std=gnu11 $(EADK_CFLAGS) -DNP_VERSION='"$(VERSION)"' -Os -Wall -Wextra -Wno-unused-parameter -fno-math-errno \
  -fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections -Ilauncher/src

.PHONY: all check test emu clean FORCE
all: $(B)/NumPlay.nwa

$(B):
	mkdir -p $(B)/modules $(B)/gen $(B)/arm $(B)/variant

# ------------------------------------------------------------------ modules
# Each game builds itself as a partially linked object (its own Makefile's
# `module` target), then becomes a NumPlay module: one block of flash, its RAM
# moved into the shared arena, `main` renamed np_<game>_main.
MOD_numdash = games/numdash/build/module.o
MOD_crossyroad = games/crossyroad/output/module.o
MOD_numdrive = games/numdrive/output/device/module.o
MOD_chess = $(B)/games/chess/module.o
ENTRY = main

# A big game (XL_GAMES) becomes one from its own .nwa, which has its libraries in it. Its heap is the
# RAM after its own in the arena: its _heap_start is np_<game>_heap and its malloc's _sbrk the launcher's.
$(B)/modules/%.o: FORCE | $(B)
	@if [ -n "$(filter $*,$(XL_NWA))" ]; then $(MAKE) --no-print-directory -C games/$* build NWLINK="$(NWLINK)" $(if $(filter $*,$(GAMES_REDIRECT)),$(call GAME_REDIRECT_ARG,$*),); \
	else $(MAKE) --no-print-directory -C games/$* module NWLINK="$(NWLINK)" $(if $(filter $*,$(GAMES_REDIRECT)),$(call GAME_REDIRECT_ARG,$*),); fi
	$(ARM_LD) -r -d -z noexecstack --force-group-allocation -T tools/module.ld $(MOD_$*) -o $(B)/modules/$*.1.o
	$(ARM_OBJCOPY) --keep-global-symbol=$(or $(ENTRY_$*),$(ENTRY)) \
	  --redefine-sym eadk_keyboard_scan=np_keyboard_scan --redefine-sym eadk_event_get=np_event_get \
	  --redefine-sym eadk_display_draw_string=np_display_draw_string \
	  --redefine-sym _heap_start=np_$*_heap --redefine-sym _sbrk=np_sbrk \
	  $(B)/modules/$*.1.o $(B)/modules/$*.2.o
	$(PY) tools/npmodule.py $(B)/modules/$*.2.o $@ --game $* --index $(INDEX_$*) \
	  --entry $(or $(ENTRY_$*),$(ENTRY)) --json $(B)/modules/$*.json

# games in the standard layout (see tools/games_mk.py)
$(foreach g,$(STD_GAMES),$(eval MOD_$(g) = $(if $(filter $(g),$(GAMES_REDIRECT)),$(B)/games/$(g)/module.o,games/$(g)/output/module.o))$(eval SIM_$(g) = $(if $(filter $(g),$(GAMES_REDIRECT)),$(B)/games/$(g)/sim-module.o,games/$(g)/output/sim-module.o)))

MODULES = $(foreach g,$(GAMES),$(B)/modules/$(g).o)


# ------------------------------------------------------------------ generated glue
$(B)/gen/numplay.ld: games/games.json tools/gen_games.py $(foreach g,$(GAMES),$(B)/modules/$(g).o)
	$(PY) tools/gen_games.py games/games.json $(B)/modules $(B)/gen

# ------------------------------------------------------------------ the kit
# NumPlay.nwa is linked from a kit, the same pieces the customizer website links in the browser
# for a NumPlay with the games you pick (site/): base.o, the launcher with every library function
# a game calls; arena.o, the RAM the games share; the app's name and icon; and one object per game
# with its module, its entry in the launcher's table, its screenshots and the marks of its block.
# Games marked "default": false in games.json (OPTIONAL_GAMES) are only in the kit, and so are the big
# games (XL_GAMES, "xl": true), for calculators with Enlarged Extra Apps: a NumPlay with several of them.
KIT = $(B)/kit
KIT_ALL = $(GAMES)
LAUNCHER_OBJS = $(patsubst launcher/src/%.c,$(B)/arm/%.o,$(LAUNCHER_SRC))
KIT_GAMES = $(foreach g,$(KIT_ALL),$(KIT)/games/$(g).o)
NP_GAMES = $(foreach g,$(GAMES),$(KIT)/games/$(g).o)
KIT_LINK = -r --gc-sections -z noexecstack -e main -u eadk_app_name -u eadk_app_icon -u eadk_api_level

$(B)/arm/%.o: launcher/src/%.c $(LAUNCHER_H) VERSION | $(B)
	$(ARM_CC) $(ARM_CFLAGS) -flto -c $< -o $@
$(B)/arm/entry_%.o: $(B)/gen/numplay.ld launcher/src/np.h
	$(ARM_CC) $(ARM_CFLAGS) -c $(B)/gen/entry_$*.c -o $@
$(B)/arm/marks_%.o: $(B)/gen/numplay.ld
	$(ARM_CC) $(EADK_CFLAGS) -c $(B)/gen/marks_$*.s -o $@
$(B)/arm/arena.o: $(B)/gen/numplay.ld
	$(ARM_CC) $(EADK_CFLAGS) -c $(B)/gen/arena.s -o $@
$(KIT)/games/%.o: $(B)/modules/%.o $(B)/arm/entry_%.o $(B)/arm/marks_%.o
	@mkdir -p $(KIT)/games
	$(ARM_LD) -r -z noexecstack $^ -o $@
# Every symbol a game needs from the C library, libm or libgcc goes in base.o; each stays a
# section of its own (tools/kit_base.ld), so the final link keeps only those its games call.
# The big games bring their libraries along: they only call the launcher (KIT_API, which tools/kit.py
# checks), so base.o is the same without them.
KIT_API = numplay_launcher np_keyboard_scan np_event_get np_display_draw_string np_sbrk
KIT_SMALL = $(foreach g,$(filter-out $(XL_NWA),$(GAMES)),$(KIT)/games/$(g).o)
$(KIT)/base.o: $(LAUNCHER_OBJS) $(KIT_SMALL) tools/kit_base.ld
	$(ARM_CC) $(ARM_CFLAGS) -nostartfiles --specs=nano.specs -Wl,--relocatable -Wl,--unique -Wl,--gc-sections \
	  -Wl,-e,main -Wl,-u,eadk_api_level -Wl,-T,tools/kit_base.ld -flinker-output=nolto-rel $(LAUNCHER_OBJS) \
	  $(foreach s,$(KIT_API),-Wl,-u,$(s)) \
	  $$(arm-none-eabi-nm -u $(KIT_SMALL) | awk '$$1 == "U" || $$1 == "w" {print "-Wl,-u," $$2}' | sort -u) -lm -lgcc -lsupc++_nano -o $@


# ------------------------------------------------------------------ the big games: each from its own .nwa
APP_numdash = games/numdash/build/numdash.nwa:NumDash.nwa
APP_crossyroad = games/crossyroad/output/crossyroad.nwa:CrossyRoad.nwa
APP_numdrive = games/numdrive/output/device/numdrive.nwa:NumDrive.nwa
APP_chess = $(B)/games/chess/chess.nwa:NumChess.nwa
APP_subway = $(B)/games/subway/subway.nwa:SubwaySurfers.nwa
APP_hillclimb = $(B)/games/hillclimb/hillclimb.nwa:HillClimbRacing.nwa
APP_stickmanhook = $(B)/games/stickmanhook/stickmanhook.nwa:StickmanHook.nwa
APP_dune = $(B)/games/dune/dune.nwa:Dune.nwa
APP_angrybirds = $(B)/games/angrybirds/angrybirds.nwa:AngryBirds.nwa
APP_polytrack = $(B)/games/polytrack/polytrack.nwa:PolyTrack.nwa
APP_amongus = $(B)/games/amongus/amongus.nwa:AmongUs.nwa
$(foreach g,$(XL_NWA),$(eval MOD_$(g) = $$(word 1,$$(subst :, ,$$(APP_$(g))))))
$(foreach g,$(filter-out $(XL_NWA),$(XL_GAMES)),$(eval MOD_$(g) = $(B)/games/$(g)/module.o))

# ------------------------------------------------------------------ NumPlay.nwa
NAME_NumPlay = "NumPlay"
ICON_NumPlay = launcher/assets/icon.png
.SECONDARY: $(B)/variant/NumPlay-name.o $(B)/variant/NumPlay-icon.o \
  $(foreach g,$(KIT_ALL),$(B)/arm/entry_$(g).o $(B)/arm/marks_$(g).o)
$(B)/variant/%-name.o: launcher/app_name.c Makefile | $(B)
	mkdir -p $(B)/variant
	$(ARM_CC) $(ARM_CFLAGS) '-DNP_APP_NAME=$(NAME_$*)' -c $< -o $@
$(B)/variant/%-icon.o: $$(ICON_$$*) | $(B)
	mkdir -p $(B)/variant
	$(NWLINK) png-icon-o $< $@

$(B)/NumPlay.nwa: $(KIT)/base.o $(B)/arm/arena.o $(NP_GAMES) $(B)/variant/NumPlay-name.o $(B)/variant/NumPlay-icon.o
	$(ARM_LD) $(KIT_LINK) -T $(B)/gen/numplay.ld $(KIT)/base.o $(B)/arm/arena.o \
	  $(B)/variant/NumPlay-name.o $(B)/variant/NumPlay-icon.o $(NP_GAMES) -o $@
	arm-none-eabi-strip --strip-unneeded $@
	$(PY) tools/sizes.py $@ $(B)/modules

check: $(B)/NumPlay.nwa
	@x=$$(cat $(B)/gen/arena_extra); \
	  $(NWLINK) nwa-bin --ram-length $$(( $(CUSTOM_RAM) - x )) $(B)/NumPlay.nwa $(B)/NumPlay.bin >/dev/null || \
	  { echo "a game of NumPlay needs more RAM than custom builds of 25.2 give apps ($(CUSTOM_RAM) bytes)"; exit 1; }; \
	  n=$$(wc -c < $(B)/NumPlay.bin); \
	  echo "NumPlay.nwa installs as $$n bytes ($$((n / 1024)) KB; limit $$(( $(SIZE_LIMIT) / 1024 )) KB, $$(( ($(SIZE_LIMIT) - n) / 1024 )) KB to spare)"; \
	  [ $$n -le $(SIZE_LIMIT) ] || { echo "NumPlay.nwa is bigger than $(SIZE_LIMIT) bytes"; exit 1; }

# ------------------------------------------------------------------ tests
test:
	@for g in $(GAMES); do if grep -qE '^test:' games/$$g/Makefile; then echo "== $$g"; \
	  $(MAKE) --no-print-directory -C games/$$g test || exit 1; fi; done

emu: $(B)/NumPlay.nwa
	$(PY) tools/emu.py $< --ms 4000 --shots 3000 --out $(B)/emu

clean:
	rm -rf build/data build/compiled
	-$(foreach g,$(GAMES),$(MAKE) -C games/$(g) clean;)
