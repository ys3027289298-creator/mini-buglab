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
# walker_server.c 自带 main()，只用于独立服务端目标，不链进各模块测试
LIB_SRCS := $(filter-out src/walker_server.c,$(SRCS))
OBJS := $(LIB_SRCS:src/%.c=build/$(MODE)/%.o)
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

# ---- walker 缺陷修复专用：诊断、验收、服务端 ----
WALKER_OBJS := build/$(MODE)/walker.o build/$(MODE)/walker_store.o

build/$(MODE)/walker_diag: tests/walker_diag.c | build/$(MODE)
	$(CC) $(CFLAGS) $< -o $@

build/$(MODE)/walker_accept: tests/walker_accept.c $(WALKER_OBJS) | build/$(MODE)
	$(CC) $(CFLAGS) $< $(WALKER_OBJS) $(LDFLAGS) -lm -o $@

build/$(MODE)/walker_server: src/walker_server.c $(WALKER_OBJS) | build/$(MODE)
	$(CC) $(CFLAGS) $< $(WALKER_OBJS) $(LDFLAGS) -o $@

build/$(MODE)/walker_parity: tests/walker_parity.c build/$(MODE)/walker.o | build/$(MODE)
	$(CC) $(CFLAGS) $< build/$(MODE)/walker.o $(LDFLAGS) -o $@

# 两段验收：段1 深链（退出码+访问数），段2 计时（十万节点），各出一份报告
walker-accept: build/$(MODE)/walker_accept
	@mkdir -p artifacts/reports artifacts/store
	@echo "== 段1：深链（退出码 / 访问数差）+ 段2：计时 + 栈深度 + 确定性 =="
	./build/$(MODE)/walker_accept > artifacts/reports/accept_ledger.json \
		2> artifacts/reports/accept_summary.txt; echo "accept_exit=$$?"
	@cat artifacts/reports/accept_summary.txt
	python3 -I tools/report_gen.py artifacts/reports/accept_ledger.json artifacts/reports

walker-diag: build/$(MODE)/walker_diag
	@mkdir -p artifacts/reports
	@./build/$(MODE)/walker_diag probe 1000 2>&1 | tee artifacts/reports/diag_probe.txt

clean:
	rm -rf build

-include $(wildcard build/*/*.d)

.PHONY: all run clean
