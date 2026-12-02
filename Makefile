CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra
JACK   := $(shell pkg-config --cflags --libs jack)

# Default to a per-user install (no sudo needed). Override for system-wide:
#   make install PREFIX=/usr/local
PREFIX ?= $(HOME)/.local
LIBDIR  = $(PREFIX)/lib/noteofffix

BINARIES = noteofffix noteofffix_test midi_probe midi_send

all: $(BINARIES)

noteofffix: src/noteofffix.c
	$(CC) $(CFLAGS) -o $@ $< $(JACK)

# logs every lifted event to stderr (for verification)
noteofffix_debug: src/noteofffix.c
	$(CC) $(CFLAGS) -DDEBUG -o $@ $< $(JACK)

noteofffix_test: src/noteofffix_test.c
	$(CC) $(CFLAGS) -o $@ $< $(JACK)

midi_probe: src/midi_probe.c
	$(CC) $(CFLAGS) -o $@ $< $(JACK)

midi_send: src/midi_send.c
	$(CC) $(CFLAGS) -o $@ $< $(JACK)

# End-to-end self-test: starts noteofffix if needed, sends known events
# through it and checks the output byte-for-byte. Keep your hands off the
# keyboard while it runs so no stray MIDI can interfere.
test: noteofffix noteofffix_test
	./scripts/selftest.sh

install: all
	install -d $(PREFIX)/bin $(LIBDIR)
	install -m 755 noteofffix midi_probe midi_send $(PREFIX)/bin/
	install -m 755 scripts/noteofffix.sh $(LIBDIR)/noteofffix.sh
	@echo "Installed to $(PREFIX). Make sure $(PREFIX)/bin is in your PATH."

# Creates ~/.config/autostart/noteofffix.desktop so the transform starts at
# login and re-asserts the wiring (idempotent). Run after 'make install'.
install-autostart:
	install -d $(HOME)/.config/autostart
	sed 's|@SCRIPT@|$(LIBDIR)/noteofffix.sh|' scripts/noteofffix.desktop.in \
	    > $(HOME)/.config/autostart/noteofffix.desktop
	@echo "Autostart entry installed: ~/.config/autostart/noteofffix.desktop"

uninstall:
	rm -f $(PREFIX)/bin/noteofffix $(PREFIX)/bin/midi_probe $(PREFIX)/bin/midi_send
	rm -f $(LIBDIR)/noteofffix.sh
	rm -f $(HOME)/.config/autostart/noteofffix.desktop

clean:
	rm -f noteofffix noteofffix_debug noteofffix_test midi_probe midi_send

.PHONY: all test install install-autostart uninstall clean
