# Last overlay, selected only by BH_MODEL_RECOVERY=1. Preserve vendor link order.
MR_DIR := $(BH_REPO)/firmware/himax_arc/model_recovery
MR_GEN := $(BH_OBJ)/recovery
MR_MICRO := app/scenario_app/edge_impulse_visionai/ei-model/edge-impulse-sdk/tensorflow/lite/micro
MR_UNITS := kernels/depthwise_conv micro_interpreter micro_graph micro_context micro_allocator single_arena_buffer_allocator
MR_LOCAL := $(addprefix $(BH_OBJ)/,diagnostic.o gate.o)
MR_FLAGS = -I$(BH_REPO) -fdebug-prefix-map=$(MR_GEN)=model_recovery
define MR_KERNEL
$(OUT_DIR)/$(MR_MICRO)/$(1).o: $(MR_GEN)/$(notdir $(1)).cc $(CORE_ARG_FILES) $(MR_DIR)/diagnostic.h $(MR_DIR)/temps.h $(MR_DIR)/recovery.mk
	@mkdir -p $$(dir $$@)
	$$(Q)$$(CXX) -c $$(TCF_FLAGS) $$(ALL_DEFINES) $$(CXX_COMPILE_OPT) $$(MR_FLAGS) -iquote $$(dir $$(MR_MICRO)/$(1)) $(MR_GEN)/$(notdir $(1)).cc -o $$@
endef
$(foreach u,$(MR_UNITS),$(eval $(call MR_KERNEL,$(u))))

define MR_APP
$(BH_OBJ)/firmware/himax_arc/$(1).o: $(MR_GEN)/$(notdir $(1)).cc $(MR_DIR)/recovery.mk
	@mkdir -p $$(dir $$@)
	$$(Q)$$(CXX) -c $$(TCF_FLAGS) $$(ALL_DEFINES) $$(CXX_COMPILE_OPT) $$(BF_SYSTEM) $$(MR_FLAGS) -I$(BH_OBJ) -Wall -Wextra -Werror -Wno-error=cpp -Wno-unknown-pragmas $(MR_GEN)/$(notdir $(1)).cc -o $$@
endef
$(eval $(call MR_APP,birdhouse/bh_model))
$(eval $(call MR_APP,boot_first/bf_console))

$(MR_LOCAL): $(BH_OBJ)/%.o: $(MR_DIR)/%.cc $(CORE_ARG_FILES) $(MR_DIR)/recovery.mk
	$(Q)$(CXX) -c $(TCF_FLAGS) $(ALL_DEFINES) $(CXX_COMPILE_OPT) $(BF_SYSTEM) $(MR_FLAGS) -Wall -Wextra -Werror -Wno-error=cpp -Wno-unknown-pragmas $< -o $@
EXTRA_OBJS += $(MR_LOCAL)
$(APPL_FULL_NAME).elf: $(MR_LOCAL)
-include $(MR_LOCAL:.o=.o.d)
