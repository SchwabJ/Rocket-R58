// Die Teile, die in Home erscheinen: wann es sie gibt, wie sie aussehen und was sie aus dem Zustand zeigen.
//
// exists(state):  true = anlegen, false = die Firmware kennt das nicht (oder Mühle nicht eingerichtet) → entfernen,
//                 null = gerade nicht zu entscheiden → alles bleibt, wie es ist.
// read(state):    Werte je Characteristic. null = „Keine Antwort“.

const KNOWN = ['belegt', 'wahrscheinlich'];

const value = (z, id) => (KNOWN.includes(z.werte[id]?.status) ? z.werte[id].wert : null);
const usable = (z, id) => KNOWN.includes(z.werte[id]?.status);
const online = (z) => z?.verbindung?.maschine === 'ok';

/** Gemeinsame Regel für Teile der Maschine: ids = benötigte Werte, arten = benötigte Absichten. */
function machine(ids, arten = [], extra = () => true) {
  return ({ z }) => {
    if (!z) return null;
    if (ids.some((id) => !(id in z.werte)) || arten.some((a) => !z.absichten?.[a])) return false;
    return ids.every((id) => usable(z, id)) && extra(z) ? true : null;
  };
}

/** Schalter „Maschine an“: aus = Standby; ECO zählt als an. */
export const machineOn = (z) => {
  const standby = value(z, 'maschine.standby');
  return standby === null ? null : !standby;
};

/** Gemeldetes Soll (ganzzahlig) bzw. Schalterstellung des Dampfkessels. */
export const observed = {
  soll_kaffee: (z) => value(z, 'kessel.kaffee.soll'),
  soll_dampf: (z) => value(z, 'kessel.dampf.soll'),
  dampfkessel: (z) => value(z, 'kessel.dampf.an'),
  maschine: machineOn,
};

function thermostat(kessel, art, label) {
  const steam = kessel === 'dampf';
  return {
    label,
    exists: machine(
      [`kessel.${kessel}.ist`, `kessel.${kessel}.soll`],
      [art],
      (z) => Array.isArray(z.absichten[art].bereich),
    ),
    setup({ Service, Characteristic: C }, accessory, command) {
      const service = accessory.getService(Service.Thermostat) ?? accessory.addService(Service.Thermostat);
      service.getCharacteristic(C.CurrentTemperature).setProps({ minValue: -20, maxValue: 200 });
      return {
        service,
        bind: {
          CurrentTemperature: null,
          TargetTemperature: (v) => command(art, Math.round(v)),
          CurrentHeatingCoolingState: null,
          TargetHeatingCoolingState: steam
            ? (v) => command('dampfkessel', v === C.TargetHeatingCoolingState.HEAT)
            : () => {},
          TemperatureDisplayUnits: () => {},
        },
      };
    },
    read({ z }, { Characteristic: C }, shown) {
      const { OFF, HEAT } = C.TargetHeatingCoolingState;
      const actual = value(z, `kessel.${kessel}.ist`);
      const soll = shown(art);
      // Mit °F an der Maschine ist die Einheit der Werte nicht belegt: lieber nichts zeigen als falsch regeln
      if (!online(z) || actual === null || soll === null || value(z, 'maschine.einheit') === 'F') return null;
      const boilerOn = steam && z.absichten.dampfkessel ? shown('dampfkessel') !== false : true;
      // „heizt“ ist mit Rockets Software unbekannt: dann gilt „heizt“, solange die Maschine an ist
      const heating = value(z, `kessel.${kessel}.heizt`) ?? machineOn(z) === true;
      return {
        CurrentTemperature: actual,
        TargetTemperature: soll,
        CurrentHeatingCoolingState: heating && (!steam || value(z, 'kessel.dampf.an') !== false) ? HEAT : OFF,
        TargetHeatingCoolingState: boilerOn ? HEAT : OFF,
        TemperatureDisplayUnits: C.TemperatureDisplayUnits.CELSIUS,
      };
    },
    /** Grenzen aus der API; liegt das gemeldete Soll außerhalb, reicht der Bereich bis dorthin. */
    props({ z }, { Characteristic: C }, values) {
      const [lo, hi] = z.absichten[art].bereich;
      const limits = {
        minValue: Math.min(lo, values.TargetTemperature),
        maxValue: Math.max(hi, values.TargetTemperature),
        minStep: 1,
      };
      const onOff = steam && z.absichten.dampfkessel;
      const { OFF, HEAT } = C.TargetHeatingCoolingState;
      return {
        TargetTemperature: limits,
        TargetHeatingCoolingState: { validValues: onOff ? [OFF, HEAT] : [HEAT] },
        CurrentHeatingCoolingState: { validValues: [OFF, HEAT] },
      };
    },
  };
}

