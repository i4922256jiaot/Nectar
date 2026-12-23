# Nectar 2.0.0-c — build the C11 interpreter and terminal browser.
# make         编译到 解释器/可执行程序/nectar
# make test    运行内置自检
# make clean   删除构建产物

CC ?= cc
CFLAGS ?= -O2
CSTD := -std=c11
WARNINGS := -Wall -Wextra -Wpedantic
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -I解释器/C语言版

INTERPRETER_DIR := 解释器/C语言版
BROWSER_DIR := 浏览器/源代码
TARGET := 解释器/可执行程序/nectar

SOURCES := \
	$(INTERPRETER_DIR)/main.c \
	$(INTERPRETER_DIR)/util.c \
	$(INTERPRETER_DIR)/lexer.c \
	$(INTERPRETER_DIR)/parser.c \
	$(INTERPRETER_DIR)/eval.c \
	$(INTERPRETER_DIR)/engine.c \
	$(INTERPRETER_DIR)/examples_data.c \
	$(INTERPRETER_DIR)/selftest.c \
	$(BROWSER_DIR)/tui.c \
	$(BROWSER_DIR)/http.c

HEADERS := $(INTERPRETER_DIR)/nectar.h $(BROWSER_DIR)/tui_tail.inc

.PHONY: all test clean

all: $(TARGET)

$(TARGET): $(SOURCES) $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CSTD) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) $(SOURCES) $(LDFLAGS) -o $@

test: $(TARGET)
	./$(TARGET) selftest

clean:
	rm -f $(TARGET)
