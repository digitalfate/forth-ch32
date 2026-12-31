# A new flash image with everything the system needs.
# The old image is replaced only when all steps are done.
IMAGE    ?= ../flash.bin
SIZE     ?= 2M

FFC       = ../ffc
FFS       = ../ffs
VM        = ../vm

WORK      = $(IMAGE).new

# Tasks and names of units, optional
INIT      = $(wildcard INIT.SYS)

image:
	rm -f $(WORK)
	$(FFC) -y -s $(SIZE) -f $(WORK) -S system.fs
ifneq ($(INIT),)
	$(FFS) -y -f $(WORK) -u 0,1 -w $(INIT)
endif
	$(FFC) -y -f $(WORK) -u 1,1 clean.fs
	$(FFC) -y -f $(WORK) -u 1,2 install.fs
	$(FFC) -y -f $(WORK) -u 1,3 remove.fs
	$(FFS) -y -f $(WORK) -u 1,5 -w help.txt
	$(VM) -f $(WORK) -e '[1,1]clean' < /dev/null
	mv -f $(WORK) $(IMAGE)
	@echo "$(IMAGE) is ready"

.PHONY: image
