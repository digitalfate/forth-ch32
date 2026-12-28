export CC     = gcc
export LIBDIR := $(abspath libffs)

export CFLAGS = -Wall -O2 -I$(LIBDIR) -g -Wpedantic -no-pie

#CFLAGS += -fsanitize=address
#CFLAGS += -fsanitize=undefined,pointer-compare,pointer-subtract
#CFLAGS += -fanalyzer -Wanalyzer-too-complex
#CFLAGS += -Wextra -Warray-bounds=2 -Wstringop-overflow=4 -Wstrict-overflow=5

IMAGE        ?= flash.bin

all: libffs vm ffc ffs fcl $(IMAGE)

libffs:
	$(MAKE) -C libffs

vm: libffs
	$(MAKE) -C vm_src
	cp vm_src/vm ./

# The VM without the compiler, as on CH32V006
vm0: libffs
	$(MAKE) -C vm_src TARGET=vm0 COMPILER=0
	cp vm_src/vm0 ./

ffc: libffs
	$(MAKE) -C ffc_src
	cp ffc_src/ffc ./

ffs: libffs
	$(MAKE) -C ffs_src
	cp ffs_src/ffs ./

# Client of the VM behind a socket
fcl:
	$(MAKE) -C fcl_src
	cp fcl_src/fcl ./

# Words typed in the REPL live in the image too, so make creates it only when there is
# none. A new one: make image
$(IMAGE): | vm ffc ffs
	$(MAKE) -C lib image IMAGE=$(abspath $(IMAGE))

image: vm ffc ffs
	$(MAKE) -C lib image IMAGE=$(abspath $(IMAGE))

# check.sh builds everything itself, it must not get the options of this make
tests:
	env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL sh check.sh
	bash tests/test_ffs.sh ./ffs

# The image stays
clean:
	$(MAKE) -C libffs clean
	$(MAKE) -C vm_src clean
	$(MAKE) -C ffc_src clean
	$(MAKE) -C ffs_src clean
	$(MAKE) -C fcl_src clean
	rm -f vm vm0 ffc ffs fcl

.PHONY: all libffs vm vm0 ffc ffs fcl image tests clean
