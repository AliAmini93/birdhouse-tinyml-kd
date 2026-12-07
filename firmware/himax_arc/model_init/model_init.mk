# Model-init recovery profile: a layer on top of the boot-first application.
#
# Read after the SDK makefile, birdhouse_overlay.mk (BH_LINK=0) and
# boot_first.mk. Use
#   tools/himax/sdk_make.sh <out-dir> BH_MODEL_INIT=1 -j8
#
# What changes against the boot-first build, and nothing else:
#   - birdhouse/bh_model.o is not linked; model_init/mi_model.o implements the
#     same interface (guarded bring-up, diagnostics, one attempt per boot);
#   - model_init/mi_kernels.o registers CONV_2D, DEPTHWISE_CONV_2D and
#     FULLY_CONNECTED over the SDK's shared helpers and reference arithmetic.
#     The vendor ARC MLI variants of those three kernels stay in the object list
#     and are discarded by --gc-sections because nothing refers to them;
#   - model_init/mi_gate.o is interposed at four calls (see mi_gate.h).
#
# boot_first.mk and every source file of the earlier profiles are unchanged, so
# the earlier build modes produce the same images as before. (bh_model.o is
# still compiled as a prerequisite named in boot_first.mk; it is not linked.)
#
# Nothing in the vendor tree is edited or written.

ifndef BF_CXX_OBJS
$(error model_init.mk must be read after boot_first.mk)
endif

MI_DIR := firmware/himax_arc/model_init
MI_GATE_OBJ := $(BH_OBJ)/$(MI_DIR)/mi_gate.o
MI_MODEL_OBJS := $(BH_OBJ)/$(MI_DIR)/mi_model.o $(BH_OBJ)/$(MI_DIR)/mi_kernels.o
MI_OBJS := $(MI_GATE_OBJ) $(MI_MODEL_OBJS)
MI_REPLACED := $(BH_OBJ)/firmware/himax_arc/birdhouse/bh_model.o

$(MI_OBJS): $(BH_OBJ)/%.o: $(BH_REPO)/%.cc $(CORE_ARG_FILES) $(BH_REPO)/$(MI_DIR)/model_init.mk
	@mkdir -p $(dir $@)
	@echo "Compiling (model-init) :  $*.cc"
	$(Q)$(CXX) -c $(TCF_FLAGS) $(ALL_DEFINES) $(CXX_COMPILE_OPT) $(BF_SYSTEM) -I$(BH_REPO) -I$(BH_OBJ) -Wall -Wextra -Werror -Wno-error=cpp -Wno-unknown-pragmas $< -o $@

ifeq ($(filter $(MI_REPLACED),$(EXTRA_OBJS)),)
$(error bh_model.o is not in the link list; boot_first.mk changed)
endif
EXTRA_OBJS := $(filter-out $(MI_REPLACED),$(EXTRA_OBJS)) $(MI_GATE_OBJ)

# The two objects that include SDK headers go behind the SDK's own objects.
# Link order decides which copy of an inline SDK function is kept (see
# boot_first.mk); behind them, every such function that the earlier image
# already contained is the same copy as before, and only functions the earlier
# image did not have come from these two objects.
override SCENARIO_APP_OBJS := $(SCENARIO_APP_OBJS) $(MI_MODEL_OBJS)

# Link names: tools/himax/tests/test_model_init.py checks them against the
# objects; a wrong name fails the link on the unresolved __real_ symbol.
LINK_OPT += -Wl,--wrap=_ZN2bh23RuntimeSelfTestModelAllEv
LINK_OPT += -Wl,--wrap=_ZN2bh20RuntimeSelfTestModelEi
LINK_OPT += -Wl,--wrap=_ZN2bh16RuntimePrintInfoEv
LINK_OPT += -Wl,--wrap=_ZN2bf5LedOnENS_7OpticalEm

$(APPL_FULL_NAME).elf: $(MI_OBJS)

-include $(MI_OBJS:.o=.o.d)
