CC      ?= cc
PREFIX  ?= /usr/local
BINDIR  := $(DESTDIR)$(PREFIX)/bin
DATADIR := $(DESTDIR)$(PREFIX)/share/ded
APPDIR  := $(DESTDIR)$(PREFIX)/share/applications
ICONDIR := $(DESTDIR)$(PREFIX)/share/icons/hicolor
ICON_SIZES := 16 32 48 64 128 256 512

PKGS    := sdl2 glew freetype2
CFLAGS  := -Wall -Wextra -std=c11 -pedantic -O2 -DDED_DATA_DIR=\"$(PREFIX)/share/ded\" $(shell pkg-config --cflags $(PKGS))
LDFLAGS := -lm $(shell pkg-config --libs $(PKGS))

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    CFLAGS += -framework OpenGL
endif

SRC := src/main.c \
       src/la.c \
       src/editor.c \
       src/file_browser.c \
       src/free_glyph.c \
       src/simple_renderer.c \
       src/common.c \
       src/lexer.c \
       src/language.c \
       src/effects.c \
       src/hacker_typer.c \
       src/audio.c \
       src/spell.c \
       src/markdown.c \
       src/config.c

TARGET := ded

.PHONY: all build run install install-user uninstall uninstall-user deb win64 win64-installer clean

all: build

build: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC) $(LDFLAGS)

run: $(TARGET)
	./$(TARGET) $(ARGS)

install: $(TARGET)
	install -d "$(BINDIR)" "$(DATADIR)/fonts" "$(DATADIR)/shaders" "$(DATADIR)/dicts" "$(APPDIR)"
	install -m 755 "$(TARGET)" "$(BINDIR)/$(TARGET)"
	install -m 644 fonts/*.ttf "$(DATADIR)/fonts/"
	install -m 644 shaders/*.vert shaders/*.frag "$(DATADIR)/shaders/"
	install -m 644 dicts/*.txt "$(DATADIR)/dicts/"
	for size in $(ICON_SIZES); do \
		install -d "$(ICONDIR)/$${size}x$${size}/apps"; \
		install -m 644 "assets/icons/ded-$${size}.png" "$(ICONDIR)/$${size}x$${size}/apps/ded.png"; \
	done
	printf '[Desktop Entry]\nType=Application\nName=ded\nComment=Dramatic Editor\nExec=%s/bin/ded %%F\nIcon=ded\nStartupWMClass=ded\nTerminal=false\nCategories=Development;TextEditor;\n' "$(PREFIX)" > "$(APPDIR)/ded.desktop"
	chmod 644 "$(APPDIR)/ded.desktop"
	@if command -v gtk-update-icon-cache >/dev/null 2>&1; then \
		gtk-update-icon-cache -f -t "$(ICONDIR)" >/dev/null 2>&1 || true; \
	fi

install-user:
	$(MAKE) PREFIX="$(HOME)/.local" install

uninstall:
	rm -f "$(BINDIR)/$(TARGET)"
	rm -rf "$(DATADIR)"
	rm -f "$(APPDIR)/ded.desktop"
	for size in $(ICON_SIZES); do \
		rm -f "$(ICONDIR)/$${size}x$${size}/apps/ded.png"; \
	done
	@if command -v gtk-update-icon-cache >/dev/null 2>&1; then \
		gtk-update-icon-cache -f -t "$(ICONDIR)" >/dev/null 2>&1 || true; \
	fi

uninstall-user:
	$(MAKE) PREFIX="$(HOME)/.local" uninstall

deb:
	./scripts/package-deb.sh

win64:
	./scripts/package-win64.sh

win64-installer:
	./scripts/package-win64.sh --installer-only

clean:
	rm -f "$(TARGET)"
