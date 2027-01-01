CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -D_POSIX_C_SOURCE=200809L
CFLAGS  += -isystem third_party
LDFLAGS ?=
LDLIBS  ?= -lm

PREFIX  ?= /usr/local
TARGET   = bin/clawmotion

CORE_SRCS = \
	src/core/common.c \
	src/core/lexer.c \
	src/core/ast.c \
	src/core/parser.c \
	src/core/project.c \
	src/core/evaluator.c \
	src/core/text_render.c \
	src/core/image_out.c \
	src/core/fs_tree.c

EDITOR_SRCS = \
	src/editor/editor_state.c \
	src/editor/editor_tui.c

SRCS = src/main.c $(CORE_SRCS) $(EDITOR_SRCS)

HAVE_SDL2 := 0
ifneq ($(NO_SDL),1)
  SDL_CHECK := $(shell pkg-config --exists sdl2 2>/dev/null && echo pkg || (command -v sdl2-config >/dev/null 2>&1 && echo cfg || echo no))
  ifeq ($(SDL_CHECK),pkg)
    HAVE_SDL2 := 1
    CFLAGS    += -DHAVE_SDL2 -isystem third_party $(shell pkg-config --cflags sdl2)
    LDLIBS    += $(shell pkg-config --libs sdl2)
    SRCS      += src/editor/font_render.c src/editor/clay_renderer_sdl.c src/editor/editor_sdl.c
  else ifeq ($(SDL_CHECK),cfg)
    HAVE_SDL2 := 1
    CFLAGS    += -DHAVE_SDL2 -isystem third_party $(shell sdl2-config --cflags)
    LDLIBS    += $(shell sdl2-config --libs)
    SRCS      += src/editor/font_render.c src/editor/clay_renderer_sdl.c src/editor/editor_sdl.c
  endif
endif

OBJS = $(patsubst src/%.c,build/%.o,$(SRCS))

.PHONY: all clean install uninstall test info deps

all: info $(TARGET)

deps:
	@mkdir -p third_party
	@if [ ! -f third_party/clay.h ]; then \
		echo "Downloading third_party/clay.h..."; \
		curl -fsSL https://raw.githubusercontent.com/nicbarker/clay/main/clay.h -o third_party/clay.h; \
	fi
	@if [ ! -f third_party/stb_truetype.h ]; then \
		echo "Downloading third_party/stb_truetype.h..."; \
		curl -fsSL https://raw.githubusercontent.com/nothings/stb/master/stb_truetype.h -o third_party/stb_truetype.h; \
	fi
	@echo "Dependencies ready in third_party/"

info:
	@echo "=== ClawMotion Build ==="
	@echo "  CC:        $(CC)"
	@echo "  SDL2 GUI:  $(if $(filter 1,$(HAVE_SDL2)),enabled (Clay.h + stb_truetype),disabled (TUI Studio backend))"
	@echo "  PREFIX:    $(PREFIX)"

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)
	@echo "Built $(TARGET)"

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Isrc -c $< -o $@

install: $(TARGET)
	@mkdir -p "$(PREFIX)/bin"
	install -m 755 $(TARGET) "$(PREFIX)/bin/clawmotion"
	@echo "Installed clawmotion -> $(PREFIX)/bin/clawmotion"

uninstall:
	rm -f "$(PREFIX)/bin/clawmotion"
	@echo "Removed $(PREFIX)/bin/clawmotion"

test: $(TARGET)
	@./$(TARGET) version
	@./$(TARGET) check examples/demo
	@./$(TARGET) tree examples/demo
	@./$(TARGET) render examples/demo -t 1.9 -w 640 -h 360 -o /tmp/clawmotion_test_intro.bmp
	@./$(TARGET) render examples/demo -t 2.8 -w 640 -h 360 -o /tmp/clawmotion_test_blend.bmp
	@./$(TARGET) render examples/demo -t 4.2 -w 640 -h 360 -o /tmp/clawmotion_test_outro.bmp
	@echo "All smoke tests passed."

clean:
	rm -rf build bin
