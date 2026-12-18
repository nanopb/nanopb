# Test case for tools/nanopb_api_updater.py
#
# simple.c is the unmodified examples/simple/simple.c from nanopb 0.4.
# Do not update it to the new API: the purpose of this test is to convert
# it using the updater script and to check that the result builds and runs.

# Include the nanopb provided Makefile rules
include ../../extra/nanopb.mk

PYTHON ?= python3
UPDATER = $(NANOPB_DIR)/tools/nanopb_api_updater.py

# Compiler flags to enable all warnings & debug info
CFLAGS = -Wall -Werror -g -O0
CFLAGS += "-I$(NANOPB_INCLUDE)" -I.

# C source code files that are required
CSRC  = build/simple.c             # The main program, converted to new API
CSRC += simple.pb.c                # The compiled protocol definition
CSRC += $(NANOPB_CORE)             # The nanopb core .c files

.PHONY: test clean
.DELETE_ON_ERROR:

# Run the converted program
test: build/simple
	./build/simple

# Build rule for the main program
build/simple: $(CSRC)
	$(CC) $(CFLAGS) -o $@ $(CSRC)

# Convert a copy of the old source code to the new API
build/simple.c: simple.c $(UPDATER)
	mkdir -p build
	cp simple.c $@
	$(PYTHON) $(UPDATER) $@

clean:
	rm -rf build simple.pb.c simple.pb.h
