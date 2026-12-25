.DEFAULT_GOAL := all
# Native Linux build. Windows builds stay in nv-210mhz-toolkit/build.ps1.
CC = gcc
SRC := nv-210mhz-toolkit/src/linux
CORE_DIR := nv-210mhz-toolkit/src/core
BUILD := build
CPPFLAGS += -I$(SRC) -I$(CORE_DIR)
CFLAGS ?= -O2 -g
WARN := -std=c11 -Wall -Wextra -Werror
HARDEN ?= -fhardened -Wno-hardened
COMPILE = $(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $(HARDEN)
CORE_HDRS := $(CORE_DIR)/gpu_ids.h $(CORE_DIR)/vbios.h $(CORE_DIR)/sha256.h
CORE_SRCS := $(CORE_DIR)/sha256.c $(CORE_DIR)/vbios_parse.c $(CORE_DIR)/ada_reloc.c $(CORE_DIR)/vbios_patch.c

.PHONY: test-portable
test-portable: $(BUILD)/test_portable $(BUILD)/test_curve
	./$<
	./$(BUILD)/test_curve 2>$(BUILD)/test_curve.log

$(BUILD):
	mkdir -p $@

$(BUILD)/test_portable: tests/test_portable.c $(CORE_SRCS) $(CORE_HDRS) $(SRC)/thermal_guard.h | $(BUILD)
	$(COMPILE) $(filter %.c,$^) $(LDFLAGS) -o $@

.PHONY: test-cli
test-cli: $(BUILD)/mock_cli
	python3 tests/test_cli.py $<

$(BUILD)/mock_cli: $(SRC)/linux_main.c tests/mock_context.c $(CORE_SRCS) $(CORE_HDRS) $(SRC)/linux_gpu.h $(SRC)/cli.h | $(BUILD)
	$(COMPILE) -DDELL_NV_TEST_MODE $(filter %.c,$^) $(LDFLAGS) -o $@

.PHONY: all test test-gpu test-offline-parity test-gui-contract test-live install uninstall
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin

all: $(BUILD)/nv-210mhz-fix $(BUILD)/ab-clean-curve $(BUILD)/nv-210mhz-gui

$(BUILD)/nv-210mhz-fix: $(SRC)/linux_main.c $(SRC)/linux_gpu.c $(CORE_SRCS) $(CORE_HDRS) $(SRC)/linux_gpu.h $(SRC)/cli.h | $(BUILD)
	$(COMPILE) $(filter %.c,$^) $(LDFLAGS) -ldl -o $@

$(BUILD)/nv-210mhz-gui: $(SRC)/linux_gui.c | $(BUILD)
	$(COMPILE) $< $(LDFLAGS) -ldl -lpthread -o $@

install: all
	install -Dm755 $(BUILD)/nv-210mhz-fix $(DESTDIR)$(BINDIR)/nv-210mhz-fix
	install -Dm755 $(BUILD)/ab-clean-curve $(DESTDIR)$(BINDIR)/ab-clean-curve
	install -Dm755 $(BUILD)/nv-210mhz-gui $(DESTDIR)$(BINDIR)/nv-210mhz-gui

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/nv-210mhz-fix $(DESTDIR)$(BINDIR)/ab-clean-curve $(DESTDIR)$(BINDIR)/nv-210mhz-gui

test: all test-core test-portable test-cli test-gui-contract test-gpu test-profiles test-offline-parity

test-gui-contract: $(BUILD)/mock_cli
	python3 tests/test_gui_contract.py $<

.PHONY: test-core
test-core: $(BUILD)/test_core
	./$< evidence/runs/nvapi-running-vbios-20261109.bin

$(BUILD)/test_core: nv-210mhz-toolkit/tests/test_core.c $(CORE_SRCS) | $(BUILD)
	$(CC) -I$(CORE_DIR) $(CFLAGS) $(WARN) $(HARDEN) $^ $(LDFLAGS) -o $@

test-offline-parity: $(BUILD)/nv-210mhz-fix
	./$< --help >/dev/null
	python3 tests/test_offline_parity.py $<

test-live: $(BUILD)/nv-210mhz-fix
	./$< diagnose
	./$< check-reapply

test-gpu:
	CC="$(CC)" CFLAGS="$(CFLAGS) $(WARN)" bash tests/test_gpu.sh

.PHONY: test-profiles

$(BUILD)/ab-clean-curve: $(SRC)/ab_linux.c $(CORE_DIR)/sha256.c $(SRC)/curve.h $(CORE_DIR)/sha256.h | $(BUILD)
	$(COMPILE) $(filter %.c,$^) $(LDFLAGS) -lm -o $@

test-profiles: $(BUILD)/ab-clean-curve
	python3 tests/test_profiles.py $<

$(BUILD)/test_curve: tests/test_curve.c $(SRC)/curve.h | $(BUILD)
	$(COMPILE) $< $(LDFLAGS) -lm -o $@
