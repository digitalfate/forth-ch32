TARGET  = ffs

PREFIX  =

LIBDIR   ?= ../libffs
LIB       = $(LIBDIR)/libffs.a

ifeq ($(origin CC),default)
CC        = gcc
endif
CFLAGS   ?= -Wall -O2 -I$(LIBDIR) -g -Wpedantic -no-pie
OBJDUMP  ?= $(PREFIX)objdump

SRCS    = $(wildcard *.c)
HDRS    = $(wildcard *.h $(LIBDIR)/*.h)

all: $(TARGET) $(TARGET).lst

$(TARGET): $(SRCS) $(HDRS) $(LIB)
	$(CC) $(CFLAGS) $(SRCS) $(LIB) -o $(TARGET)

$(LIB): FORCE
	$(MAKE) -C $(LIBDIR)

FORCE:

$(TARGET).lst: $(TARGET)
	$(OBJDUMP) -d -S $(TARGET) > $(TARGET).lst

clean:
	rm -f $(TARGET) *.lst

distclean: clean
	$(MAKE) -C $(LIBDIR) clean

.PHONY: all clean distclean
