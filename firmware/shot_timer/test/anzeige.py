"""Zugriff auf den Kern (bau/kern.dylib) aus Python"""
import ctypes
import os

HIER = os.path.dirname(os.path.abspath(__file__))
BAU = os.environ.get('ST_BAU', os.path.join(HIER, '..', 'bau'))
BREITE, SEITEN, ERSTE_SPALTE = 80, 8, 24
DUNKEL, HEIZT, BEREIT, BEZUG, SPUELT, ENTKALKT, SERVICE, FEHLER, VORBRUEHEN = range(9)
A_AUS, A_LOGO, A_ZUSTAND, A_BEREIT, A_BEZUG, A_ENDE, A_FEHLER, A_KEINE, A_VORWAERMEN = range(9)
W_HEIZT, W_FUELLT, W_PUMPE, W_SPUELT, W_ENTKALKT, W_SERVICE, W_FEHLER, W_UPDATE, W_KEINE, W_DATEN, W_VORBRUEHEN, W_VORWAERMEN = range(12)
PUMPE, FUELLT, KAFFEE, DAMPF = 1, 2, 4, 8
ITALIANO, ENGLISH, DEUTSCH, FRANCAIS, SVENSKA = SPRACHEN = range(5)
REST, OHNE_REST = 0x8000, 0x7FFF   # in der Dauer bei HEIZT: Vorwärmen mit Restzeit in s, und ohne
GEWICHT = 61                   # ST_GEWICHT: im Bezug in der Haltezeit, ab hier ganze Gramm
EINBAU = 1                     # ST_EINBAU: Drehung, solange noch kein Rahmen da war


class Bild(ctypes.Structure):
    _fields_ = [('art', ctypes.c_uint8), ('wort', ctypes.c_uint8), ('sprache', ctypes.c_uint8), ('laeuft', ctypes.c_uint8), ('sekunden', ctypes.c_uint16), ('drehung', ctypes.c_uint8),
                ('dx', ctypes.c_int8), ('dy', ctypes.c_int8), ('gewicht', ctypes.c_uint8)]


class Rahmen(ctypes.Structure):
    _fields_ = [('lage', ctypes.c_uint8), ('dauer_ds', ctypes.c_uint16), ('laeuft', ctypes.c_uint8), ('helligkeit', ctypes.c_uint8),
                ('drehung', ctypes.c_uint8), ('sh1106', ctypes.c_uint8), ('mitte_x', ctypes.c_int8), ('mitte_y', ctypes.c_int8),
                ('halten_s', ctypes.c_uint8)]


class Sender(ctypes.Structure):
    _fields_ = [('datei', ctypes.c_char_p), ('laenge', ctypes.c_uint16), ('ergebnis', ctypes.c_uint8), ('phase', ctypes.c_uint8), ('sektor', ctypes.c_uint8),
                ('versuche', ctypes.c_uint8), ('runden', ctypes.c_uint8), ('wartet', ctypes.c_bool), ('ab', ctypes.c_uint32), ('hoert_ab', ctypes.c_uint32),
                ('schluss', ctypes.c_uint32), ('fenster', ctypes.c_uint8 * 10), ('fortschritt', ctypes.c_uint8), ('von', ctypes.c_uint8),
                ('pruefsumme', ctypes.c_uint16), ('version', ctypes.c_uint16)]


class Blind(ctypes.Structure):
    _fields_ = [('datei', ctypes.c_char_p), ('laenge', ctypes.c_uint16), ('n', ctypes.c_uint16), ('stelle', ctypes.c_uint16), ('phase', ctypes.c_uint8),
                ('sektor', ctypes.c_uint8), ('mal', ctypes.c_uint8), ('runde', ctypes.c_uint8), ('runden', ctypes.c_uint8), ('laeuft', ctypes.c_bool),
                ('fortschritt', ctypes.c_uint8), ('ab', ctypes.c_uint32), ('letztes', ctypes.c_uint32), ('wiederholt', ctypes.c_uint16),
                ('erneut', ctypes.c_uint8), ('rahmen', ctypes.c_uint8 * 517)]


S_LAEUFT, S_FERTIG, S_SCHON_DA, S_DATEI, S_STUMM, S_FLASH, S_STARTET_NICHT = range(7)
KERN = _lib = ctypes.CDLL(os.path.join(BAU, 'kern.dylib'))
_lib.st_kodieren_sprache.restype = _lib.st_kodieren.restype = _lib.st_datei_gut.restype = _lib.st_sender_start.restype = ctypes.c_bool
_lib.st_sender_takt.restype = _lib.st_crc.restype = ctypes.c_uint16
_lib.st_datei_gut.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
_lib.st_crc.argtypes = [ctypes.c_char_p, ctypes.c_uint16]
_lib.st_sender_start.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32, ctypes.c_uint32]
_lib.st_sender_frage.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
_lib.st_sender_takt.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p]
_lib.st_blind_start.restype, _lib.st_blind_byte.restype = ctypes.c_bool, ctypes.c_int16
_lib.st_blind_start.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32, ctypes.c_uint8, ctypes.c_uint32]
_lib.st_blind_byte.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
_lib.st_sender_byte.argtypes = [ctypes.c_void_p, ctypes.c_uint8, ctypes.c_uint32]


def zeichne(art, wort=0, laeuft=0, sekunden=0, drehung=0, dx=0, dy=0, sprache=DEUTSCH, gramm=None):
    """640 Byte, wie sie der Chip ins Fenster malt"""
    f = (ctypes.c_uint8 * (BREITE * SEITEN))()
    _lib.st_zeichne(ctypes.byref(Bild(art, wort, sprache, laeuft, sekunden, drehung, dx, dy, 0 if gramm is None else GEWICHT + gramm)), f)
    return bytes(f)


def rahmen(lage, dauer_ds=0, laeuft=0, helligkeit=80, drehung=0, sh1106=0, mitte_x=0, mitte_y=0, halten_s=20):
    z = (ctypes.c_uint8 * 12)()
    if not _lib.st_kodieren(ctypes.byref(Rahmen(lage, dauer_ds, laeuft, helligkeit, drehung, sh1106, mitte_x, mitte_y, halten_s)), z):
        raise ValueError('Wert außerhalb des Bereichs')
    return bytes(z)


def sprache(nr):
    """Rahmen mit der Sprache der Wörter"""
    z = (ctypes.c_uint8 * 12)()
    if not _lib.st_kodieren_sprache(ctypes.c_uint8(nr), z):
        raise ValueError('Sprache')
    return bytes(z)


def glas(fenster):
    """Fenster -> ganzes Glas, 8 Seiten zu 128 Spalten"""
    return b''.join(bytes(ERSTE_SPALTE) + fenster[s * BREITE:(s + 1) * BREITE] + bytes(128 - ERSTE_SPALTE - BREITE) for s in range(SEITEN))
