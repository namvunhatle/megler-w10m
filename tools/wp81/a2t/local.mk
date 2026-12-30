# From the repository root: make -j6 -f tools/wp81/a2t/local.mk GUEST=/path/to/guest test
PYTHON ?= $(HOME)/.cache/a32venv/bin/python
QEMU ?= qemu-arm-static
OUT := build/wp81-local
export ZIG_GLOBAL_CACHE_DIR := $(abspath $(OUT)/zig)
ZCC := $(PYTHON) -m ziglang cc -target arm-linux-musleabihf -mcpu=cortex_a9
SRC := $(shell find core/src core/tests -maxdepth 3 -name '*.c' ! -path 'core/tests/guest/*') $(filter-out core/third_party/zlib/gz%.c,$(wildcard core/third_party/zlib/*.c))
ifeq ($(shell getconf PAGESIZE),16384)
SRC += tools/wp81/a2t/local-realloc.c
LOCAL_LINK := -Wl,--wrap=realloc
endif
OBJ := $(SRC:%.c=$(OUT)/%.o)
GROUPS ?= a2t_calls,guest_arm
.PHONY: test
test: $(OUT)/mg_tests
	@test -f "$(GUEST)/libt_basic_arm.so" || { echo "Set GUEST to the ARM guest directory"; exit 2; }
	@set -e; ulimit -c 0; scratch=$$(mktemp -d "$(abspath $(OUT))/run.XXXXXX"); \
	mkdir "$$scratch/flags"; for flag in $(FLAGS); do touch "$$scratch/flags/$$flag"; done; \
	echo "Scratch $$scratch"; MG_TESTS_ONLY=$(GROUPS) timeout 300 $(QEMU) $< "$(abspath $(GUEST))" "$$scratch"
$(OUT)/mg_tests: $(OBJ)
	@$(ZCC) -static $(LOCAL_LINK) -o $@ $^ -lm -lpthread
$(OUT)/%.o: %.c tools/wp81/a2t/local.mk
	@mkdir -p $(@D)
	@$(ZCC) -Wno-date-time -mthumb -std=gnu11 -O1 -g -D_GNU_SOURCE -DMEGLER_WP81=1 -DMG_TEST_WP81_VIEWS=1 \
	-Icore/include -Icore/third_party/zlib -Icore/third_party/libxaac -Icore/third_party/libvpx -MMD -MP -c $< -o $@
-include $(OBJ:.o=.d)

.PHONY: tls
tls: $(OUT)/mg_tests
	@test -f "$(RUNTIME)/libcrypto.so" || { echo "Set RUNTIME to the Android lib directory"; exit 2; }
	@ulimit -c 0; MG_TESTS_LOAD_RUNTIME="$(abspath $(RUNTIME))" timeout 60 $(QEMU) $< --load "$(abspath $(RUNTIME))" libcrypto.so libssl.so libjavacrypto.so
