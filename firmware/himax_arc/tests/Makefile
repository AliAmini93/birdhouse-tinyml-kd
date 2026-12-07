# Host tests for the Birdhouse Himax firmware module.
#
# Everything here runs on the development PC. Nothing talks to the board.
#
#   make -C firmware/himax_arc/tests run-tflm            # inference test, firmware operator config
#   make -C firmware/himax_arc/tests run-tflm CONFIG=vendor   # negative control: must be blocked
#   make -C firmware/himax_arc/tests run-unit            # capture/runtime/diagnostics tests
#   make -C firmware/himax_arc/tests run-all
#
# The TFLite Micro sources are compiled from the vendor SDK tree in place (not
# copied, not modified) with the reference kernels. CONFIG selects the operator
# configuration header seen by those kernels:
#   overlay  firmware/himax_arc/birdhouse/tflm_overlay is first on the include path
#   vendor   the vendor header only
#
# BACKEND selects which kernel implementation of that tree is compiled:
#   reference  the portable C++ kernels (default)
#   arcmock    the ARC MLI kernel variants that the board runs (Prepare, tensor
#              conversion, XY scratch buffers, slicing), linked against the
#              first-party stand-in tests/mock_mli.cc instead of libmli.a.
#              Evidence about the vendor glue code only: not libmli, not ARC.
#
# PROFILE selects the first-party model wrapper:
#   default    birdhouse/bh_model.cc, the wrapper of the earlier builds
#   modelfix   the model-init recovery profile: model_init/mi_model.cc instead,
#              and for test_model_gate also model_init/mi_gate.cc with the same
#              link-time interposition as the firmware (model_init.mk)
#
#   make ... BACKEND=arcmock run-arc                      # reproduces the board's failure
#   make ... PROFILE=modelfix run-modelfix                # guarded wrapper, reference kernels
#   make ... PROFILE=modelfix BACKEND=arcmock run-modelfix  # guarded wrapper, board kernels
#
# Always pass an explicit BUILD directory when several checkouts share a disk.

REPO   ?= $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../..)
SDK    ?= $(REPO)/.local-tools/source/firmware-seeed-grove-vision-ai/Synopsys_PA8535_EM9D_DFSS_SDK_3.3
EI_MODEL ?= $(SDK)/app/scenario_app/edge_impulse_visionai/ei-model
EI_SDK := $(EI_MODEL)/edge-impulse-sdk
BUILD  ?= $(REPO)/.local-tools/port-himax/host-tests
CONFIG ?= overlay
SAN    ?= 0

ifeq ($(filter $(CONFIG),overlay vendor),)
$(error CONFIG must be 'overlay' or 'vendor')
endif

BACKEND ?= reference
PROFILE ?= default
ifeq ($(filter $(BACKEND),reference arcmock),)
$(error BACKEND must be 'reference' or 'arcmock')
endif
ifeq ($(filter $(PROFILE),default modelfix),)
$(error PROFILE must be 'default' or 'modelfix')
endif

VARIANT := $(CONFIG)
ifeq ($(BACKEND),arcmock)
VARIANT := $(VARIANT)-arcmock
endif
ifeq ($(PROFILE),modelfix)
VARIANT := $(VARIANT)-modelfix
endif
ifeq ($(SAN),1)
VARIANT := $(VARIANT)-san
endif
OBJ := $(BUILD)/$(VARIANT)
BH  := $(REPO)/firmware/himax_arc/birdhouse
T   := $(REPO)/firmware/himax_arc/tests

CXX ?= g++
CC  ?= gcc
AR  ?= ar

ifeq ($(CONFIG),overlay)
CFG_INC := -I$(BH)/tflm_overlay
else
CFG_INC :=
endif

