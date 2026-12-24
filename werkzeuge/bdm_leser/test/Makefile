# Host-Test des Lesers. Aufruf über pruefen.sh.
ORT ?= build
CC = clang
W = -std=c11 -Wall -Wextra -Wconversion -Wshadow -Wpedantic -Werror -Wno-unused-command-line-argument
SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all
KERN = ../kern/bdm_kern.c ../kern/bdm_kern.h ../kern/bdm_dienst.c ../kern/bdm_dienst.h
MODELL = s08_modell.c s08_modell.h bdm_port.h

alles: $(ORT)/bdm_test $(ORT)/bdm_test_san $(ORT)/bdm_test_c3 $(ORT)/leser_host

$(ORT):
	mkdir -p $@

$(ORT)/bdm_test: bdm_test.c $(KERN) $(MODELL) Makefile | $(ORT)
	$(CC) $(W) -O2 -I. -I../kern -o $@ bdm_test.c ../kern/bdm_dienst.c s08_modell.c -lm

$(ORT)/bdm_test_san: bdm_test.c $(KERN) $(MODELL) Makefile | $(ORT)
	$(CC) $(W) -O1 $(SAN) -I. -I../kern -o $@ bdm_test.c ../kern/bdm_dienst.c s08_modell.c -lm

# Derselbe Test mit 160 MHz, so schnell läuft der ESP32-C3
$(ORT)/bdm_test_c3: bdm_test.c $(KERN) $(MODELL) Makefile | $(ORT)
	$(CC) $(W) -O1 $(SAN) -DSIM_MHZ=160 -I. -I../kern -o $@ bdm_test.c ../kern/bdm_dienst.c s08_modell.c -lm

$(ORT)/leser_host: leser_host.c $(KERN) $(MODELL) Makefile | $(ORT)
	$(CC) $(W) -O2 -I. -I../kern -o $@ leser_host.c ../kern/bdm_kern.c ../kern/bdm_dienst.c s08_modell.c -lm

.PHONY: alles
