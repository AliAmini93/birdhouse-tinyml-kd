# The wrapper supplies APPL_OBJS and SCENARIO_APP_OBJS before the SDK expands
# the ELF prerequisites. Keep the Grove linker, board archives and startup.
$(OUT_DIR_ROOT)/boot_probe.o: $(BH_REPO)/firmware/himax_arc/boot_probe/boot_probe.c $(CORE_ARG_FILES) $(BH_REPO)/firmware/himax_arc/boot_probe/boot_probe.mk
	$(Q)$(CC) -c $(TCF_FLAGS) $(ALL_DEFINES) $(COMPILE_OPT) -Wall -Wextra -Werror -Wno-unknown-pragmas $< -o $@

-include $(OUT_DIR_ROOT)/boot_probe.o.d
