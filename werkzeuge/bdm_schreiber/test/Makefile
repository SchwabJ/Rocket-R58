# Host-Test des Schreibers. Aufruf über pruefen.sh.
ORT ?= build
CC = clang
LESER = ../../bdm_leser/kern
W = -std=c11 -Wall -Wextra -Wconversion -Wshadow -Wpedantic -Werror -Wno-unused-command-line-argument -Wno-variadic-macro-arguments-omitted
SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all
KERN = ../kern/schreiber_kern.c ../kern/schreiber_kern.h ../kern/schreiber_dienst.c ../kern/schreiber_dienst.h \
       $(LESER)/bdm_kern.c $(LESER)/bdm_kern.h
MODELL = pa32_modell.c pa32_modell.h bdm_port.h
I = -I. -I../kern -I$(LESER)

alles: $(ORT)/schreiber_test $(ORT)/schreiber_test_san

$(ORT):
	mkdir -p $@

$(ORT)/schreiber_test: schreiber_test.c $(KERN) $(MODELL) Makefile | $(ORT)
	$(CC) $(W) -O2 -flto $(I) -o $@ schreiber_test.c ../kern/schreiber_dienst.c pa32_modell.c

$(ORT)/schreiber_test_san: schreiber_test.c $(KERN) $(MODELL) Makefile | $(ORT)
	$(CC) $(W) -O1 $(SAN) $(I) -o $@ schreiber_test.c ../kern/schreiber_dienst.c pa32_modell.c

.PHONY: alles
