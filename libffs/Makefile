BUILDDIR  = build
LIBDIR   ?= .
LIB       = $(LIBDIR)/libffs.a

ifeq ($(origin CC),default)
CC        = gcc
endif
CFLAGS   ?= -Wall -O2 -I$(LIBDIR) -g -Wpedantic -no-pie
CFLAGS   += -I$(BUILDDIR) -MMD -MP

SRCS     = fs_boot.c fs_misc.c fs_format.c fs_core.c fs_dict.c fs.c bytecode.c init_file.c 
OBJS     = $(addprefix $(BUILDDIR)/, $(SRCS:.c=.o))
DEPS     = $(OBJS:.o=.d)

all: $(LIB)

$(LIB): $(OBJS)
	$(AR) rcs $@ $^

$(BUILDDIR)/%.o: %.c | $(BUILDDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILDDIR):
	mkdir -p $(BUILDDIR)

clean:
	rm -rf $(BUILDDIR) $(LIB)

-include $(DEPS)

.PHONY: all clean