# Same language level as the firmware build so host tests reject newer C++.
STD_CXX := -std=c++11
INC     := $(CFG_INC) -I$(EI_MODEL) -I$(REPO)
DEFS    := -DTF_LITE_STATIC_MEMORY -DBIRDHOUSE_HOST_BUILD=1
VENDOR_EXTRA :=
ifeq ($(BACKEND),arcmock)
# The board's kernel selection and scratch memory layout: X and Y banks of
# 32768 bytes, no Z bank. The Y base is chosen so that no host address is ever
# classified as "inside the core's closely coupled memory", which is also the
# situation on the board for the tensor arena and the model.
MLI_INC := $(SDK)/library/cv/arc_mli/arc_mli_package/include
DEFS    += -DEI_CLASSIFIER_TFLITE_ENABLE_ARC=1 -D__Xxy -DV2DSP -Dcore_config_xy_size=32768 \
           -Dcore_config_xy_y_base=0xfffffff0u -DSCRATCH_MEM_Z_SIZE=0 -DBIRDHOUSE_ARC_MOCK=1
INC     += -I$(MLI_INC)
VENDOR_EXTRA := -fpermissive
endif
OPT     := -O2 -g
ifeq ($(SAN),1)
SANFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer
else
SANFLAGS :=
endif

VENDOR_CXXFLAGS := $(STD_CXX) $(OPT) $(DEFS) $(INC) -w $(VENDOR_EXTRA) $(SANFLAGS)
VENDOR_CFLAGS   := -std=gnu99 $(OPT) $(DEFS) $(INC) -w $(SANFLAGS)
# Vendor headers are reached through -isystem so that strict warnings apply to
# Birdhouse code only.
OUR_INC         := $(CFG_INC) -isystem $(EI_MODEL) -isystem $(EI_MODEL)/.. -I$(REPO)
ifeq ($(BACKEND),arcmock)
OUR_INC         += -isystem $(MLI_INC)
endif
OUR_CXXFLAGS    := $(STD_CXX) $(OPT) $(DEFS) $(OUR_INC) -Wall -Wextra -Werror $(SANFLAGS)

