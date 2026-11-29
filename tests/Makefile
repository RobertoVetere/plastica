# Host unit tests of the portable core: make -C tests
CC ?= cc
CFLAGS = -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror
test: build/test_core
	./build/test_core
build/test_core: test_core.c ../core/*.c ../core/plastica.h
	mkdir -p build && $(CC) $(CFLAGS) -o $@ test_core.c ../core/*.c -lm
clean:
	rm -rf build
