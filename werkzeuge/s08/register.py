"""Register, Vektoren und Pins des MC9S08PA32.

Adressen und Namen: MC9S08PA60RM Rev. 3, Tab. 4-3 (S. 65-66), 4-4 (S. 67-73) und 4-5 (S. 74), jede
Adresse einzeln gegen die maschinell ausgelesene Liste tests/daten/register_rm.tsv geprüft.
Vektoren: Tab. 5-1 S. 122-123. Pins: docs/originalplatine/pins.md (RM Tab. 2-1 S. 50-51).
"""
import os
import re

PORTS = 'ABCDEFGH'


def _register():
    r = {}

    def reihe(adr, modul, namen):
        for n in namen.split():
            if n != '-':
                r[adr] = modul + '_' + n
            adr += 1

    for i, p in enumerate(PORTS):
        r[i] = 'PORT_PT%sD' % p
        r[0x30B0 + i] = 'PORT_PT%sOE' % p
        r[0x30B8 + i] = 'PORT_PT%sIE' % p
        r[0x30F0 + i] = 'PORT_PT%sPE' % p
    reihe(0x0010, 'ADC', 'SC1 SC2 SC3 SC4 RH RL CVH CVL')
    reihe(0x0018, 'MTIM0', 'SC CLK CNT MOD')
    reihe(0x001C, 'MTIM1', 'SC CLK CNT MOD')
    ftm = 'SC CNTH CNTL MODH MODL C0SC C0VH C0VL C1SC C1VH C1VL'
    reihe(0x0020, 'FTM0', ftm)
    reihe(0x002C, 'ACMP', 'CS C0 C1 C2')
    reihe(0x0030, 'FTM1', ftm)
    reihe(0x003B, 'IRQ', 'SC')
    reihe(0x003C, 'KBI0', 'SC')
    reihe(0x003D, 'KBI1', 'SC')
    reihe(0x003E, 'IPC', 'SC IPMPS')
    reihe(0x3000, 'SYS', 'SRS SBDFR SDIDH SDIDL SOPT1 SOPT2 SOPT3 SOPT4')
    reihe(0x300C, 'SCG', 'C1 C2 C3 C4')
    reihe(0x3010, 'DBG', 'CAH CAL CBH CBL CCH CCL FH FL CAX CBX CCX FX C T S CNT')
    reihe(0x3020, 'NVM', 'FCLKDIV FSEC FCCOBIX - FCNFG FERCNFG FSTAT FERSTAT FPROT EEPROT FCCOBHI FCCOBLO FOPT')
    reihe(0x3030, 'WDOG', 'CS1 CS2 CNTH CNTL TOVALH TOVALL WINH WINL')
    reihe(0x3038, 'ICS', 'C1 C2 C3 C4 S - OSCSC')
    reihe(0x3040, 'PMC', 'SPMSC1 SPMSC2')
    reihe(0x304A, 'SYS', 'ILLAH ILLAL')
    reihe(0x3050, 'IPC', ' '.join('ILRS%d' % i for i in range(10)))
    reihe(0x3060, 'CRC', 'D0 D1 D2 D3 P0 P1 P2 P3 CTRL')
    reihe(0x306A, 'RTC', 'SC1 SC2 MODH MODL CNTH CNTL')
    reihe(0x3070, 'I2C', 'A1 F C1 S D C2 FLT RA SMB A2 SLTH SLTL')
    reihe(0x307C, 'KBI0', 'PE ES')
    reihe(0x307E, 'KBI1', 'PE ES')
    for n in range(3):
        reihe(0x3080 + 8 * n, 'SCI%d' % n, 'BDH BDL C1 C2 S1 S2 C3 D')
    reihe(0x3098, 'SPI0', 'C1 C2 BR S - D - M')
    reihe(0x30A0, 'SPI1', 'C1 C2 BR S DH DL MH ML C3 CI')
    reihe(0x30AC, 'ADC', 'APCTL1 APCTL2')
    reihe(0x30AF, 'PORT', 'HDRVE')
    reihe(0x30C0, 'FTM2', 'SC CNTH CNTL MODH MODL ' + ' '.join('C%dSC C%dVH C%dVL' % (i, i, i) for i in range(6))
          + ' CNTINH CNTINL STATUS MODE SYNC OUTINIT OUTMASK COMBINE0 COMBINE1 COMBINE2 COMBINE3 DEATIME EXTTRIG'
          ' POL FMS FILTER0 FILTER1 FLTFILTER FLTCTRL')
    reihe(0x30EC, 'PORT', 'IOFLT0 IOFLT1 IOFLT2 FCLKDIV')
    reihe(0x30F8, 'SYS', 'UUID1 UUID2 UUID3 UUID4 UUID5 UUID6 UUID7 UUID8')
    return r


