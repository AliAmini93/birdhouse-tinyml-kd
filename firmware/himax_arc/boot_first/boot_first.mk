# Boot-first Birdhouse application: replaces the vendor scenario application.
#
# Read after the SDK makefile and birdhouse_overlay.mk (with BH_LINK=0, which
# supplies the operator overlay, stack-usage output and bh_tflm_config). Use
#   tools/himax/sdk_make.sh <out-dir> BH_BOOT_FIRST=1 -j8
# The wrapper passes APPL_OBJS=<bf_board.o> SCENARIO_APP_OBJS= on the command
# line: no vendor application object, and so no vendor static constructor, is
# linked. This file then restores the TFLite Micro / MLI objects (only).
#
# Nothing in the vendor tree is edited or written.

ifndef BH_REPO
$(error BH_REPO (repository root) is required)
endif
ifndef BH_OBJ
$(error BH_OBJ (object directory for Birdhouse files) is required)
endif

BF_CXX_SOURCES := \
    firmware/himax_arc/boot_first/bf_board.cc \
    firmware/himax_arc/boot_first/bf_console.cc \
    firmware/himax_arc/boot_first/bf_pdm_guard.cc \
    firmware/himax_arc/boot_first/bf_transport.cc \
    firmware/himax_arc/birdhouse/bh_capture.cc \
    firmware/himax_arc/birdhouse/bh_diag.cc \
    firmware/himax_arc/birdhouse/bh_model.cc \
    firmware/himax_arc/birdhouse/bh_runtime.cc \
    firmware/himax_arc/birdhouse/bh_pdm_port.cc \
    firmware/preprocess/audio_preprocess.cc \
    firmware/preprocess/mel_filterbank.cc \
    firmware/model/student_final_int8_model_data.cc
BF_C_SOURCES := firmware/himax_arc/boot_first/bf_uart_hw.c

BF_CXX_OBJS := $(patsubst %.cc,$(BH_OBJ)/%.o,$(BF_CXX_SOURCES))
BF_C_OBJS := $(patsubst %.c,$(BH_OBJ)/%.o,$(BF_C_SOURCES))
BF_ENTRY_OBJ := $(BH_OBJ)/firmware/himax_arc/boot_first/bf_board.o

BF_SYSTEM := -isystem app/scenario_app/edge_impulse_visionai -isystem app/scenario_app/edge_impulse_visionai/ei-model

$(BF_CXX_OBJS): $(BH_OBJ)/%.o: $(BH_REPO)/%.cc $(CORE_ARG_FILES) $(BH_REPO)/firmware/himax_arc/boot_first/boot_first.mk
	@mkdir -p $(dir $@)
	@echo "Compiling (boot-first) :  $*.cc"
	$(Q)$(CXX) -c $(TCF_FLAGS) $(ALL_DEFINES) $(CXX_COMPILE_OPT) $(BF_SYSTEM) -I$(BH_REPO) -I$(BH_OBJ) -Wall -Wextra -Werror -Wno-error=cpp -Wno-unknown-pragmas $< -o $@

$(BF_C_OBJS): $(BH_OBJ)/%.o: $(BH_REPO)/%.c $(CORE_ARG_FILES) $(BH_REPO)/firmware/himax_arc/boot_first/boot_first.mk
	@mkdir -p $(dir $@)
	@echo "Compiling (boot-first) :  $*.c"
	$(Q)$(CC) -c $(TCF_FLAGS) $(ALL_DEFINES) $(COMPILE_OPT) -Wall -Wextra -Werror -Wno-unknown-pragmas $< -o $@

$(BH_OBJ)/firmware/himax_arc/boot_first/bf_console.o: $(BH_OBJ)/bf_build_id.h

# ---------------------------------------------------------------------------
# The prebuilt PDM driver object, pinned by hash. A private copy gets five
# file-local symbols made global so the replacement open can use the driver's
# own table and interrupt handlers. Code and data bytes are unchanged; the
# vendor io_pdm_rx_open is unreferenced after --wrap and garbage collected.
# ---------------------------------------------------------------------------
BF_VENDOR_LIB := library/prebuilt_lib/libembarc_72pin_gnu.a
BF_PDM_PIN := 53bda7ef6089cc9874c3556a84ab5e7c23d983f6286a2b9e8d28b7c4f360958d
BF_PDM_OBJ := $(BH_OBJ)/bf_pdm_rx_vendor.o

$(BH_OBJ)/vendor/pdm_rx.o: $(BF_VENDOR_LIB) $(BH_REPO)/firmware/himax_arc/boot_first/boot_first.mk
	@mkdir -p $(dir $@)
	$(Q)cd $(dir $@) && $(AR) x $(abspath $(BF_VENDOR_LIB)) pdm_rx.o
	$(Q)echo "$(BF_PDM_PIN)  $@" | sha256sum --check --status

$(BF_PDM_OBJ): $(BH_OBJ)/vendor/pdm_rx.o
	$(Q)$(OBJCOPY) --globalize-symbol=pdm_rx_devs --globalize-symbol=pdm_rx_handles \
	    --globalize-symbol=pdm_rx0_rx_ISR --globalize-symbol=pdm_rx0_err_ISR \
	    --globalize-symbol=pdm_rx0_clip_ISR $< $@

# ---------------------------------------------------------------------------
# TFLite Micro + MLI: the edge-impulse-sdk objects only, linked directly, in
# the vendor's own order and position. Order matters: the SDK holds differing
# weak definitions of the same function (for example two roundings of
# tflite::MultiplyByQuantizedMultiplier), and the first one wins. An archive
# picks another one and changes the arithmetic. --gc-sections removes unused
# code; none of these objects has a static constructor (checked by the audit).
# ---------------------------------------------------------------------------
BF_TFLM_OBJS := $(foreach o,$(SCENARIO_APP_COBJS) $(SCENARIO_APP_ASMOBJS) $(SCENARIO_APP_CXXOBJS) $(SCENARIO_APP_CCOBJS),$(if $(findstring /ei-model/edge-impulse-sdk/,$(o)),$(o)))
ifeq ($(strip $(BF_TFLM_OBJS)),)
$(error no TFLite Micro objects selected; the vendor object lists changed)
endif
override SCENARIO_APP_OBJS := $(BF_TFLM_OBJS)

EXTRA_OBJS += $(filter-out $(BF_ENTRY_OBJ),$(BF_CXX_OBJS)) $(BF_C_OBJS) $(BF_PDM_OBJ)

LINK_OPT += -Wl,--wrap=xprintf_setup
LINK_OPT += -Wl,--wrap=io_pdm_rx_open
LINK_OPT += -Wl,--wrap=hx_drv_pdm_register_cb
LINK_OPT += -Wl,--wrap=_dma_chan_enable

$(APPL_FULL_NAME).elf: $(BF_CXX_OBJS) $(BF_C_OBJS) $(BF_PDM_OBJ) $(BF_TFLM_OBJS)

-include $(BF_CXX_OBJS:.o=.o.d) $(BF_C_OBJS:.o=.o.d)
