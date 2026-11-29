# QNX OS 8.0 build of the Plastica processes. Requires: source <sdp>/qnxsdp-env.sh
# ARCH=x86_64 (QEMU, default) or ARCH=aarch64le (Raspberry Pi).
ARCH ?= x86_64
ifeq ($(ARCH),aarch64le)
  VARIANT = gcc_ntoaarch64le
else
  VARIANT = gcc_ntox86_64
endif
CC = qcc -V$(VARIANT)
CFLAGS = -std=gnu11 -O2 -Wall -Wextra -Werror -I../core
OUT = build/$(ARCH)
CORE = ../core/features.c ../core/model.c ../core/learn.c ../core/guard.c
COMMON = ps_common.c
HDRS = plastica_sys.h pack.h ../core/plastica.h
BINS = plastica-superd plastica-plantd plastica-inferd plastica-learnd plastica-guardiand plastica-ctl

.PHONY: all clean
all: $(addprefix $(OUT)/,$(BINS))

$(OUT):
	mkdir -p $@

$(OUT)/plastica-superd: superd.c $(COMMON) $(HDRS) | $(OUT)
	$(CC) $(CFLAGS) -o $@ superd.c $(COMMON) -lm
$(OUT)/plastica-plantd: plantd.c $(COMMON) $(HDRS) ../core/features.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ plantd.c $(COMMON) ../core/features.c -lm
$(OUT)/plastica-inferd: inferd.c $(COMMON) $(HDRS) $(CORE) | $(OUT)
	$(CC) $(CFLAGS) -o $@ inferd.c $(COMMON) $(CORE) -lm
$(OUT)/plastica-learnd: learnd.c $(COMMON) $(HDRS) $(CORE) | $(OUT)
	$(CC) $(CFLAGS) -o $@ learnd.c $(COMMON) $(CORE) -lm
$(OUT)/plastica-guardiand: guardiand.c $(COMMON) $(HDRS) $(CORE) | $(OUT)
	$(CC) $(CFLAGS) -o $@ guardiand.c $(COMMON) $(CORE) -lm
$(OUT)/plastica-ctl: ctl.c $(COMMON) $(HDRS) ../core/features.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ ctl.c $(COMMON) ../core/features.c -lsocket -lm

clean:
	rm -rf build
