# compressor 验收驱动的本地构建入口（与仓库主 Makefile 独立）
CC ?= gcc
BASE := -std=c11 -Wall -Wextra -I../include -g
BIN := bin

.PHONY: all plain asan run clean

all: plain asan

plain:
	@mkdir -p $(BIN)
	$(CC) $(BASE) verify_compressor.c ../src/compressor.c -o $(BIN)/verify_plain

asan:
	@mkdir -p $(BIN)
	$(CC) $(BASE) -fsanitize=address,undefined -fno-omit-frame-pointer \
		verify_compressor.c ../src/compressor.c -o $(BIN)/verify_asan

run: all
	@echo "########## PLAIN ##########"; ./$(BIN)/verify_plain
	@echo; echo "########## ASAN/UBSAN ##########"; ./$(BIN)/verify_asan

clean:
	rm -rf $(BIN)
