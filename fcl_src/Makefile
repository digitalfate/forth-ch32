TARGET  = fcl

VMDIR   = ../vm_src
FSDIR   = ../libffs

ifeq ($(origin CC),default)
CC      = gcc
endif
CFLAGS ?= -Wall -O2 -g -Wpedantic -no-pie

all: $(TARGET)

$(TARGET): fcl.c fit.c fit.h fcl_messages.h $(VMDIR)/mac.c $(VMDIR)/mac.h $(VMDIR)/modbus.h $(FSDIR)/global.h Makefile
	$(CC) $(CFLAGS) -I$(VMDIR) -I$(FSDIR) fcl.c fit.c $(VMDIR)/mac.c -o $(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: all clean