REGISTER = _register()
NAME_ADR = {n: a for a, n in REGISTER.items()}

# Reservierte Flash-Adressen, Tab. 4-5 S. 74
NV = {0xFF6E: 'NV_FTRIM', 0xFF6F: 'NV_ICSTRM', 0xFF7C: 'NV_FPROT', 0xFF7D: 'NV_EEPROT',
      0xFF7E: 'NV_FOPT', 0xFF7F: 'NV_FSEC'}
NV.update({0xFF70 + i: 'NV_BACKKEY%d' % i for i in range(8)})

# Tab. 5-1, von 0xFFB0 aufwärts
VEKTOREN = dict(zip(range(0xFFB0, 0x10000, 2), (
    'NVM', 'KBI1', 'KBI0', 'frei', 'RTC', 'I2C', 'SPI1', 'SPI0', 'SCI2_Senden', 'SCI2_Empfang', 'SCI2_Fehler',
    'SCI1_Senden', 'SCI1_Empfang', 'SCI1_Fehler', 'SCI0_Senden', 'SCI0_Empfang', 'SCI0_Fehler', 'ADC', 'ACMP',
    'MTIM1', 'MTIM0', 'FTM0_Ueberlauf', 'FTM0_Kanal1', 'FTM0_Kanal0', 'FTM1_Ueberlauf', 'FTM1_Kanal1',
    'FTM1_Kanal0', 'FTM2_Ueberlauf', 'FTM2_Kanal5', 'FTM2_Kanal4', 'FTM2_Kanal3', 'FTM2_Kanal2', 'FTM2_Kanal1',
    'FTM2_Kanal0', 'FTM2_Fehler', 'ICS_Lock', 'LVW', 'IRQ_WDOG', 'SWI', 'Reset')))

# Bits der Register, die der Bericht erklärt (Bit 7 zuerst)
BITS = {
    'SYS_SOPT1': 'SCI0PS SPI0PS IICPS FTM2PS BKGDPE RSTPE FWAKE STOPE',            # S. 145
    'WDOG_CS1': 'EN INT UPDATE TST1 TST0 DBG WAIT STOP',                          # S. 591-592
    'WDOG_CS2': 'WIN FLG - PRES - - CLK1 CLK0',                                   # S. 593
    'I2C_C1': 'IICEN IICIE MST TX TXAK RSTA WUEN -',                              # Tab. 4-4 S. 69
    'NVM_FSTAT': 'CCIF - ACCERR FPVIOL MGBUSY - MGSTAT1 MGSTAT0',                 # S. 110-111
    'PMC_SPMSC1': 'LVWF LVWACK LVWIE LVDRE LVDSE LVDE BGBDS BGBE',                # Tab. 4-4 S. 68
}
for _n in range(3):
    BITS['SCI%d_C1' % _n] = 'LOOPS SCISWAI RSRC M WAKE ILT PE PT'                 # S. 417
    BITS['SCI%d_C2' % _n] = 'TIE TCIE RIE ILIE TE RE RWU SBK'                     # Tab. 4-4 S. 70
for _n in range(2):
    BITS['MTIM%d_SC' % _n] = 'TOF TOIE TRST TSTP - - - -'                         # S. 396
for _n in range(3):
    BITS['FTM%d_SC' % _n] = 'TOF TOIE CPWMS CLKS1 CLKS0 PS2 PS1 PS0'              # S. 305-306


