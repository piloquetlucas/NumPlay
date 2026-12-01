# Block Blast — fit the pieces on the board, fill rows and columns to clear them.
#   make          build output/blockblast.nwa
#   make check    link the app like the calculator does (output/blockblast.bin)
#   make test     the rules, the save, random play and the sleeping, on this computer (tests/play.c), then
#                 the screen against the Python game's (tests/screen.py)
#   make data     src/data.h again, from the Python game (python/, tools/gen.py)
Q ?= @
CC = arm-none-eabi-gcc
NWLINK ?= npx --yes -- nwlink@1.0.0
BUILD_DIR = output
SRC = src/main.c
HEADERS = src/data.h ../common/epsilon_app.h ../common/epsilon_files.h

CFLAGS = -std=c11 $(shell $(NWLINK) eadk-cflags-device)
CFLAGS += -Os -Wall -Wextra -Wno-unused-parameter -fno-math-errno -fsingle-precision-constant
CFLAGS += -fno-tree-loop-distribute-patterns -flto -fno-fat-lto-objects -fwhole-program -fvisibility=internal
LDFLAGS = -Wl,--relocatable -nostartfiles --specs=nano.specs
LDFLAGS += -Wl,-e,main -Wl,-u,eadk_app_name -Wl,-u,eadk_app_icon -Wl,-u,eadk_api_level
LDFLAGS += -Wl,--gc-sections -flinker-output=nolto-rel

.PHONY: build check clean data
build: $(BUILD_DIR)/blockblast.nwa

check: $(BUILD_DIR)/blockblast.nwa
	$(Q) $(NWLINK) nwa-bin $< $(BUILD_DIR)/blockblast.bin
	@echo "BIN     $(BUILD_DIR)/blockblast.bin: $$(wc -c < $(BUILD_DIR)/blockblast.bin) bytes"

data:
	python3 tools/gen.py

# compiled, then linked (the link options would upset the compiler)
$(BUILD_DIR)/main.o: $(SRC) $(HEADERS) | $(BUILD_DIR)
	@echo "CC      $<"
	$(Q) $(CC) $(CFLAGS) -c $(SRC) -o $@

$(BUILD_DIR)/blockblast.nwa: $(BUILD_DIR)/main.o $(BUILD_DIR)/icon.o
	@echo "LD      $@"
	$(Q) $(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@
	$(Q) arm-none-eabi-strip --strip-unneeded $@

$(BUILD_DIR)/icon.o: src/icon.png | $(BUILD_DIR)
	@echo "ICON    $<"
	$(Q) $(NWLINK) png-icon-o $< $@

$(BUILD_DIR):
	$(Q) mkdir -p $@

clean:
	$(Q) rm -rf $(BUILD_DIR) build

# NumPlay launcher: the app as a module (see ../../tools/npmodule.py) for the calculator, and as a
# relocatable object for the simulator build. As a module it reads and writes its file through the
# launcher (NP_MODULE: np_file_read, np_file_write) instead of bringing its own.
.PHONY: module sim-module
module: $(BUILD_DIR)/module.o
$(BUILD_DIR)/module-main.o: $(SRC) $(HEADERS) | $(BUILD_DIR)
	$(Q) $(CC) $(CFLAGS) -DNP_MODULE -c $(SRC) -o $@
$(BUILD_DIR)/module.o: $(BUILD_DIR)/module-main.o
	$(Q) $(CC) $(CFLAGS) -Wl,--relocatable -nostartfiles -nostdlib -Wl,-e,main -flinker-output=nolto-rel $< -o $@

sim-module: $(BUILD_DIR)/sim-module.o
$(BUILD_DIR)/sim-module.o: $(SRC) $(HEADERS) | $(BUILD_DIR)
	$(Q) mkdir -p $(BUILD_DIR)/sim
	$(Q) cc -std=c11 -O2 -fPIC $(shell $(NWLINK) eadk-cflags-simulator) -DNP_MODULE -Dmain=np_blockblast_main -c $(SRC) -o $(BUILD_DIR)/sim/main.o
	$(Q) ld -r $(BUILD_DIR)/sim/main.o -exported_symbol _np_blockblast_main -o $@

# on a computer, with the sanitizers
HOST_FLAGS = -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -DPLATFORM_DEVICE=1 -DHOST \
  $(shell $(NWLINK) eadk-cflags-simulator) -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -fno-sanitize=object-size
.PHONY: host test
host: build/play
build/play: $(SRC) $(HEADERS) tests/play.c tests/host.h Makefile
	$(Q) mkdir -p build
	$(Q) cc $(HOST_FLAGS) tests/play.c -lm -o $@
	@echo "HOST    $@"
test: build/play
	build/play
	python3 tests/screen.py build/play
