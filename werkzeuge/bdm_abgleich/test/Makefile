# Host-Test des Abgleichs. Aufruf über pruefen.sh. Chipmodell und Pin-Schicht sind die des Schreibers.
ORT ?= build
CC = clang
LESER = ../../bdm_leser/kern
MODELLORT = ../../bdm_schreiber/test
W = -std=c11 -Wall -Wextra -Wconversion -Wshadow -Wpedantic -Werror -Wno-unused-command-line-argument -Wno-variadic-macro-arguments-omitted
SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all
MODELL = $(MODELLORT)/pa32_modell.c
KERN = $(wildcard ../kern/*) $(wildcard $(LESER)/*) $(MODELL) $(MODELLORT)/pa32_modell.h $(MODELLORT)/bdm_port.h Makefile
# Der Abgleich läuft auf dem ESP32-C3 mit 160 MHz
I = -DSIM_MHZ=160 -I../kern -I$(MODELLORT) -I$(LESER)

alles: $(ORT)/abgleich_test $(ORT)/abgleich_host

$(ORT):
	mkdir -p $@

$(ORT)/abgleich_test: abgleich_test.c $(KERN) | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ abgleich_test.c ../kern/abgleich_dienst.c $(MODELL)

$(ORT)/abgleich_test_san: abgleich_test.c $(KERN) | $(ORT)
	$(CC) $(W) -O1 $(SAN) $(I) -o $@ abgleich_test.c ../kern/abgleich_dienst.c $(MODELL)

$(ORT)/abgleich_host: abgleich_host.c $(KERN) | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ abgleich_host.c ../kern/abgleich_kern.c ../kern/abgleich_dienst.c $(MODELL)

.PHONY: alles