def name(adr):
    return REGISTER.get(adr) or NV.get(adr)


def bitnamen(reg, wert):
    namen = BITS.get(reg, '').split()
    return [n for i, n in enumerate(namen) if n != '-' and wert >> (7 - i) & 1]


# --- Pins -----------------------------------------------------------------------------------------

# Peripherie je Portbit (RM Tab. 2-1 S. 50-51, wie pins.md)
ADC_PIN = {0: 'PTA0', 1: 'PTA1', 2: 'PTA6', 3: 'PTA7', 4: 'PTB0', 5: 'PTB1', 6: 'PTB2', 7: 'PTB3',
           8: 'PTC0', 9: 'PTC1', 10: 'PTC2', 11: 'PTC3', 12: 'PTF4', 13: 'PTF5', 14: 'PTF6', 15: 'PTF7'}
ADC_INTERN = {22: 'Temperaturfühler im Chip', 23: 'Bandgap', 29: 'VREFH', 30: 'VREFL', 31: 'aus'}  # Tab. 9-3 S. 251
SCI_PIN = {0: ('PTB1', 'PTB0'), 1: ('PTC7', 'PTC6'), 2: ('PTD7', 'PTD6')}              # (TX, RX)
SCI0_PIN_ALT = ('PTA3', 'PTA2')                                                        # SOPT1[SCI0PS] = 1, S. 145
I2C_PIN = {0: ('PTA3', 'PTA2'), 1: ('PTB7', 'PTB6')}                                   # (SCL, SDA) nach SOPT1[IICPS]
FTM_PIN = {('FTM0', 0): 'PTA0', ('FTM0', 1): 'PTA1', ('FTM1', 0): 'PTC4', ('FTM1', 1): 'PTC5'}
FTM2_PIN = {0: ('PTC0', 'PTC1', 'PTC2', 'PTC3', 'PTB4', 'PTB5'),                       # nach SOPT1[FTM2PS], S. 145
            1: ('PTH0', 'PTH1', 'PTD0', 'PTD1', 'PTB4', 'PTB5')}
KBI_PIN = {'KBI0': ('PTA0', 'PTA1', 'PTA2', 'PTA3', 'PTB0', 'PTB1', 'PTB2', 'PTB3'),
           'KBI1': tuple('PTD%d' % i for i in range(8))}

# Was pins.md für den Pin erwarten lässt. None: pins.md legt keine Richtung fest.
ERWARTET = {
    'PTD1': 'Ausgang', 'PTD0': 'Ausgang', 'PTD5': 'Ausgang', 'PTD4': 'Ausgang', 'PTD3': 'Ausgang',
    'PTD2': 'Ausgang', 'PTB5': 'Ausgang', 'PTE0': 'Ausgang',
    'PTB7': 'Eingang', 'PTB6': 'Eingang',
    'PTA1': 'ADC', 'PTA0': 'ADC',
    'PTD7': 'UART', 'PTD6': 'UART', 'PTB1': 'UART', 'PTB0': 'UART', 'PTC7': 'UART', 'PTC6': 'UART',
    'PTA3': 'I2C', 'PTA2': 'I2C', 'PTA5': 'RESET', 'PTA4': 'BKGD',
}

PINS_MD = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'docs', 'originalplatine', 'pins.md')


def pins(pfad=PINS_MD):
    """Liest die Tabelle „Alle 44 Pins“: Liste (Pin, Port, Funktion, Status) der Portpins."""
    aus = []
    if not os.path.exists(pfad):
        return aus
    with open(pfad, encoding='utf-8') as d:
        for z in d:
            m = re.match(r'^\|\s*(\d+)\s*\|\s*(PT[A-H]\d)\S*\s*\|[^|]*\|([^|]*)\|([^|]*)\|', z)
            if m:
                fkt = re.sub(r'\*\*', '', m.group(3)).strip()
                st = re.sub(r'\*\*', '', m.group(4)).strip()
                aus.append((int(m.group(1)), m.group(2), fkt, st))
    return aus
