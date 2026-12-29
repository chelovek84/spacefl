# SpaceFL - plain old Makefile
#
#   make                   build ./spacefl
#   make run [DIR=path]    build and run
#   make install           install program, menu entry, icons (use sudo)
#   make uninstall         remove everything 'install' put there (use sudo)
#   make default           open folders with SpaceFL (per user, without sudo)
#   make test              try to make the copy/move engine lose data, in
#                          throwaway folders on two disks
#   make test-gui          click through the real app in a sandbox (needs
#                          bubblewrap, Xvfb, xdotool, ImageMagick, python3)
#   make clean             remove objects and binaries
#   make icons             regenerate the PNG icons from the SVG
#   make help              list targets
#
# Override like:  make PREFIX=$HOME/.local install   (per-user, no sudo)
#                 make DESTDIR=/tmp/pkg install      (staged, for packaging)

PROG        = spacefl
VERSION     = 0.9.0
PREFIX     ?= /usr/local
BINDIR     ?= $(PREFIX)/bin
DATADIR    ?= $(PREFIX)/share
APPDIR     ?= $(DATADIR)/applications
ICONDIR    ?= $(DATADIR)/icons/hicolor
DOCDIR     ?= $(DATADIR)/doc/$(PROG)

CXX         ?= g++
FLTK_CONFIG ?= fltk-config
PKG_CONFIG  ?= pkg-config
INSTALL     ?= install

CXXFLAGS   ?= -O2
CXXFLAGS   += -std=c++17 -Wall -Wextra -Wno-unused-parameter -pthread
CPPFLAGS   += -DSPACEFL_VERSION=\"$(VERSION)\" \
              $(shell $(FLTK_CONFIG) --use-images --cxxflags) \
              $(shell $(PKG_CONFIG) --cflags gio-unix-2.0 pangocairo)
LDLIBS     += $(shell $(FLTK_CONFIG) --use-images --ldflags) \
              $(shell $(PKG_CONFIG) --libs gio-unix-2.0 pangocairo) -ldl -pthread

SRCS = $(wildcard src/*.cpp)
OBJS = $(SRCS:src/%.cpp=obj/%.o)
ICON_SIZES = 16 24 32 48 64 128 256

.PHONY: all run install uninstall default clean icons help test test-gui

all: $(PROG)

$(PROG): $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

obj/%.o: src/%.cpp Makefile | obj
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c -o $@ $<

obj:
	mkdir -p obj

run: $(PROG)
	./$(PROG) $(DIR)

test:
	tests/run.sh

test-gui: $(PROG)
	tests/gui_test.sh ./$(PROG)

define refresh_caches
	@if [ -z "$(DESTDIR)" ]; then \
		command -v update-desktop-database >/dev/null && update-desktop-database -q $(APPDIR) || true; \
		command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t -f $(ICONDIR) 2>/dev/null || true; \
	fi
endef

install: $(PROG)
	$(INSTALL) -Dm755 $(PROG) $(DESTDIR)$(BINDIR)/$(PROG)
	$(INSTALL) -Dm644 data/$(PROG).desktop $(DESTDIR)$(APPDIR)/$(PROG).desktop
	$(INSTALL) -Dm644 data/icons/$(PROG).svg $(DESTDIR)$(ICONDIR)/scalable/apps/$(PROG).svg
	for s in $(ICON_SIZES); do \
		$(INSTALL) -Dm644 data/icons/$(PROG)-$$s.png $(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps/$(PROG).png || exit 1; \
	done
	$(INSTALL) -Dm644 README.md $(DESTDIR)$(DOCDIR)/README.md
	$(refresh_caches)
	@echo
	@echo "Installed. SpaceFL is now in the menu (System)."
	@echo "To open folders with it by default, run (without sudo):  make default"

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(PROG)
	rm -f $(DESTDIR)$(APPDIR)/$(PROG).desktop
	rm -f $(DESTDIR)$(ICONDIR)/scalable/apps/$(PROG).svg
	for s in $(ICON_SIZES); do rm -f $(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps/$(PROG).png; done
	rm -f $(DESTDIR)$(DOCDIR)/README.md
	-rmdir $(DESTDIR)$(DOCDIR) 2>/dev/null
	$(refresh_caches)
	@echo "Uninstalled $(PROG) from $(DESTDIR)$(PREFIX)"

# Per-user file association (writes ~/.config/mimeapps.list).
default:
	@if [ "$$(id -u)" = 0 ]; then echo "Run 'make default' as your normal user, not with sudo."; exit 1; fi
	@xdg-mime query default inode/directory | sed 's/^/Was: /'
	xdg-mime default $(PROG).desktop inode/directory
	@echo "Folders now open with: $$(xdg-mime query default inode/directory)"
	@echo "To go back: xdg-mime default <the old one> inode/directory"

clean:
	rm -f obj/*.o obj/*.d $(PROG)
	-rmdir obj 2>/dev/null

# Maintainer target: needs ImageMagick. The results are committed.
icons: data/icons/$(PROG).svg
	for s in $(ICON_SIZES); do \
		convert -background none -density $$((s * 2 * 96 / 128)) $< -resize $${s}x$${s} \
			PNG32:data/icons/$(PROG)-$$s.png || exit 1; \
	done

help:
	@sed -n '3,15p' Makefile | sed 's/^# \{0,1\}//'

-include $(OBJS:.o=.d)
