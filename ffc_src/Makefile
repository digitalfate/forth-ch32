TARGET    = ffc
BUILD_DIR = build

LIBDIR   ?= ../libffs
LIB       = $(LIBDIR)/libffs.a

VMDIR    = ../vm_src

ifeq ($(origin CC),default)
CC        = gcc
endif
CFLAGS   ?= -Wall -O2 -I$(LIBDIR) -g -Wpedantic -no-pie
CFLAGS   += -I$(BUILD_DIR) -I$(VMDIR) -I.

FLEX      = flex
BISON     = bison

LEX_C          = $(BUILD_DIR)/lex.yy.c
PARSER_C       = $(BUILD_DIR)/parser.tab.c
PARSER_H       = $(BUILD_DIR)/parser.tab.h
GENERATED_SRCS = $(LEX_C) $(PARSER_C)

SRCS = $(wildcard *.c) $(GENERATED_SRCS)
HDRS = $(wildcard *.h $(LIBDIR)/*.h $(VMDIR)/*.h)

all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS) $(LIB)
	$(CC) $(CFLAGS) $(SRCS) $(LIB) -o $(TARGET)

$(LIB): FORCE
	$(MAKE) -C $(LIBDIR)

FORCE:

$(LEX_C): lexer.l $(PARSER_H) | $(BUILD_DIR)
	$(FLEX) -o $(LEX_C) lexer.l

# One run of bison makes both files
$(PARSER_C): parser.y | $(BUILD_DIR)
	$(BISON) -d -o $(PARSER_C) parser.y

$(PARSER_H): $(PARSER_C) ;

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(TARGET) $(BUILD_DIR)

.PHONY: all clean
