CROSS_COMPILE ?= aarch64-linux-gnu-
CC             = $(CROSS_COMPILE)gcc
READELF        = $(CROSS_COMPILE)readelf
OUT     ?= out
VERSION ?= dev

MOD_FLAGS = -O2 -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie -fno-stack-protector \
            -fno-common -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -mcmodel=large -mpc-relative-literal-loads -mgeneral-regs-only
BIN_FLAGS = -static -O2 -Wall -Wextra -Werror

all: $(OUT)/c1_hdmi_dts.ko $(OUT)/c1_hdmi_dts_d $(OUT)/hpd64

$(OUT):
	mkdir -p $(OUT)

$(OUT)/c1_hdmi_dts.ko: src/c1_hdmi_dts.c | $(OUT)
	$(CC) $(MOD_FLAGS) -c $< -o $@
	@if $(READELF) -rW $@ | grep -q ADR_PREL_PG_HI21; then \
		echo "ERROR: ADRP relocation found in $@ (rejected by 4.4 loader)" >&2; exit 1; \
	fi

$(OUT)/c1_hdmi_dts_d: src/c1_hdmi_dts_d.c | $(OUT)
	$(CC) $(BIN_FLAGS) $< -o $@

$(OUT)/hpd64: src/hpd64.c | $(OUT)
	$(CC) $(BIN_FLAGS) $< -o $@

test:
	python3 tests/test_edid.py
	sh -n install.sh scripts/init.sh

release: all test
	rm -rf dist/lg-c1-hdmi-dts-$(VERSION)
	mkdir -p dist/lg-c1-hdmi-dts-$(VERSION)/out dist/lg-c1-hdmi-dts-$(VERSION)/scripts
	cp $(OUT)/c1_hdmi_dts.ko $(OUT)/c1_hdmi_dts_d $(OUT)/hpd64 dist/lg-c1-hdmi-dts-$(VERSION)/out/
	cp scripts/init.sh scripts/edid-dts.py dist/lg-c1-hdmi-dts-$(VERSION)/scripts/
	cp install.sh README.md LICENSE NOTICE dist/lg-c1-hdmi-dts-$(VERSION)/
	chmod 755 dist/lg-c1-hdmi-dts-$(VERSION)/install.sh dist/lg-c1-hdmi-dts-$(VERSION)/scripts/init.sh dist/lg-c1-hdmi-dts-$(VERSION)/scripts/edid-dts.py
	tar -C dist -czf dist/lg-c1-hdmi-dts-$(VERSION).tar.gz lg-c1-hdmi-dts-$(VERSION)
	cd dist && sha256sum lg-c1-hdmi-dts-$(VERSION).tar.gz > lg-c1-hdmi-dts-$(VERSION).tar.gz.sha256

clean:
	rm -rf $(OUT) dist

.PHONY: all test release clean
