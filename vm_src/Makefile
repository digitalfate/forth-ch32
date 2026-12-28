TARGET = vm

LIBDIR   ?= ../libffs
LIB       = $(LIBDIR)/libffs.a

ifeq ($(origin CC),default)
CC        = gcc
endif
CFLAGS   ?= -Wall -O2 -I$(LIBDIR) -g -Wpedantic -no-pie
OBJDUMP  ?= $(PREFIX)objdump

# The platform: hal_linux.c. hal_ch32.c is built by chip_ch32.sh
HAL      ?= linux

# 0: no compiler in the VM, words come from the host (CH32V006)
COMPILER ?= 1

SRCS = $(filter-out hal_%.c, $(wildcard *.c)) hal_$(HAL).c
# The trace is a debugging tool of the host, the socket is only there too
ifneq ($(HAL),linux)
SRCS := $(filter-out vm_trace.c net_linux.c, $(SRCS))
else
LDLIBS = -pthread
endif

# Its own directory for every variant: the objects are different
BUILD = build/$(HAL)-$(COMPILER)
OBJS  = $(SRCS:%.c=$(BUILD)/%.o)

all: $(TARGET) $(TARGET).lst


$(TARGET): $(OBJS) $(LIB)
	$(CC) $(CFLAGS) $(OBJS) $(LIB) $(LDLIBS) -o $(TARGET)

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CC) $(CFLAGS) -DCOMPILER=$(COMPILER) -MMD -MP -c $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

$(TARGET).lst: $(TARGET)
	$(OBJDUMP) -d -S $(TARGET) > $(TARGET).lst

$(LIB): FORCE
	$(MAKE) -C $(LIBDIR)

FORCE:

clean:
	rm -f $(TARGET) vm0 *.lst
	rm -rf build

-include $(OBJS:.o=.d)
