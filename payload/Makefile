PS5_HOST ?= 192.168.69.44
PORT     ?= 9021
TARGET   := ds5remap.elf

ifndef PS5_PAYLOAD_SDK
$(error PS5_PAYLOAD_SDK is not set)
endif

include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk

CFLAGS  += -D__PROSPERO__ -Wall -Wextra -g -O2 -fPIC -fno-stack-protector
LDFLAGS += -lScePad -lSceUserService -lSceSystemService -lpthread -ldl

# The in-game injected stub (bridge/wireless_ds4.c, section .text.pbhooks) is copied
# byte-for-byte into the target game process and MUST be fully self-contained. With SSE/AVX
# the compiler materialises small constants (e.g. initialising int32[] arrays to PB_NO_HANDLE)
# as 16-byte vector constants loaded RIP-relative from the payload's .rodata (vbroadcastss).
# Once the stub is copied into the game that displacement points outside the mapped stub
# region -> SIGSEGV (page not present) in the game's Main thread. Building the bridge with
# -mgeneral-regs-only forbids SSE/xmm, so every constant becomes an inline immediate and the
# stub references nothing outside itself. -fno-jump-tables avoids switch jump tables for the
# same reason. These flags apply ONLY to the bridge TU; the rest of the payload is unaffected.
STUB_CFLAGS := -mgeneral-regs-only -fno-jump-tables

BRIDGE_SRC := bridge/wireless_ds4.c
BRIDGE_OBJ := bridge/wireless_ds4.o
MAIN_SRC := ds_main.c lang.c netinfo.c tile.c game_title.c game_list.c game_hooks.c ds_remap.c webui.c bridge_probe.c
SRC := $(MAIN_SRC) $(BRIDGE_SRC)

.PHONY: all clean deploy

all: $(TARGET)

webui_html.h: web/index.html gen_html.py
	python3 gen_html.py

$(BRIDGE_OBJ): $(BRIDGE_SRC) webui_html.h version.h tile.h
	$(CC) $(CFLAGS) $(STUB_CFLAGS) -c $(BRIDGE_SRC) -o $(BRIDGE_OBJ)

$(TARGET): $(MAIN_SRC) $(BRIDGE_OBJ) webui_html.h assets/icon0.png version.h tile.h
	$(CC) $(CFLAGS) -o $@ $(MAIN_SRC) $(BRIDGE_OBJ) $(LDFLAGS)

clean:
	rm -f $(TARGET) $(BRIDGE_OBJ)

deploy: $(TARGET)
	nc -w 8 $(PS5_HOST) $(PORT) < $(TARGET)
