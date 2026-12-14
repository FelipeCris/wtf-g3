# wtfg3-mods build — cross-compile loader + UI/SDR mods for aarch64 (the
# goggles' CPU) against BIONIC (the device's libc).
#
# Preferred: `make docker` (no host toolchain needed; builds with the NDK in
# Docker). A glibc cross gcc is NOT usable for device artifacts: its output
# has DT_NEEDED "libc.so.6" + GLIBC_* symbol versions, which the Android
# linker refuses to load.
# Fallback:  `make CC=aarch64-linux-android28-clang` with the NDK on PATH.
# Check only:`make check-host` (host gcc -fsyntax-only; no cross compiler).

CROSS   ?= aarch64-linux-android28-
CC      ?= $(CROSS)clang
HOSTCC  ?= gcc
BUILD   := build
CFLAGS  := -O2 -Wall -Wextra -fPIC -fvisibility=hidden -I.
# Bionic folds dlopen + pthread into libc.so; -ldl/-lpthread would only add
# needless DT_NEEDED entries on-device.
LDFLAGS := -shared
# Loader-only ELF DT_FLAGS_1:
#   -z global   (DF_1_GLOBAL): exposes wtfg3_health_signal to dlsym(RTLD_DEFAULT)
#               even when stock libduml_frwk.so dlopen()s self_lib with RTLD_LOCAL
#               (no-op under LD_PRELOAD, which is already global).
#   -z nodelete (DF_1_NODELETE): pins the loader so detached worker threads can
#               never run in unmapped pages if a host error path calls dlclose().
LOADER_LDFLAGS := $(LDFLAGS) -Wl,-z,global -Wl,-z,nodelete

LOADER  := $(BUILD)/libwtfg3_loader.so
MODS    := $(BUILD)/mod_menu_inject.so \
           $(BUILD)/mod_analog_menu.so \
           $(BUILD)/mod_analog_video.so \
           $(BUILD)/mod_sdr_view.so \
           $(BUILD)/mod_input_guard.so \
           $(BUILD)/mod_display_hook.so

BUILD_H := build_host

.PHONY: all loader mods clean docker check-host test-host test-menu test-analog test-analog-video test-sdr-view test-input test-display-hook test-health test-contract

all: loader mods

loader: $(LOADER)
mods: $(MODS)

$(BUILD):
	mkdir -p $(BUILD)

$(LOADER): loader/loader.c loader/loader_config.h loader/marker.h api.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LOADER_LDFLAGS)

$(BUILD)/mod_menu_inject.so: mods/menu-inject/menu_inject.c api.h | $(BUILD)
	$(CC) $(CFLAGS) -DWTFG3_LOADER -o $@ $< $(LDFLAGS)

$(BUILD)/mod_analog_menu.so: mods/analog-menu/analog_menu.c api.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BUILD)/mod_analog_video.so: mods/analog-video/analog_video.c ../sdr/fm_cvbs_demod.c ../sdr/fm_cvbs_demod.h ../sdr/dji_vop_display.c ../sdr/dji_vop_display.h api.h | $(BUILD)
	$(CC) $(CFLAGS) -DWTFG3_ANALOG_VIDEO_EXTERNAL_SDR -o $@ mods/analog-video/analog_video.c ../sdr/fm_cvbs_demod.c ../sdr/dji_vop_display.c $(LDFLAGS)

$(BUILD)/mod_sdr_view.so: mods/sdr-view/sdr_view.c api.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BUILD)/mod_input_guard.so: mods/input-guard/input_guard.c api.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BUILD)/mod_display_hook.so: mods/display-hook/display_hook.c api.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

# Host syntax check when no cross compiler is available:
check-host:
	$(HOSTCC) -fsyntax-only -I. loader/loader.c \
	    mods/menu-inject/menu_inject.c \
	    mods/analog-menu/analog_menu.c \
	    mods/sdr-view/sdr_view.c \
	    mods/input-guard/input_guard.c \
	    mods/display-hook/display_hook.c
	@echo "host syntax OK"

test-host: test-health test-menu test-analog test-analog-video test-sdr-view test-input test-display-hook test-contract

# Standalone host test for the menu-inject mod (fake EW data source).
test-menu:
	sh mods/menu-inject/test_host.sh
	python3 host/menu_actions.py --self-test

# menu-inject PLFC1 feature-contract validation (pure python; no device/NDK).
test-contract:
	python3 mods/menu-inject/test_contract.py

test-analog:
	sh mods/analog-menu/test_host.sh
	for t in mods/analog-menu/themes/*/theme.json; do \
	    python3 host/analog_theme.py --check $$t; \
	done
	rm -rf /tmp/wtfg3-theme-smoke
	python3 host/analog_theme.py --new "Smoke" --base dji-dark \
	    --out /tmp/wtfg3-theme-smoke
	python3 host/analog_theme.py --check /tmp/wtfg3-theme-smoke/smoke/theme.json
	rm -rf /tmp/wtfg3-theme-smoke

test-analog-video:
	sh mods/analog-video/test_host.sh

test-sdr-view:
	sh mods/sdr-view/test_host.sh

# input-guard: absolute-jump/trampoline/patch encoding + suppression decision.
test-input:
	sh mods/input-guard/test_host.sh

# display-hook: pass-through, counter and exported interposition.
test-display-hook:
	sh mods/display-hook/test_host.sh

# render health + loader config + G3 ro.boot.json installer selftest.
test-health:
	sh loader/test_host.sh
	python3 host/test_field_health.py
	python3 host/mod_toggle.py --self-test
	python3 ../inject/g3_boot_json_install.py --selftest

# Docker cross-build: image contains the NDK r27c aarch64 toolchain.
docker:
	docker build -t opendji-mods-builder -f Dockerfile .
	@mkdir -p $(BUILD)
	docker run --rm -v "$(CURDIR)/$(BUILD)":/out opendji-mods-builder \
	    sh -c "cp /src/build/*.so /out/"
	@echo "artifacts in $(BUILD)/ (verify: file $(BUILD)/*.so => ARM aarch64)"

clean:
	rm -rf $(BUILD) $(BUILD_H)