# --- vendor TFLite Micro (reference kernels on a non-ARC host) ---------------
TFLM_CC  := $(shell find $(EI_SDK)/tensorflow -name '*.cc' | sort)
TFLM_C   := $(shell find $(EI_SDK)/tensorflow -name '*.c' | sort)
PORT_CPP := $(sort $(wildcard $(EI_SDK)/porting/posix/*.cpp))
TFLM_OBJS := $(patsubst $(EI_SDK)/%,$(OBJ)/tflm/%.o,$(TFLM_CC) $(TFLM_C) $(PORT_CPP))
TFLM_LIB := $(OBJ)/libtflm.a

$(OBJ)/tflm/%.cc.o: $(EI_SDK)/%.cc
	@mkdir -p $(dir $@)
	@$(CXX) $(VENDOR_CXXFLAGS) -MMD -MP -c $< -o $@
$(OBJ)/tflm/%.cpp.o: $(EI_SDK)/%.cpp
	@mkdir -p $(dir $@)
	@$(CXX) $(VENDOR_CXXFLAGS) -MMD -MP -c $< -o $@
$(OBJ)/tflm/%.c.o: $(EI_SDK)/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(VENDOR_CFLAGS) -MMD -MP -c $< -o $@

$(TFLM_LIB): $(TFLM_OBJS)
	@rm -f $@
	@$(AR) rcs $@ $^
	@echo "built $@ ($(words $(TFLM_OBJS)) objects, CONFIG=$(CONFIG))"

# Macro state seen by the host kernels, for tools/himax/verify_tflm_ops.py --host.
$(OBJ)/tflm_config.macros: $(BH)/build/tflm_config_probe.cc $(wildcard $(BH)/tflm_overlay/tflite-model/*.h)
	@mkdir -p $(dir $@)
	$(CXX) -E -dM $(VENDOR_CXXFLAGS) $< -o $@

# --- Birdhouse sources --------------------------------------------------------
$(OBJ)/repo/%.o: $(REPO)/%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(OUR_CXXFLAGS) -MMD -MP -c $< -o $@

ifeq ($(PROFILE),modelfix)
MODEL_WRAPPER := $(OBJ)/repo/firmware/himax_arc/model_init/mi_model.o \
                 $(OBJ)/repo/firmware/himax_arc/model_init/mi_kernels.o
else
MODEL_WRAPPER := $(OBJ)/repo/firmware/himax_arc/birdhouse/bh_model.o
endif
MODEL_OBJS := $(OBJ)/repo/firmware/model/student_final_int8_model_data.o $(MODEL_WRAPPER)
ifeq ($(BACKEND),arcmock)
MODEL_OBJS += $(OBJ)/repo/firmware/himax_arc/tests/mock_mli.o
endif

TFLM_TEST := $(OBJ)/test_tflm_inference
$(TFLM_TEST): $(OBJ)/repo/firmware/himax_arc/tests/test_tflm_inference.o $(MODEL_OBJS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm

.PHONY: tflm run-tflm config-macros
tflm: $(TFLM_TEST)
config-macros: $(OBJ)/tflm_config.macros

ifeq ($(CONFIG),overlay)
run-tflm: $(TFLM_TEST)
	$(TFLM_TEST)
else
run-tflm: $(TFLM_TEST)
	$(TFLM_TEST) expect-blocked
endif

# --- the board's kernel variants over the MLI stand-in (BACKEND=arcmock) -------
# Earlier wrapper on the board's kernels: must fail as the board did.
ARC_TEST := $(OBJ)/test_arc_backend
$(ARC_TEST): $(OBJ)/repo/firmware/himax_arc/tests/test_arc_backend.o $(MODEL_OBJS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm

.PHONY: run-arc
ifeq ($(BACKEND)-$(PROFILE),arcmock-default)
run-arc: $(ARC_TEST)
	$(ARC_TEST)
else
run-arc:
	@echo "run-arc needs BACKEND=arcmock PROFILE=default" >&2; exit 2
endif

# --- capture / adapter / runtime tests ----------------------------------------
R := $(OBJ)/repo/firmware
CORE_OBJS    := $(R)/himax_arc/birdhouse/bh_capture.o $(R)/himax_arc/birdhouse/bh_diag.o
FAKE_OBJS    := $(R)/himax_arc/tests/fake_aud_lib.o $(R)/himax_arc/tests/host_port.o
PORT_OBJS    := $(R)/himax_arc/birdhouse/bh_pdm_port.o
PIPE_OBJS    := $(R)/himax_arc/birdhouse/bh_runtime.o $(R)/preprocess/audio_preprocess.o \
                $(R)/preprocess/mel_filterbank.o

$(OBJ)/test_diag: $(R)/himax_arc/tests/test_diag.o $(R)/himax_arc/birdhouse/bh_diag.o
	$(CXX) $(SANFLAGS) -o $@ $^
$(OBJ)/test_capture: $(R)/himax_arc/tests/test_capture.o $(R)/himax_arc/birdhouse/bh_capture.o
	$(CXX) $(SANFLAGS) -o $@ $^
$(OBJ)/test_pdm_port: $(R)/himax_arc/tests/test_pdm_port.o $(CORE_OBJS) $(PORT_OBJS) $(FAKE_OBJS)
	$(CXX) $(SANFLAGS) -o $@ $^
$(OBJ)/test_pdm_diag: $(R)/himax_arc/tests/test_pdm_diag.o $(CORE_OBJS) $(PORT_OBJS) $(FAKE_OBJS)
	$(CXX) $(SANFLAGS) -o $@ $^
$(OBJ)/test_runtime: $(R)/himax_arc/tests/test_runtime.o $(CORE_OBJS) $(PORT_OBJS) $(FAKE_OBJS) \
                     $(PIPE_OBJS) $(MODEL_OBJS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm

UNIT_TESTS := $(OBJ)/test_diag $(OBJ)/test_capture $(OBJ)/test_pdm_port $(OBJ)/test_pdm_diag $(OBJ)/test_runtime

# Use the real vendor AT parser, server, line buffer/history and singleton.
AT_DIR := $(EI_MODEL)/../firmware-sdk/at-server
AT_OBJS := $(patsubst %,$(OBJ)/at/%.o,ei_at_parser ei_at_server ei_at_server_singleton)
$(OBJ)/at/%.o: $(AT_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(VENDOR_CXXFLAGS) $(SANFLAGS) -I$(EI_MODEL)/.. -MMD -MP -c $< -o $@
$(OBJ)/test_console: $(R)/himax_arc/tests/test_console.o $(R)/himax_arc/birdhouse/bh_console.o \
                     $(CORE_OBJS) $(PORT_OBJS) $(FAKE_OBJS) $(PIPE_OBJS) $(MODEL_OBJS) $(AT_OBJS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -Wl,--wrap=_ZN8ATParser5parseENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE -o $@ $^ -lm
UNIT_TESTS += $(OBJ)/test_console
$(OBJ)/test_preprocess_reference: $(R)/himax_arc/tests/test_preprocess_reference.o $(PIPE_OBJS:$(R)/himax_arc/birdhouse/bh_runtime.o=)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm
UNIT_TESTS += $(OBJ)/test_preprocess_reference

# Boot-first application: its own transport, dispatcher and PDM guard over fakes.
BF_OBJS := $(patsubst %,$(R)/himax_arc/boot_first/%.o,bf_transport bf_console bf_pdm_guard)
$(OBJ)/test_boot_first: $(R)/himax_arc/tests/test_boot_first.o $(R)/himax_arc/tests/bf_fake_pdm.o \
                        $(R)/himax_arc/tests/fake_aud_lib.o $(BF_OBJS) $(CORE_OBJS) $(PORT_OBJS) \
                        $(PIPE_OBJS) $(MODEL_OBJS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm
UNIT_TESTS += $(OBJ)/test_boot_first

# --- model-init recovery profile (PROFILE=modelfix) ----------------------------
MI := $(R)/himax_arc/model_init
MI_WRAPS := -Wl,--wrap=_ZN2bh23RuntimeSelfTestModelAllEv -Wl,--wrap=_ZN2bh20RuntimeSelfTestModelEi \
            -Wl,--wrap=_ZN2bh16RuntimePrintInfoEv -Wl,--wrap=_ZN2bf5LedOnENS_7OpticalEj
$(OBJ)/test_model_guard: $(R)/himax_arc/tests/test_model_guard.o $(MODEL_OBJS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm
$(OBJ)/test_model_gate: $(R)/himax_arc/tests/test_model_gate.o $(R)/himax_arc/tests/bf_fake_pdm.o \
                        $(R)/himax_arc/tests/fake_aud_lib.o $(BF_OBJS) $(CORE_OBJS) $(PORT_OBJS) \
                        $(PIPE_OBJS) $(MODEL_OBJS) $(MI)/mi_gate.o $(TFLM_LIB)
	$(CXX) $(SANFLAGS) $(MI_WRAPS) -o $@ $^ -lm

.PHONY: run-modelfix
ifeq ($(PROFILE),modelfix)
run-modelfix: $(OBJ)/test_model_guard $(OBJ)/test_model_gate
	$(OBJ)/test_model_guard
	$(OBJ)/test_model_gate
else
run-modelfix:
	@echo "run-modelfix needs PROFILE=modelfix" >&2; exit 2
endif

.PHONY: unit run-unit run-all
unit: $(UNIT_TESTS)
run-unit: $(UNIT_TESTS)
	@for t in $(UNIT_TESTS); do echo "=== $$t"; $$t || exit 1; done
run-all: run-tflm run-unit

-include $(shell find $(OBJ)/repo $(OBJ)/tflm $(OBJ)/at -name '*.d' 2>/dev/null)

.PHONY: clean
clean:
	rm -rf $(BUILD)
