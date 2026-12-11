# rv32im ISA simulator.  Run from WSL:  make -C sim/isa
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
OUT  ?= $(ROOT)/build/l2/rv32sim
CC   ?= gcc

$(OUT): rv32sim.c $(ROOT)/sw/include/memmap.h $(ROOT)/sw/port/de10_video.h
	@mkdir -p $(dir $@)
	$(CC) -O2 -Wall -Wextra -I$(ROOT)/sw/include -I$(ROOT)/sw/port -I$(ROOT)/sw/third_party rv32sim.c -o $@
