# DS5Remap PS4 portal payload -> ds5remap-ps4.elf (embeds ../plugin/build/ds4remap.prx)
ifndef PS4_PAYLOAD_SDK
$(error PS4_PAYLOAD_SDK is not set)
endif
include $(PS4_PAYLOAD_SDK)/toolchain/orbis.mk

SHARED  := ../../payload
PRX     := ../plugin/build/ds4remap.prx
PRX_NX  := ../plugin/build_nx/ds4remap.prx
TARGET  := ds4remap.elf
CFLAGS  += -Wall -Wextra -O2 -I$(SHARED) -DAPP_NAME='"DS4Remap"' -DCTRL_NAME='"DualShock 4"' -DPRX_FILE='"$(abspath $(PRX))"' -DPRX_NX_FILE='"$(abspath $(PRX_NX))"'
LDADD   := -lpthread -lkernel_sys -lSceNet -lSceUserService

SRC := ps4_main.c ps4_glue.c ps4_inject.c ps4_plug.c $(SHARED)/webui.c $(SHARED)/ds_remap.c $(SHARED)/lang.c $(SHARED)/game_list.c $(SHARED)/netinfo.c

all: $(TARGET)

$(SHARED)/webui_html.h: $(SHARED)/web/index.html
	cd $(SHARED) && python3 gen_html.py

$(TARGET): $(SRC) $(SHARED)/webui_html.h $(PRX) $(PRX_NX)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDADD)

clean:
	rm -f $(TARGET)
.PHONY: all clean
