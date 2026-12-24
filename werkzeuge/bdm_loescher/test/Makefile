# Host-Test des Löschers. Aufruf über pruefen.sh. Chipmodell und Pin-Schicht sind die des Schreibers.
ORT ?= build
CC = clang
LESER = ../../bdm_leser/kern
SCHREIBER = ../../bdm_schreiber
ORIGINAL = ../../../firmware/original
W = -std=c11 -Wall -Wextra -Wconversion -Wshadow -Wpedantic -Werror -Wno-unused-command-line-argument -Wno-variadic-macro-arguments-omitted
SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all
MODELL = $(SCHREIBER)/test/pa32_modell.c
KERN = $(wildcard ../kern/*) $(wildcard $(SCHREIBER)/kern/*) $(LESER)/bdm_kern.c $(LESER)/bdm_kern.h \
       $(MODELL) $(SCHREIBER)/test/pa32_modell.h $(SCHREIBER)/test/bdm_port.h bild.h Makefile
# Der Löscher läuft auf dem ESP32-C3 mit 160 MHz
I = -DSIM_MHZ=160 -I../kern -I$(SCHREIBER)/test -I$(SCHREIBER)/kern -I$(LESER)
OR = $(wildcard $(ORIGINAL)/kern/*.c) $(ORIGINAL)/../gemeinsam/rr_protokoll.c

alles: $(ORT)/loescher_test $(ORT)/loescher_host $(ORT)/marke_test

$(ORT):
	mkdir -p $@

$(ORT)/loescher_test: loescher_test.c $(KERN) | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ loescher_test.c ../kern/ansehen_kern.c ../kern/loescher_dienst.c $(MODELL)

$(ORT)/loescher_test_san: loescher_test.c $(KERN) | $(ORT)
	$(CC) $(W) -O1 $(SAN) $(I) -o $@ loescher_test.c ../kern/ansehen_kern.c ../kern/loescher_dienst.c $(MODELL)

$(ORT)/loescher_host: loescher_host.c $(KERN) | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ loescher_host.c ../kern/loescher_kern.c ../kern/loescher_dienst.c $(MODELL)

# Liest unser EEPROM-Abbild mit dem echten Kern der eigenen Software
$(ORT)/marke_test: marke_test.c $(OR) $(wildcard $(ORIGINAL)/kern/*.h) Makefile | $(ORT)
	$(CC) -std=gnu23 -O1 -w $(SAN) -I$(ORIGINAL)/kern -I$(ORIGINAL)/../gemeinsam -o $@ marke_test.c $(wildcard $(ORIGINAL)/kern/*.c)

# Die eigene Software als Prüfbau, in einem eigenen Ordner: firmware/original/bau gehört anderen Läufen
$(ORT)/fw/hal/pruefbau.pruef: $(wildcard $(ORIGINAL)/kern/*) $(wildcard $(ORIGINAL)/hal/*) | $(ORT)
	$(MAKE) -s -C $(ORIGINAL) BAU=$(abspath $(ORT)/fw) $(abspath $(ORT)/fw)/hal/pruefbau.pruef

.PHONY: alles
