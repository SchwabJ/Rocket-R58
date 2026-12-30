# Software für die Originalplatine (MC9S08PA32A). Ziele: test (alles), host und s08 (Kern), hal (HAL), lader, groesse (Kern), freigabe, sauber
R := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
FW := $(R)/..
BAU ?= $(R)/bau
KERN_C := $(sort $(wildcard $(R)/kern/*.c))
KERN_H := $(wildcard $(R)/kern/*.h) $(FW)/gemeinsam/rr_protokoll.h $(FW)/gemeinsam/rr_einst.h

# ---------------------------------------------------------------- Host: clang mit ASan und UBSan
CFLAGS := -std=gnu23 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined
HOST_INC := -I$(R)/kern -I$(R)/test -I$(FW)/gemeinsam -I$(FW)/regel/kern -I$(FW)/regel/test -I$(FW)/n/components/n_kern/include
# Fremde Quellen, unverändert: Zwei-Kessel-Modell, Vorlage des Protokolls, Erkenner des ESP
FREMD := $(FW)/regel/test/modell.c $(FW)/gemeinsam/rr_protokoll.c $(FW)/n/components/n_kern/src/n_platine.c $(FW)/n/components/n_kern/src/n_dgus.c

test: host s08 groesse hal lader

# Alles dreimal, weil die volle Heizleistung nicht gemessen ist (test/sim.h), dazu zufällige Abläufe
# Jeder Lauf ist ein eigenes Ziel: „make -j8 freigabe“ rechnet sie gleichzeitig
host: host_1 host_1.5 host_2 host_zufall host_uhr host_bezug host_leck
host_1 host_1.5 host_2: host_%: $(BAU)/or_test
	OR_LEISTUNG=$* $(BAU)/or_test
host_zufall: $(BAU)/zufall_test
	$(BAU)/zufall_test 200 1
host_uhr: $(BAU)/uhr_test
	$(BAU)/uhr_test
host_bezug: $(BAU)/bezug_test
	$(BAU)/bezug_test
host_leck: $(BAU)/leck_test
	$(BAU)/leck_test

$(BAU)/or_test: $(KERN_C) $(KERN_H) $(R)/test/or_test.c $(R)/test/anz_test.c $(R)/test/service_test.c $(R)/test/sicher_test.c $(R)/test/roh_test.c $(R)/test/sim.c $(R)/test/sim.h $(FREMD)
	@mkdir -p $(BAU)
	$(CC) $(CFLAGS) -DOR_PRUEFSTAND $(HOST_INC) -Wno-sign-compare -o $@ $(KERN_C) $(R)/test/or_test.c $(R)/test/sim.c $(FREMD) -lm

$(BAU)/zufall_test: $(BAU)/or_test $(R)/test/zufall_test.c
	$(CC) $(filter-out -fsanitize% -fno-sanitize%,$(CFLAGS)) -DOR_PRUEFSTAND $(HOST_INC) -Wno-sign-compare -Wno-unused-function -o $@ $(KERN_C) $(R)/test/zufall_test.c $(R)/test/sim.c $(FREMD) -lm

# Bezug und Milch zugleich, am Modell der echten Maschine (Messung vom)
$(BAU)/bezug_test: $(BAU)/or_test $(R)/test/bezug_test.c $(R)/test/bezug_messung.h
	$(CC) $(CFLAGS) -DOR_PRUEFSTAND $(HOST_INC) -Wno-sign-compare -o $@ $(KERN_C) $(R)/test/bezug_test.c $(R)/test/sim.c $(FREMD) -lm

# Lecksensor und Tanksonde
$(BAU)/leck_test: $(BAU)/or_test $(R)/test/leck_test.c
	$(CC) $(CFLAGS) -DOR_PRUEFSTAND $(HOST_INC) -Wno-sign-compare -o $@ $(KERN_C) $(R)/test/leck_test.c $(R)/test/sim.c $(FREMD) -lm

# Der Ablauf der Uhr (or_uhr.c) für sich, gegen einen Baustein im Test
$(BAU)/uhr_test: $(R)/kern/or_uhr.c $(KERN_H) $(R)/test/uhr_test.c
	@mkdir -p $(BAU)
	$(CC) $(CFLAGS) $(HOST_INC) -o $@ $(R)/kern/or_uhr.c $(R)/test/uhr_test.c

# ---------------------------------------------------------------- S08: SDCC, Lauf in ucsim (HCS08)
SDCC := sdcc
UCSIM := ucsim_m68hc08
# 126: „unerreichbar“ entsteht nur aus dem Prüfstandsschalter OR_WACHT(n) = 1; 110: Hinweis des Optimierers, kein Fehler
SDCC_FLAGS := -ms08 --std-c23 --opt-code-size --disable-warning 126 --disable-warning 110 -I$(R)/kern -I$(FW)/gemeinsam
# RAM 0x0040..0x103F: Zero Page für DSEG, darüber die übrigen Daten, Stapel von oben. Flash 0x8000..0xFFFF.
SDCC_LINK := --data-loc 0x40 --xram-loc 0x100 --stack-loc 0x103f --code-loc 0x8060 --out-fmt-ihx
KERN_REL := $(patsubst $(R)/kern/%.c,$(BAU)/s08/%.rel,$(KERN_C))

$(BAU)/s08/%.rel: $(R)/kern/%.c $(KERN_H)
	@mkdir -p $(BAU)/s08
	$(SDCC) $(SDCC_FLAGS) --Werror -c $< -o $@

$(BAU)/s08/s08_nachlauf.rel: $(R)/test/s08_nachlauf.c $(KERN_H)
	@mkdir -p $(BAU)/s08
	$(SDCC) $(SDCC_FLAGS) $(SDCC_LINK) -c $< -o $@   # Stapelzeiger: SDCC setzt ihn beim Übersetzen von main(), nicht beim Binden

$(BAU)/s08/nachlauf.ihx: $(BAU)/s08/s08_nachlauf.rel $(KERN_REL)
	$(SDCC) $(SDCC_FLAGS) $(SDCC_LINK) $^ -o $@

# Vier Spuren: Ablauf an der Maschine, Zufall, ein stehender Fühler und beide Heizungen zugleich mit Kontrollpulsen. Je Spur schreibt der Host Eingaben und Soll, der S08 rechnet nach.
SPUREN := ablauf zufall steht beide
LAUF_ablauf := 0 6000
LAUF_zufall := 1 40000
LAUF_steht := 2 82000
LAUF_beide := 3 350000
s08: $(SPUREN:%=s08_zeit_%)
$(SPUREN:%=s08_zeit_%): s08_zeit_%: $(BAU)/s08/%.stapel
	python3 $(R)/test/s08_zeit.py $(BAU)/s08/nachlauf.ihx $(BAU)/s08/$*.ein

$(SPUREN:%=$(BAU)/s08/%.stapel): $(BAU)/s08/%.stapel: $(BAU)/s08/nachlauf.ihx $(BAU)/or_test $(R)/test/s08_vergleich.py
	rm -f $@ $@.neu
	$(BAU)/or_test $(BAU)/s08/$* $(LAUF_$*)
	cd $(BAU)/s08 && printf 'run\nquit\n' | $(UCSIM) -t HCS08 -q -b -I "if=rom[0x7fff],in=$*.ein,out=$*.ist" nachlauf.ihx > $*.ucsim.txt
	python3 $(R)/test/s08_vergleich.py $(BAU)/s08/$*.soll $(BAU)/s08/$*.ist $@.neu
	mv $@.neu $@

# Der größte Stapel aus allen vier Spuren
$(BAU)/s08/stapel.txt: $(SPUREN:%=$(BAU)/s08/%.stapel)
	sort -n $^ | tail -1 > $@

# Größe des Kerns samt Protokoll und SDCC-Bibliothek; bricht ab, wenn Flash, RAM oder Zero Page nicht reichen
groesse: $(BAU)/s08/stapel.txt uebergabe
	python3 $(R)/test/s08_groesse.py $(BAU)/s08/nachlauf.map $(BAU)/s08/s08_nachlauf.sym $<

sauber:
	rm -rf $(BAU)

.PHONY: test host s08 hal lader groesse uebergabe freigabe dateien sauber IMMER

# ---------------------------------------------------------------- HAL (O6). Beschreibung: LIESMICH.md, „HAL“
# hal       Prüfbau und alle Tests. Hinterlässt kein aufspielbares Abbild: Resetvektor leer, eigenes Textformat (.pruef)
# lader     Lader übersetzen und prüfen (lader/LIESMICH.md)
# freigabe  bau/freigabe/rocket_voll.s19 (Tisch, CNP), rocket_app.bin (Update, CN4) und rocket.json. Nur, wenn alle Prüfungen grün sind
#           und keine Messung in hal/pins.def fehlt. Der Chip wird vor dem ersten Schreiben ganz gelöscht.
HAL := $(R)/hal
HB := $(BAU)/hal
HAL_C := $(sort $(wildcard $(HAL)/*.c))
HAL_S := $(sort $(wildcard $(HAL)/*.s))
HAL_H := $(wildcard $(HAL)/*.h) $(HB)/stand
# Der Kern wird für die HAL noch einmal übersetzt: Je Modul gibt es einen eigenen Bereich für Code (CS_) und Konstanten (KS_), damit
# abbild.py die Module im Flash einzeln legen kann. Sonst ist nichts anders als im Nachlauf.
BEREICH = --codeseg CS_$* --constseg KS_$*
HAL_KERN := $(patsubst $(R)/kern/%.c,$(HB)/%.rel,$(KERN_C))
HAL_REL := $(patsubst $(HAL)/%.c,$(HB)/%.rel,$(HAL_C)) $(patsubst $(HAL)/%.s,$(HB)/%.rel,$(HAL_S))
# Der Lader wird für sich gebunden. Die Läufe der HAL bekommen den Ersatz-Lader (Version 0, sofort weiter), die Freigabe nur den echten.
LADER := $(HB)/lader.rel
ERSATZ := $(HB)/ersatzlader.rel

$(HB)/stand: $(HAL)/pins.def $(HAL)/pins.py $(HAL)/hal_reg.h $(HAL)/hal_konst.h $(HAL_S) $(R)/../../docs/originalplatine/pins.md
	python3 $(HAL)/pins.py kopf $(HB)
	@touch $@

$(HB)/%.rel: $(HAL)/%.c $(HAL_H) $(KERN_H)
	@mkdir -p $(HB)
	$(SDCC) $(SDCC_FLAGS) $(BEREICH) -I$(HAL) -I$(HB) --Werror -c $< -o $@

$(HB)/%.rel: $(R)/kern/%.c $(KERN_H)
	@mkdir -p $(HB)
	$(SDCC) $(SDCC_FLAGS) $(BEREICH) --Werror -c $< -o $@

$(HB)/%.rel: $(HAL)/%.s $(HAL_H)
	@mkdir -p $(HB)
	cd $(HB) && sdas6808 -plosgffw $*.rel $<

$(ERSATZ): $(R)/test/hal/ersatzlader.s $(HAL_H)
	@mkdir -p $(HB)
	cd $(HB) && sdas6808 -plosgffw $(notdir $@) $<

$(LADER): $(R)/lader/lader.s $(wildcard $(R)/lader/*.inc) $(HAL_H)
	@mkdir -p $(HB)
	cd $(HB) && sdas6808 -I$(R)/lader -plosgffw $(notdir $@) $<

lader: $(LADER) $(HB)/pruefbau.pruef
	OR_HB=$(HB) OR_SDCC="$(SDCC_FLAGS)" OR_KERN="$(HAL_KERN)" python3 $(R)/test/hal/pruefen_lader.py

# Immer neu binden (0,1 s): make vergleicht nur ganze Sekunden, sonst könnte ein anderer Aufbau geprüft als ausgeliefert werden
$(HB)/pruefbau.pruef: $(HAL_REL) $(HAL_KERN) $(ERSATZ) $(LADER) $(HAL)/abbild.py IMMER
	python3 $(HAL)/abbild.py pruefbau $@ --lader $(ERSATZ) $(HAL_REL) $(HAL_KERN)

# Übergabezellen der Rechenroutinen (kern/or_rechnen.c), an allem Code von SDCC aus Kern und HAL
uebergabe: $(HB)/pruefbau.pruef
	python3 $(R)/test/s08_uebergabe.py $(HAL_C:$(HAL)/%.c=$(HB)/%.asm) $(KERN_C:$(R)/kern/%.c=$(HB)/%.asm)

hal: $(HB)/pruefbau.pruef uebergabe
	python3 $(R)/test/s08_h_register.py $(HAL_C:$(HAL)/%.c=$(HB)/%.asm) $(KERN_C:$(R)/kern/%.c=$(HB)/%.asm) $(HAL_S) $(R)/lader/lader.s
	OR_HB=$(HB) OR_SDCC="$(SDCC_FLAGS)" OR_KERN="$(HAL_KERN)" python3 $(R)/test/hal/pruefen.py

# Unsere Software im Chip-Nachbau von werkzeuge/s08, damit der Probelauf mit Rockets Programm belastbar ist
probelauf: $(HB)/pruefbau.pruef
	OR_HB=$(HB) OR_SDCC="$(SDCC_FLAGS)" OR_KERN="$(HAL_KERN)" python3 $(R)/test/hal/probelauf_eigen.py

# Ein altes Abbild verschwindet zuerst: Bricht ein Schritt ab, liegt keines da
freigabe:
	rm -rf $(BAU)/freigabe
	rm -rf $(BAU)/vorlaeufig
	python3 $(HAL)/pins.py freigabe
	$(MAKE) -f $(R)/Makefile test
	$(MAKE) -f $(R)/Makefile GEPRUEFT=ja dateien
	# Noch einmal von null in einem anderen Ordner: Beide Dateien hängen nur am Quelltext, nicht an Pfad oder Uhrzeit
	rm -rf $(BAU)/zweitbau
	$(MAKE) -f $(R)/Makefile BAU=$(BAU)/zweitbau GEPRUEFT=ja dateien > /dev/null
	for n in rocket_voll.s19 rocket_app.bin rocket.json; do cmp $(BAU)/vorlaeufig/$$n $(BAU)/zweitbau/vorlaeufig/$$n || exit 1; done
	# Erst jetzt bekommen sie ihren Namen. Bricht vorher etwas ab, gibt es keinen Ordner freigabe
	mv $(BAU)/vorlaeufig $(BAU)/freigabe
	rm -rf $(BAU)/zweitbau
	@echo "Fertig: $(BAU)/freigabe"

# Nur für freigabe: bindet und liest die Dateien zurück. Allein aufgerufen gäbe es Aufspielbares ohne Prüfung, deshalb die Sperre.
dateien: $(HAL_REL) $(HAL_KERN) $(LADER)
	@test "$(GEPRUEFT)" = ja || { echo "Aufspielbare Dateien baut nur „make freigabe“"; exit 1; }
	rm -rf $(BAU)/vorlaeufig
	mkdir -p $(BAU)/vorlaeufig
	python3 $(HAL)/abbild.py freigabe $(BAU)/vorlaeufig --lader $(LADER) $(HAL_REL) $(HAL_KERN)
	OR_HB=$(HB) python3 $(R)/test/hal/freigabe_start.py $(BAU)/vorlaeufig
