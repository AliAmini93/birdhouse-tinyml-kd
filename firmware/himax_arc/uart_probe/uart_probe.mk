# Only the explicit transport diagnostic replaces the early console.
LINK_OPT += -Wl,--wrap=xprintf_setup
$(OUT_DIR_ROOT)/uart_probe_%.o: $(BH_REPO)/firmware/himax_arc/uart_probe/%.c $(BH_REPO)/firmware/himax_arc/uart_probe/transport.h $(CORE_ARG_FILES) $(BH_REPO)/firmware/himax_arc/uart_probe/uart_probe.mk
	$(Q)$(CC) -c $(TCF_FLAGS) $(ALL_DEFINES) $(COMPILE_OPT) -Wall -Wextra -Werror -Wno-unknown-pragmas $< -o $@

-include $(OUT_DIR_ROOT)/uart_probe_board.o.d $(OUT_DIR_ROOT)/uart_probe_transport.o.d
