# vendorwrap Makefile for mali-utgard-wrapper
KDIR ?= /lib/modules/$(shell uname -r)/build
BUILD ?= $(CURDIR)/build
VENDORWRAP ?= $(CURDIR)/vendorwrap

all: modules

$(BUILD)/.stamp: $(wildcard vendor/*/* vendor/*/*/* vendor/* compat/* patches/* $(VENDORWRAP)/include/vendorwrap/*.h) Kbuild
	rm -rf $(BUILD)
	cp -a vendor $(BUILD)
	mv $(BUILD)/Kbuild $(BUILD)/vendor_Kbuild.inc
	rm -f $(BUILD)/Makefile $(BUILD)/Kconfig
	cp -a compat $(BUILD)/compat
	mkdir -p $(BUILD)/compat/include
	cp -a $(VENDORWRAP)/include/vendorwrap $(BUILD)/compat/include/
	cp Kbuild $(BUILD)/Kbuild
	set -e; for p in $$(ls patches/*.patch 2>/dev/null | sort); do \
		echo "patch $$p"; patch -s -p1 -d $(BUILD) < $$p; done
	touch $@

modules: $(BUILD)/.stamp
	$(MAKE) -C $(KDIR) M=$(BUILD) modules

clean:
	rm -rf $(BUILD)

.PHONY: all modules clean
