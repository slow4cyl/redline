# xbar-probe helpers.
# Default target: the 11 plain-C tools (cc + libc only; the nvapi_* tools
# dlopen libnvidia-api.so.1 at RUNTIME — no build-time NVIDIA dependency).
# CUDA helpers (need nvcc): `make cuda` -> cuinit, load.
CC      ?= cc
CFLAGS  ?= -O2 -Wall
LDFLAGS := -ldl

C_TOOLS := bounds diff_test inspect nvapi_volt_dump nvapi_volt_probe \
           nvapi_volt_test ocx_set_stock probe2 probe_fam1 probe_ids \
           stock_dump write_test xbar_clock_demo

.PHONY: all cuda clean
all: $(C_TOOLS)

%: %.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

cuda: cuinit load

cuinit: cuinit.c
	nvcc -O2 -o cuinit cuinit.c

load: load.cu
	nvcc -O2 -o load load.cu

clean:
	rm -f $(C_TOOLS) cuinit load
