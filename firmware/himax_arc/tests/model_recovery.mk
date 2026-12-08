# Use after the host tests Makefile. GEN holds the opt-in generated sources.
MR := $(OBJ)/model_recovery
KERNEL := $(EI_SDK)/tensorflow/lite/micro/kernels
PROFILE := $(REPO)/firmware/himax_arc/model_recovery
MR_SDK := micro_context micro_interpreter micro_graph micro_allocator single_arena_buffer_allocator
MR_OBJECTS := $(addprefix $(MR)/,$(addsuffix .o,$(MR_SDK) bh_model bf_console diagnostic gate))
FAKES := $(R)/himax_arc/tests/bf_fake_pdm.o $(R)/himax_arc/tests/fake_aud_lib.o
REC_TEST := $(R)/himax_arc/tests/test_model_recovery.o $(FAKES) $(filter-out %/bf_console.o,$(BF_OBJS)) $(CORE_OBJS) $(PORT_OBJS) $(PIPE_OBJS) $(filter-out %/bh_model.o,$(MODEL_OBJS))
$(MR)/%.o: $(GEN)/%.cc
	@mkdir -p $(@D)
	$(CXX) $(VENDOR_CXXFLAGS) -I$(EI_MODEL)/.. -c $< -o $@
$(MR)/%.o: $(PROFILE)/%.cc
	@mkdir -p $(@D)
	$(CXX) $(OUR_CXXFLAGS) -c $< -o $@
$(MR)/check: $(REC_TEST) $(MR_OBJECTS) $(TFLM_LIB)
	$(CXX) $(SANFLAGS) -o $@ $^ -lm

# Native execution of the ARC Init/Prepare C++ source, including conversion of
# quantizers and MLI descriptors. Every prebuilt MLI worker traps if called.
ARC_PREP_FLAGS := $(VENDOR_CXXFLAGS) -ffunction-sections -fdata-sections -DEI_CLASSIFIER_TFLITE_ENABLE_ARC=1 -DV2DSP_XY=1 -I$(SDK)/library/cv/arc_mli/arc_mli_package/include -I$(SDK)/library/cv/arc_mli/arc_mli_package/include/api -iquote $(KERNEL)
ARC_PREP := $(addprefix $(MR)/arc-,$(addsuffix .o,conv fully_connected mli_interface mli_slicers scratch_buf_mgr))
$(MR)/arc-%.o: $(KERNEL)/%.cc
	@mkdir -p $(@D)
	$(CXX) $(ARC_PREP_FLAGS) -c $< -o $@
$(MR)/arc-fixed.o: $(GEN)/depthwise_conv.cc
	@mkdir -p $(@D)
	$(CXX) $(ARC_PREP_FLAGS) -c $< -o $@
define MR_PREP_TEST
$(MR)/$(1): $(REC_TEST) $(MR_OBJECTS) $(ARC_PREP) $(MR)/arc-$(2).o $(TFLM_LIB)
	$$(CXX) $$(SANFLAGS) -no-pie -Wl,--gc-sections -o $$@ $$^ \
	  $$$$(nm -u $(ARC_PREP) $(MR)/arc-$(2).o | awk '/ U mli_/ {print "-Wl,--defsym=" $$$$2 "=mr_mli_eval_forbidden"}' | sort -u) -lm
endef
$(eval $(call MR_PREP_TEST,prepare-old,depthwise_conv))
$(eval $(call MR_PREP_TEST,prepare-fixed,fixed))
.PHONY: recovery-check prepare-check
recovery-check: $(MR)/check
	$< && $< tiny && $< tx
prepare-check: $(MR)/prepare-old $(MR)/prepare-fixed
	$(MR)/prepare-old 'stage=PREPARE_CLEANUP node=1 op=DEPTHWISE_CONV_2D version=3'
	$(MR)/prepare-fixed prepare-only

define MR_AB_TEST
$(MR)/ab-$(1): $(3) $(MODEL_OBJS) $(ARC_PREP) $(MR)/arc-$(2).o $(TFLM_LIB)
	$$(CXX) $$(SANFLAGS) -no-pie -Wl,--gc-sections -o $$@ $$^ \
	  $$$$(nm -u $(ARC_PREP) $(MR)/arc-$(2).o | awk '/ U mli_/ {print "-Wl,--defsym=" $$$$2 "=mr_mli_eval_forbidden"}' | sort -u) $(4) -lm
endef
$(MR)/observe-cleanup.o: $(T)/test_recovery_prepare.cc
	@mkdir -p $(@D)
	$(CXX) $(OUR_CXXFLAGS) -DCHECK_OLD_CLEANUP -c $< -o $@
MR_WRAP := -Wl,--wrap=_ZN6tflite14MicroAllocator28FinishPrepareNodeAllocationsEi
$(eval $(call MR_AB_TEST,observed-old,depthwise_conv,$(MR)/observe-cleanup.o,$(MR_WRAP)))
$(eval $(call MR_AB_TEST,fixed,fixed,$(R)/himax_arc/tests/test_recovery_prepare.o))
.PHONY: prepare-ab
prepare-ab: $(MR)/ab-observed-old $(MR)/ab-fixed
	$(MR)/ab-observed-old old && $(MR)/ab-fixed fixed
