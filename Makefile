CC      ?= cc
CFLAGS  ?= -std=c17 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -Wpedantic -Isrc
LDFLAGS ?=

PREFIX     ?= /usr/local
BINDIR     := $(PREFIX)/bin
STDLIBDIR  := $(PREFIX)/lib/langc/stdlib

BUILD_DIR  := build
TARGET     := $(BUILD_DIR)/langc
SRCS       := src/main.c src/lexer.c src/parser.c src/typecheck.c src/codegen.c
OBJS       := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SRCS))
STDLIB_SRC := $(wildcard stdlib/*.lc)

.PHONY: all clean install uninstall test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%.o: src/%.c src/lang.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

test: $(TARGET)
	bash tests/run_tests.sh "$(TARGET)"

install: $(TARGET)
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 0755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/langc"
	install -d "$(DESTDIR)$(STDLIBDIR)"
	install -m 0644 $(STDLIB_SRC) "$(DESTDIR)$(STDLIBDIR)/"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/langc"
	rm -rf "$(DESTDIR)$(STDLIBDIR)"
	-rmdir "$(DESTDIR)$(PREFIX)/lib/langc" 2>/dev/null || true

clean:
	rm -rf $(BUILD_DIR)

VSCODE_EXT_DIR := tools/vscode-langc
VSCODE_EXT_VSIX = $(shell python3 -c "import json; p=json.load(open('$(VSCODE_EXT_DIR)/package.json')); print(f'$(VSCODE_EXT_DIR)/{p[\"name\"]}-{p[\"version\"]}.vsix')")

.PHONY: vscode-ext vscode-ext-install

vscode-ext:
	python3 $(VSCODE_EXT_DIR)/build_vsix.py

vscode-ext-install: vscode-ext
	code --install-extension $(VSCODE_EXT_VSIX) --force