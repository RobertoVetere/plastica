# Host side: the core as a shared library for the Python tools, and the unit tests.
# QNX side: make -C qnx (needs the QNX SDP 8.0 environment).
CC ?= cc
CFLAGS = -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -fPIC
host: build/libplastica.so
build/libplastica.so: core/*.c core/plastica.h
	mkdir -p build && $(CC) $(CFLAGS) -shared -o $@ core/*.c -lm
test:
	$(MAKE) -C tests
.PHONY: host test
