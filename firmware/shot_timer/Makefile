# Software des Shot-Timers (OLED-Platine, MC9S08PA16A). Ziele: test (alles), host, s08, abbild, geraet, bilder, logo, schrift, sauber
R := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
BAU ?= $(R)/bau
# Steht im Kopf des Programms. Bei jeder Änderung, die auf den Chip soll, um eins erhöhen
VERSION := 7
INC := -I$(R)/gemeinsam -I$(R)/kern
KERN_C := $(R)/gemeinsam/st_protokoll.c $(R)/gemeinsam/st_crc.c $(sort $(wildcard $(R)/kern/*.c))
HAL_C := $(sort $(wildcard $(R)/hal/*.c))
SENDER_C := $(R)/gemeinsam/st_sender.c     # nur für den ESP und die Tests
KOPF := $(wildcard $(R)/gemeinsam/*.h $(R)/kern/*.h $(R)/hal/*.h)
CFLAGS := -std=gnu23 -O2 -g -Wall -Wextra -Werror
PRUEFER := -fsanitize=address,undefined -fno-sanitize-recover=undefined

test: host s08 geraet bilder logo

# ---------------------------------------------------------------- Rechner: clang mit ASan und UBSan
host: $(BAU)/kern_test $(BAU)/symbole_test
	$(BAU)/kern_test
	$(BAU)/symbole_test
$(BAU)/kern_test: $(KERN_C) $(KOPF) $(R)/test/kern_test.c
	@mkdir -p $(BAU)
	$(CC) $(CFLAGS) $(PRUEFER) $(INC) -o $@ $(KERN_C) $(R)/test/kern_test.c
$(BAU)/symbole_test: $(R)/gemeinsam/st_symbole.c $(R)/test/symbole_test.c $(KOPF) $(R)/../n/test/lernen_messung.h
	@mkdir -p $(BAU)
	$(CC) $(CFLAGS) $(PRUEFER) $(INC) -o $@ $(R)/gemeinsam/st_symbole.c $(R)/test/symbole_test.c
$(BAU)/kern.dylib: $(KERN_C) $(SENDER_C) $(KOPF) $(R)/test/kern_lib.c
	@mkdir -p $(BAU)
	$(CC) $(CFLAGS) -shared $(INC) -o $@ $(KERN_C) $(SENDER_C) $(R)/test/kern_lib.c

# ---------------------------------------------------------------- Chip: SDCC
SDCC := sdcc
# 110: Hinweis des Optimierers, kein Fehler
SDCC_FLAGS := -ms08 --std-c23 --opt-code-size --disable-warning 110 --Werror $(INC) -I$(R)/hal
# Die Prüfsumme rechnet der Chip in Assembler (st_crc_s08.s), st_crc.c ist die Fassung für Rechner und ESP
KERN_REL := $(patsubst %.c,$(BAU)/s08/%.rel,$(filter-out st_crc.c,$(notdir $(KERN_C)))) $(BAU)/s08/st_crc_s08.rel
CHIP_REL := $(KERN_REL) $(patsubst %.c,$(BAU)/s08/%.rel,$(notdir $(HAL_C))) $(BAU)/s08/st_start.rel $(BAU)/s08/st_leitung.rel
# Lader: alles in die Zero Page, sonst passt er nicht in seine 1902 Byte
LADER_REL := $(BAU)/lader/lader.rel $(BAU)/lader/st_antwort.rel $(BAU)/lader/lader_s.rel $(BAU)/s08/st_leitung.rel $(BAU)/s08/st_crc_s08.rel
vpath %.c $(R)/gemeinsam $(R)/kern $(R)/hal $(R)/lader

$(BAU)/s08/%.rel: %.c $(KOPF)
	@mkdir -p $(BAU)/s08
	$(SDCC) $(SDCC_FLAGS) -c $< -o $@
$(BAU)/s08/%.rel: $(R)/hal/%.s
	@mkdir -p $(BAU)/s08
	cd $(BAU)/s08 && sdas6808 -plosgffw $(notdir $@) $<
$(BAU)/lader/%.rel: %.c $(KOPF)
	@mkdir -p $(BAU)/lader
	$(SDCC) $(SDCC_FLAGS) --model-small -c $< -o $@
$(BAU)/lader/lader_s.rel: $(R)/lader/lader.s
	@mkdir -p $(BAU)/lader
	cd $(BAU)/lader && sdas6808 -plosgffw lader_s.rel $<

abbild: $(BAU)/shot_timer.bin
$(BAU)/shot_timer.bin: $(CHIP_REL) $(LADER_REL) $(R)/werkzeuge/abbild.py $(R)/Makefile
	python3 $(R)/werkzeuge/abbild.py $(BAU) $(VERSION) $(CHIP_REL) -- $(LADER_REL)

# Kern in ucsim (HCS08): dieselben Rechnungen wie auf dem Rechner, Ergebnis Byte für Byte gleich. Den Fehlersucher für das H-Register
# hat die Software der Hauptplatine schon
s08: $(BAU)/ucsim/lauf.ihx $(BAU)/lauf_host $(CHIP_REL) $(LADER_REL)
	python3 $(R)/../original/test/s08_h_register.py $(patsubst %.rel,%.asm,$(filter-out %/st_start.rel %/st_leitung.rel %/st_crc_s08.rel %/lader_s.rel,$(CHIP_REL) $(LADER_REL))) \
		$(wildcard $(R)/hal/*.s) $(R)/lader/lader.s
	$(BAU)/lauf_host > $(BAU)/ucsim/soll
	rm -f $(BAU)/ucsim/ist
	cd $(BAU)/ucsim && printf 'run\nquit\n' | ucsim_m68hc08 -t HCS08 -q -b -I "if=rom[0x7fff],out=ist" lauf.ihx > ucsim.txt
	python3 $(R)/test/s08_vergleich.py $(BAU)/ucsim/soll $(BAU)/ucsim/ist
$(BAU)/lauf_host: $(R)/test/s08_lauf.c $(KERN_C) $(KOPF)
	$(CC) $(CFLAGS) $(INC) -o $@ $(R)/test/s08_lauf.c $(KERN_C)
$(BAU)/ucsim/lauf.ihx: $(R)/test/s08_lauf.c $(KERN_REL) $(KOPF)
	@mkdir -p $(BAU)/ucsim
	$(SDCC) $(SDCC_FLAGS) --stack-loc 0x7f0 --code-loc 0x8000 -c $< -o $(BAU)/ucsim/s08_lauf.rel
	$(SDCC) $(SDCC_FLAGS) --data-loc 0x40 --xram-loc 0x100 --stack-loc 0x7f0 --code-loc 0x8000 --out-fmt-ihx $(BAU)/ucsim/s08_lauf.rel $(KERN_REL) -o $@

# Das fertige Abbild im Nachbau des Chips samt OLED
geraet: $(BAU)/shot_timer.bin $(BAU)/kern.dylib
	ST_BAU=$(BAU) python3 $(R)/test/geraet_test.py

bilder: $(BAU)/kern.dylib
	ST_BAU=$(BAU) python3 $(R)/test/bilder.py $(BAU)/anzeigen.png

# Startlogo, „Heizt“ und das Startbild des großen Displays sind dieselbe Tasse
logo:
	python3 $(R)/test/logo_test.py

schrift:
	python3 $(R)/werkzeuge/schrift.py $(R)/kern/st_schrift.c

sauber:
	rm -rf $(BAU)

.PHONY: test host s08 abbild geraet bilder logo schrift sauber
