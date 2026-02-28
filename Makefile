CC = gcc
CFLAGS = -O2 -Wall -Wextra
LDFLAGS = -lm
PREFIX = /usr/local

thinkled: thinkled.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

install: thinkled
	install -m 755 thinkled $(PREFIX)/bin/thinkled

uninstall:
	rm -f $(PREFIX)/bin/thinkled

clean:
	rm -f thinkled breathe

.PHONY: install uninstall clean
