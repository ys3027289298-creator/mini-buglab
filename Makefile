CC ?= gcc
BASE ?= -std=c11 -Wall -Wextra -Iinclude -g -MMD
MODE ?= plain
ifeq ($(MODE),asan)
SAN := -fsanitize=address,undefined -fno-omit-frame-pointer
else ifeq ($(MODE),tsan)
SAN := -fsanitize=thread
else
SAN :=
endif
CFLAGS := $(BASE) $(SAN)
LDFLAGS := $(SAN)

SRCS := $(wildcard src/*.c)
OBJS := $(SRCS:src/%.c=build/$(MODE)/%.o)
TESTS := $(patsubst tests/test_%.c,build/$(MODE)/test_%,$(wildcard tests/test_*.c))

all: $(TESTS)

build/$(MODE):
	mkdir -p build/$(MODE)

build/$(MODE)/%.o: src/%.c | build/$(MODE)
	$(CC) $(CFLAGS) -c $< -o $@

build/$(MODE)/test_%: tests/test_%.c $(OBJS) | build/$(MODE)
	$(CC) $(CFLAGS) $< $(OBJS) $(LDFLAGS) -lpthread -o $@

run: all
	@for t in $(TESTS); do echo "== $$t"; ./$$t; echo "exit=$$?"; done

# ---- strpool 字符串池：四道门独立验收（逐串核对 / 150ns / 万串2ms / 符号表1KiB）----
# 脚本自行用 -O2 构建计时二进制、用 ASan+UBSan 构建正确性二进制、用 nm -S 量池符号，
# 记录写到 artifacts/acceptance/，JSON 账本与分段报告写到 artifacts/reports/。
strpool-accept:
	bash acceptance/run_acceptance.sh

clean:
	rm -rf build

-include $(wildcard build/*/*.d)

.PHONY: all run clean strpool-accept
