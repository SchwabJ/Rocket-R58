"""Abbild eines Programms für den MC9S08PA32 im Speicher, dazu ein Lader für .bin und .s19.

Speicherkarte: Flash 0x8000-0xFFFF, EEPROM 0x3100-0x31FF (MC9S08PA60RM Abb. 4-1 S. 62).
"""
import hashlib
import os
import re

FLASH = (0x8000, 0x10000)
EEPROM = (0x3100, 0x3200)
FLASH_LEN = FLASH[1] - FLASH[0]
EEPROM_LEN = EEPROM[1] - EEPROM[0]
S19_ENDUNGEN = ('.s19', '.s28', '.s37', '.srec', '.mot', '.sx')


class LadeFehler(Exception):
    """Die Datei ist kein brauchbares Abbild."""


class Abbild:
    def __init__(self):
        self.daten = bytearray(65536)
        self.belegt = bytearray(65536)
        self.quellen = []       # (Dateiname, von, bis, SHA-256)
        self.hinweise = []

    def lies(self, adr):
        return self.daten[adr] if 0 <= adr < 65536 and self.belegt[adr] else None

    def wort(self, adr):
        if adr + 1 > 0xFFFF or not (self.belegt[adr] and self.belegt[adr + 1]):
            return None
        return self.daten[adr] << 8 | self.daten[adr + 1]

    def bereich(self, von, bis):
        return bytes(self.daten[von:bis])

    def anzahl(self, von, bis):
        return sum(self.belegt[von:bis])

    @property
    def hat_eeprom(self):
        return self.anzahl(*EEPROM) == EEPROM_LEN

    def setze(self, adr, daten, quelle):
        """Legt Daten ab. Liegt dort schon etwas anderes, ist die Datei widersprüchlich."""
        if adr < 0 or adr + len(daten) > 65536:
            raise LadeFehler('%s: reicht über 0xFFFF hinaus.' % quelle)
        ab = [adr + i for i, b in enumerate(daten) if self.belegt[adr + i] and self.daten[adr + i] != b]
        if ab:
            raise LadeFehler('%s: %d Byte liegen doppelt vor und sind verschieden, zuerst bei 0x%04X.' % (quelle, len(ab), ab[0]))
        self.daten[adr:adr + len(daten)] = daten
        self.belegt[adr:adr + len(daten)] = b'\x01' * len(daten)


def lies_s19(text, name='S19'):
    """S-Record-Datei -> Liste (Adresse, Bytes). Prüft Aufbau, Länge und Prüfsumme jeder Zeile."""
    bloecke, saetze, ende, gemeldet = [], 0, False, None
    for nr, z in enumerate(text.splitlines(), 1):
        z = z.strip()
        if not z:
            continue
        wo = '%s, Zeile %d' % (name, nr)
        if not re.match(r'^S[0-9]([0-9A-Fa-f]{2})+$', z):
            raise LadeFehler('%s: keine gültige S-Record-Zeile (abgeschnitten oder beschädigt).' % wo)
        art = z[1]
        roh = bytes.fromhex(z[2:])
        if roh[0] != len(roh) - 1:
            raise LadeFehler('%s: Länge passt nicht, angegeben %d, vorhanden %d Byte (abgeschnitten).'
                               % (wo, roh[0], len(roh) - 1))
        if (sum(roh[:-1]) ^ 0xFF) & 0xFF != roh[-1]:
            raise LadeFehler('%s: Prüfsumme falsch, steht 0x%02X, richtig 0x%02X.'
                               % (wo, roh[-1], (sum(roh[:-1]) ^ 0xFF) & 0xFF))
        if art in '123':
            n = int(art) + 1
            bloecke.append((int.from_bytes(roh[1:1 + n], 'big'), roh[1 + n:-1]))
            saetze += 1
        elif art in '56':
            gemeldet = int.from_bytes(roh[1:-1], 'big')
        elif art in '789':
            ende = True
    if gemeldet is not None and gemeldet != saetze:
        raise LadeFehler('%s: %d Datenzeilen, laut Zählsatz sind es %d (Zeilen fehlen).' % (name, saetze, gemeldet))
    if not bloecke:
        raise LadeFehler('%s: enthält keine Daten.' % name)
    if not ende:
        raise LadeFehler('%s: Der Schlusssatz S7/S8/S9 fehlt, die Datei ist abgeschnitten.' % name)
    return bloecke


def _bin_basis(name, laenge, basis):
    if basis is not None:
        return basis
    if laenge == FLASH_LEN:
        return FLASH[0]
    if laenge == EEPROM_LEN:
        return EEPROM[0]
    if laenge == 65536:
        return 0
    raise LadeFehler('%s: %d Byte passen weder zum Flash (32768) noch zum EEPROM (256). Die Datei ist '
                       'abgeschnitten oder gehört nicht dazu.'
                       % (name, laenge))


def _lade_datei(ab, pfad, basis=None):
    name = os.path.basename(pfad)
    with open(pfad, 'rb') as d:
        roh = d.read()
    summe = hashlib.sha256(roh).hexdigest()
    if name.lower().endswith(S19_ENDUNGEN):
        bloecke = lies_s19(roh.decode('ascii', 'replace'), name)
        for a, b in bloecke:
            ab.setze(a, b, name)
        ab.quellen.append((name, min(a for a, _ in bloecke), max(a + len(b) for a, b in bloecke), summe))
    else:
        if not roh:
            raise LadeFehler('%s: Datei ist leer (0 Byte).' % name)
        a = _bin_basis(name, len(roh), basis)
        ab.setze(a, roh, name)
        ab.quellen.append((name, a, a + len(roh), summe))
    return summe


def lade(pfad, basis=None):
    ab = Abbild()
    if not os.path.isfile(pfad):
        raise LadeFehler('%s gibt es nicht.' % pfad)
    _lade_datei(ab, pfad, basis)
    return ab
