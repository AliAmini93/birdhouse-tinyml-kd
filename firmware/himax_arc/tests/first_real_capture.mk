# Host test for the first real capture from the post-self-test state.
#
#   make -C firmware/himax_arc/tests -f first_real_capture.mk BUILD=<dir> run-first-real-capture
#   make -C firmware/himax_arc/tests -f first_real_capture.mk BUILD=<dir> SAN=1 run-first-real-capture
#
# The existing Makefile is included unchanged; this file only adds one test
# program. The profile is always the model-init recovery profile, the one the
# board runs (build BHF1-2bd9272eea95ad35): guarded model wrapper, first-party
# kernels, and the gate with the same four link-time interpositions.
#
# Everything here runs on the development PC. Nothing talks to the board.
PROFILE := modelfix

include Makefile

FRC_TEST := $(OBJ)/test_first_real_capture
$(FRC_TEST): $(R)/himax_arc/tests/test_first_real_capture.o $(R)/himax_arc/tests/bf_fake_pdm.o \
             $(R)/himax_arc/tests/fake_aud_lib.o $(BF_OBJS) $(CORE_OBJS) $(PORT_OBJS) \
             $(PIPE_OBJS) $(MODEL_OBJS) $(MI)/mi_gate.o $(TFLM_LIB)
	$(CXX) $(SANFLAGS) $(MI_WRAPS) -o $@ $^ -lm

.PHONY: first-real-capture run-first-real-capture
first-real-capture: $(FRC_TEST)
run-first-real-capture: $(FRC_TEST)
	$(FRC_TEST)
