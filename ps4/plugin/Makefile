# DS4Remap (PS4 build of DS5Remap) game plugin -> ds4remap.prx
# Needs: OO_PS4_TOOLCHAIN (OpenOrbis toolchain) and GOLDHEN_SDK (GoldHEN_Plugins_SDK, built with `make`).
ifndef OO_PS4_TOOLCHAIN
$(error OO_PS4_TOOLCHAIN is not set)
endif
ifndef GOLDHEN_SDK
$(error GOLDHEN_SDK is not set)
endif

TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
SHARED    := ../../payload
OUT       ?= build
TARGET    := $(OUT)/ds4remap

SRCS := source/main.c common/plugin_common.c $(SHARED)/ds_remap.c $(SHARED)/lang.c $(SHARED)/game_list.c
OBJS := $(patsubst %.c,$(OUT)/obj/%.o,$(notdir $(SRCS)))
LIBS := -lSceLibcInternal -lGoldHEN_Hook -lkernel -lSceSysmodule -lScePad

CC := clang
LD := ld.lld
CFLAGS := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -Wall -D__FINAL__=1 -D__USE_PRINTF__ \
          -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(GOLDHEN_SDK)/include \
          -Iinclude -Icommon -I$(SHARED) -DAPP_NAME='"DS4Remap"' -DCTRL_NAME='"DualShock 4"' $(EXTRA)
LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr \
           -L$(TOOLCHAIN)/lib -L$(GOLDHEN_SDK) $(LIBS)

vpath %.c source common $(SHARED)

all: $(TARGET).prx

# the nexHEN build starts at once; the default (GoldHEN) build waits 30 s
nx:
	$(MAKE) OUT=build_nx EXTRA=-DLATE_START_US=0ull

$(OUT)/obj/%.o: %.c | $(OUT)/obj
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/obj:
	mkdir -p $@

$(TARGET).prx: $(OBJS) include/remap_core.h
	$(LD) $(GOLDHEN_SDK)/build/crtprx.o $(OBJS) -o $(TARGET).elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(TARGET).elf -out=$(TARGET).oelf --lib=$(TARGET).prx --paid 0x3800000000000011

include/remap_core.h: ../../payload/bridge/wireless_ds4.c ../tools/gen_remap_core.py
	cd ../.. && python3 ps4/tools/gen_remap_core.py

clean:
	rm -rf build build_nx

.PHONY: all clean nx
