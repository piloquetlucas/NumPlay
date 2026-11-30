SRC = ../src/main.c ../src/world.c ../src/vm.c ../src/physics.c ../src/render.c ../src/lzma.c ../src/pack_data.S ../src/gfx.c ../src/ui.c ../src/save.c ../src/font.c platform_host.c
CFLAGS = -O2 -g -Wall -Wno-unused-function -DHOST -DARENA_SIZE=600000 -I../src -Wa,-I../src

nd: $(SRC) ../src/*.h ../src/pack.bin
	gcc $(CFLAGS) -o nd $(SRC) -lm

# the LZMA decoder alone, with AddressSanitizer (host/check.py)
test_lzma: test_lzma.c ../src/lzma.c ../src/lzma.h
	gcc -O1 -g -Wall -fsanitize=address,undefined -fno-omit-frame-pointer -o test_lzma test_lzma.c ../src/lzma.c

clean:
	rm -f nd test_lzma

# 32-bit ARM build of the harness, run under qemu-arm (exact device memory layout)
nd_arm: $(SRC) ../src/*.h ../src/pack.bin
	arm-none-eabi-gcc -mcpu=cortex-a9 -mthumb -mfloat-abi=hard -mfpu=vfpv3-d16 --specs=rdimon.specs -O2 -DARMTEST \
	  -DHOST -DARENA_PROFILE -I../src -Wa,-I../src -o nd_arm $(SRC) -lm