function switchPart(label, channel, exists, isOnline) {
  return {
    label,
    exists,
    setup({ Service }, accessory, command) {
      const service = accessory.getService(Service.Switch) ?? accessory.addService(Service.Switch);
      return { service, bind: { On: (v) => command(channel, Boolean(v)) } };
    },
    read(state, hap, shown) {
      const on = isOnline(state) ? shown(channel) : null;
      return on === null ? null : { On: on };
    },
  };
}

/** Kontaktsensor, offen = Problem (wie über Matter). problem(z): true, false oder null (= unbekannt). */
function alarm(label, exists, problem) {
  return {
    label,
    exists,
    setup({ Service }, accessory) {
      const service = accessory.getService(Service.ContactSensor) ?? accessory.addService(Service.ContactSensor);
      return { service, bind: { ContactSensorState: null } };
    },
    read({ z }, { Characteristic: C }) {
      const open = online(z) ? problem(z) : null;
      const S = C.ContactSensorState;
      return open === null ? null : { ContactSensorState: open ? S.CONTACT_NOT_DETECTED : S.CONTACT_DETECTED };
    },
  };
}

function ready(as) {
  const occupancy = as === 'belegung';
  return {
    label: 'Bereit',
    exists: machine(['bereitschaft.phase']),
    setup({ Service }, accessory) {
      const [wanted, other] = occupancy
        ? [Service.OccupancySensor, Service.ContactSensor]
        : [Service.ContactSensor, Service.OccupancySensor];
      const old = accessory.getService(other);
      if (old) accessory.removeService(old);
      const service = accessory.getService(wanted) ?? accessory.addService(wanted);
      return { service, bind: { [occupancy ? 'OccupancyDetected' : 'ContactSensorState']: null } };
    },
    read({ z }, { Characteristic: C }) {
      const phase = online(z) ? value(z, 'bereitschaft.phase') : null;
      if (phase === null) return null;
      const isReady = phase === 'bereit';
      if (occupancy) return { OccupancyDetected: isReady ? 1 : 0 };
      const S = C.ContactSensorState;
      return { ContactSensorState: isReady ? S.CONTACT_DETECTED : S.CONTACT_NOT_DETECTED };
    },
  };
}

export function createParts({ readyAs }) {
  return {
    maschine: switchPart('', 'maschine', machine(['maschine.standby'], ['ein', 'standby']), ({ z }) => online(z)),
    kaffeekessel: thermostat('kaffee', 'soll_kaffee', 'Kaffeekessel'),
    dampfkessel: thermostat('dampf', 'soll_dampf', 'Dampfkessel'),
    dampfschalter: switchPart('Dampf', 'dampfkessel', machine(['kessel.dampf.an'], ['dampfkessel']), ({ z }) => online(z)),
    bereit: ready(readyAs),
    stoerung: alarm('Störung', machine(['fehler.nummer']), (z) => {
      const nummer = value(z, 'fehler.nummer');
      return nummer === null ? null : nummer > 0;
    }),
    // Erst anlegen, wenn die Platine wirklich etwas meldet (nur mit eigener Software); „noch nichts“ ist kein Alarm
    gefahr: alarm(
      'Gefahr',
      machine(['maschine.gefahr'], [], (z) => value(z, 'maschine.gefahr') !== null),
      (z) => value(z, 'maschine.gefahr') === true,
    ),
    wartung: alarm('Wartung', machine(['wartung.faellig']), (z) => value(z, 'wartung.faellig')),
    muehle: switchPart(
      'Mühle',
      'muehle',
      ({ m }) => (m === 'absent' || m?.eingerichtet === false ? false : m?.eingerichtet === true ? true : null),
      ({ m }) => m?.eingerichtet === true && m.erreichbar === true,
    ),
  };
}
