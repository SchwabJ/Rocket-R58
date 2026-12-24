import assert from 'node:assert/strict';
import { test } from 'node:test';
import { parseAddress } from '../lib/client.js';
import { fakeApi, start } from './helpers.js';

test('Adressen im eigenen Netz', () => {
  for (const [input, expected] of [
    ['192.168.1.50', 'http://192.168.1.50'], [' 10.0.0.7:8080/ ', 'http://10.0.0.7:8080'], ['172.31.0.1', 'http://172.31.0.1'],
    ['rocket', 'http://rocket'], ['rocket.local', 'http://rocket.local'], ['HTTP://Rocket.Fritz.Box', 'http://rocket.fritz.box'],
    ['[fd00::1]', 'http://[fd00::1]'], ['127.0.0.1:8058', 'http://127.0.0.1:8058'],
  ]) assert.equal(parseAddress(input), expected, input);
});

test('alles andere wird abgelehnt', () => {
  for (const input of [
    '', 'example.com', '8.8.8.8', '172.32.0.1', '192.168.1.1.example.com', 'https://rocket.local', 'ftp://rocket',
    'user:pw@rocket.local', 'rocket.local/api', 'rocket.local?x=1', '[2001:db8::1]', '134744072',
  ]) assert.throws(() => parseAddress(input), Error, input);
});

test('falsche Adresse: keine Anfrage, verständliche Meldung', () => {
  const h = start('example.com', { api: fakeApi() });
  assert.equal(h.api.accessories.size, 0);
  assert.match(h.lines.join('\n'), /eigenen Netz/);
  h.stop();
});
