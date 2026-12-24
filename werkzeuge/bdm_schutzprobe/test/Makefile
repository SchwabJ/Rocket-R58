# Host-Test der Schutzprobe. Aufruf über pruefen.sh.
ORT ?= build
CC = clang
LESER = ../../bdm_leser/kern
W = -std=c11 -Wall -Wextra -Wconversion -Wshadow -Wpedantic -Werror -Wno-unused-command-line-argument -Wno-variadic-macro-arguments-omitted
SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all
MODELL = probe_modell.c
KERN = $(wildcard ../kern/*) $(wildcard $(LESER)/*) $(MODELL) probe_modell.h bdm_port.h Makefile
# Die Schutzprobe läuft auf dem ESP32-C3 mit 160 MHz
I = -DSIM_MHZ=160 -I../kern -I. -I$(LESER)

alles: $(ORT)/probe_test $(ORT)/probe_host

$(ORT):
	mkdir -p $@

$(ORT)/probe_test: probe_test.c $(KERN) | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ probe_test.c ../kern/probe_dienst.c $(MODELL)

$(ORT)/probe_test_san: probe_test.c $(KERN) | $(ORT)
	$(CC) $(W) -O1 $(SAN) $(I) -o $@ probe_test.c ../kern/probe_dienst.c $(MODELL)

$(ORT)/probe_host: probe_host.c $(KERN) | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ probe_host.c ../kern/probe_kern.c ../kern/probe_dienst.c $(MODELL)

.PHONY: alles
