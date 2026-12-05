// test_protocol.js - firmware <-> phone dashboard protocol parity (node, no packages).
//
//   node tests_independent/protocol/test_protocol.js <project-root> <firmware-messages.jsonl>
//
// Runs the dashboard's own <script> from web/index.html inside a vm context with a
// stubbed DOM, then feeds it (through onCharacteristicChanged, i.e. as DataView bytes,
// and through parsePacket) every message the firmware produced in the Alerts test
// (tests_independent/alerts, scenario "sequence": status codes 0-4, E and T events over
// the whole sequence range, extreme uptimes, every uint8 score). Each line of the
// JSONL file carries the interpretation the firmware intended. Then malformed packets.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = process.argv[2];
const dumpPath = process.argv[3];
let checks = 0, fails = 0, printed = 0;
let section = '';
function check(cond, msg) {
  checks++;
  if (!cond) {
    fails++;
    if (printed++ < 40) console.log('FAIL [' + section + '] ' + msg);
  }
}
function note(msg) { console.log('NOTE [' + section + '] ' + msg); }

// ---------------------------------------------------------------- DOM stub
function makeElement(id) {
  const classes = new Set();
  const el = {
    id, textContent: '', hidden: false, disabled: false, children: [], attrs: {}, listeners: {},
    classList: {
      toggle(c, on) { if (on === undefined) on = !classes.has(c); if (on) classes.add(c); else classes.delete(c); return on; },
      add(c) { classes.add(c); }, remove(c) { classes.delete(c); }, contains(c) { return classes.has(c); },
    },
    get className() { return [...classes].join(' '); },
    set className(v) { classes.clear(); String(v).split(/\s+/).filter(Boolean).forEach(c => classes.add(c)); },
    setAttribute(k, v) { this.attrs[k] = String(v); },
    addEventListener(t, f) { (this.listeners[t] = this.listeners[t] || []).push(f); },
    replaceChildren(...c) { this.children = c; },
    append(...c) { this.children.push(...c); },
    click() {}, remove() {},
  };
  return el;
}
const elements = {};
const document = {
  getElementById(id) { return elements[id] || (elements[id] = makeElement(id)); },
  createElement(tag) { return makeElement('<' + tag + '>'); },
  body: makeElement('body'),
};
const logs = [];
const sandbox = {
  document,
  navigator: {},                       // no Web Bluetooth, no vibrate
  window: { isSecureContext: true },
  console: { info: m => logs.push(String(m)), log: m => logs.push(String(m)), warn() {}, error() {} },
  TextDecoder, setTimeout, clearTimeout, URL, Blob: function () {},
  fetch: () => Promise.reject(new Error('no fetch in test')),
};
const ctx = vm.createContext(sandbox);

const html = fs.readFileSync(path.join(root, 'web/index.html'), 'utf8');
const m = html.match(/<script>([\s\S]*?)<\/script>/);
section = 'load dashboard script';
check(!!m, 'web/index.html has an inline <script>');
vm.runInContext(m[1], ctx, { filename: 'web/index.html<script>' });
const ev = code => vm.runInContext(code, ctx);
check(typeof ev('parsePacket') === 'function', 'parsePacket defined');
check(typeof ev('onCharacteristicChanged') === 'function', 'onCharacteristicChanged defined');

function reset(connected) {
  ev('history.length = 0; seenPackets.clear(); setState("connected");');
  ev('connected = ' + (connected ? 'true' : 'false') + ';');
  elements.alertToast && elements.alertToast.classList.remove('show');
}
const historyLen = () => ev('history.length');
const state = () => ev('deviceState');
// Deliver bytes the way Web Bluetooth does: a DataView into a larger buffer, non-zero offset.
function deliver(bytes) {
  const buf = new ArrayBuffer(bytes.length + 7);
  const u8 = new Uint8Array(buf);
  u8.fill(0x41);
  u8.set(bytes, 3);
  const dv = new DataView(buf, 3, bytes.length);
  const before = logs.length;
  ev('onCharacteristicChanged')({ target: { value: dv } });
  return logs.slice(before).some(l => l.includes('Bad BLE packet'));
}
function parseThrows(raw) {
  try { ev('parsePacket')(raw); return false; } catch (e) { return true; }
}

// ---------------------------------------------------------------- constants parity
section = 'UUIDs and name: firmware vs dashboard';
const alertsSrc = fs.readFileSync(path.join(root, 'src/Alerts.cpp'), 'utf8');
const fwSvc = (alertsSrc.match(/kServiceUuid\[\]\s*=\s*"([^"]+)"/) || [])[1];
const fwChr = (alertsSrc.match(/kNotifyUuid\[\]\s*=\s*"([^"]+)"/) || [])[1];
const fwName = (alertsSrc.match(/setLocalName\("([^"]+)"\)/) || [])[1];
check(fwSvc && fwSvc === ev('SERVICE_UUID'), 'service UUID ' + fwSvc + ' vs ' + ev('SERVICE_UUID'));
check(fwChr && fwChr === ev('NOTIFY_UUID'), 'notify UUID ' + fwChr + ' vs ' + ev('NOTIFY_UUID'));
check(fwSvc === fwSvc.toLowerCase() && fwChr === fwChr.toLowerCase(), 'UUIDs lower case (Web Bluetooth requires it)');
check(fwName && fwName.startsWith(ev('NAME_PREFIX')), 'advertised name ' + fwName + ' matches namePrefix ' + ev('NAME_PREFIX'));
const headerSrc = fs.readFileSync(path.join(root, 'include/Alerts.h'), 'utf8');
const enumBody = (headerSrc.match(/enum class State[^{]*\{([^}]*)\}/) || [])[1] || '';
const fwStates = {};
enumBody.split(',').forEach(p => { const mm = p.match(/(\w+)\s*=\s*(\d+)/); if (mm) fwStates[mm[2]] = mm[1].toLowerCase(); });
const webStates = ev('stateMap');
check(Object.keys(fwStates).length === 5, 'firmware has 5 status codes: ' + JSON.stringify(fwStates));
for (const k of Object.keys(fwStates)) check(webStates[k] === fwStates[k], 'status ' + k + ': firmware ' + fwStates[k] + ', web ' + webStates[k]);
for (const k of Object.keys(webStates)) check(k in fwStates, 'web status ' + k + ' exists in firmware');

// ---------------------------------------------------------------- every firmware message
section = 'firmware messages (connected session)';
const lines = fs.readFileSync(dumpPath, 'utf8').split('\n').filter(Boolean).map(l => JSON.parse(l));
check(lines.length > 4000, 'message dump has ' + lines.length + ' lines');
reset(true);
let nE = 0, nT = 0, nS = 0;
const seqSeen = { E: new Set(), T: new Set() };
for (const msg of lines) {
  const bytes = Buffer.from(msg.raw, 'latin1');
  check(bytes.length >= 1 && bytes.length <= 20, 'length ' + bytes.length + ': ' + msg.raw);
  const len0 = historyLen();
  const st0 = state();
  const bad = deliver(bytes);
  check(!bad, 'rejected valid firmware message ' + JSON.stringify(msg.raw));
  if (msg.type === 'S') {
    nS++;
    check(state() === fwStates[msg.state], msg.raw + ' -> state ' + state() + ', expected ' + fwStates[msg.state]);
    check(historyLen() === len0, msg.raw + ' must not add history');
  } else {
    if (msg.type === 'E') nE++; else nT++;
    seqSeen[msg.type].add(msg.seq);
    const h = ev('history[0]');
    check(historyLen() === Math.min(len0 + 1, 100), msg.raw + ' adds one history entry');
    check(h && h.test === (msg.type === 'T') && h.sequence === msg.seq && h.uptime === msg.uptime && h.score === msg.score,
          msg.raw + ' interpreted as ' + JSON.stringify(h && { test: h.test, sequence: h.sequence, uptime: h.uptime, score: h.score }));
    if (msg.type === 'E') check(state() === 'alert', msg.raw + ' -> state alert, got ' + state());
    else check(state() === st0, msg.raw + ' (test event while connected) keeps state ' + st0 + ', got ' + state());
    check(elements.alertToast.classList.contains('show'), msg.raw + ' shows the toast');
    if (msg.type === 'E') check(elements.toastText.textContent.includes('rule score ' + msg.score + '/100'), 'toast shows score: ' + elements.toastText.textContent);
  }
}
check(nS >= 5 && nE > 1000 && nT > 500, 'counts S/E/T ' + nS + '/' + nE + '/' + nT);
check(seqSeen.E.size === 1000 && seqSeen.T.size === 1000, 'every sequence number 0..999 seen for E and T: ' + seqSeen.E.size + '/' + seqSeen.T.size);

section = 'firmware messages through parsePacket (fresh state each)';
for (const msg of lines) {
  reset(true);
  check(!parseThrows(msg.raw), 'parsePacket threw on ' + msg.raw);
}

section = 'test event while not connected -> demo state';
reset(false);
deliver(Buffer.from('T,5,1234,80'));
check(state() === 'demo', 'state ' + state());
check(ev('history[0].test') === true, 'history test flag');

// ---------------------------------------------------------------- duplicates and wrap
section = 'duplicate suppression / sequence wrap';
reset(true);
deliver(Buffer.from('E,999,5000,90'));
deliver(Buffer.from('E,999,5000,90'));
check(historyLen() === 1, 'identical E counted once, got ' + historyLen());
deliver(Buffer.from('E,0,6000,90'));
check(historyLen() === 2 && ev('history[0].sequence') === 0, 'sequence 0 after 999 accepted');
deliver(Buffer.from('T,999,5000,90'));
check(historyLen() === 3, 'T with same seq/uptime as an E is a different packet');
deliver(Buffer.from('E,1,6000,90'));
check(historyLen() === 4, 'same uptime, different sequence: distinct events');

// ---------------------------------------------------------------- malformed packets
section = 'malformed packets are rejected without side effects';
const malformed = [
  '', ' ', ',', 'X', 'X,1,2,3', 'e,1,2,3', 't,1,2,3', 's,1', 'ES,1,2,3', 'E ,1,2,3',
  'S', 'S,', 'S,5', 'S,9', 'S,10', 'S,-1', 'S,1.0', 'S,1e0', 'S,0x1', 'S,a', 'S, 1', 'S,1,', 'S,1,x', 'S,1,2,3', 'S,1,-5',
  'E', 'E,', 'E,1', 'E,1,2', 'E,1,2,3,4', 'E,1,2,3,', 'E,,2,3', 'E,1,,3', 'E,1,2,',
  'E,-1,2,3', 'E,1000,2,3', 'E,1,4294967296,3', 'E,1,2,101', 'E,1,2,255', 'E,1.5,2,3', 'E,1,2,3x', 'E,0x1,2,3',
  'E,1e3,2,3', 'E,1,2, 3', 'E, 1,2,3', 'E,1,99999999999999999999,3', 'E,1,2,-0', 'T,1,2,101', 'T,1000,2,3',
  'E;1;2;3', 'E,1,2,3\u0000', 'S,2\u0000', '\u0000S,2', 'E,１,2,3',
];
for (const raw of malformed) {
  reset(true);
  ev('setState("monitoring")');
  const throws = parseThrows(raw);
  check(throws, 'parsePacket accepted malformed ' + JSON.stringify(raw) + ' (state ' + state() + ')');
  reset(true);
  ev('setState("monitoring")');
  const bad = deliver(Buffer.from(raw, 'utf8'));
  check(bad, 'onCharacteristicChanged did not flag ' + JSON.stringify(raw));
  check(state() === 'monitoring' && historyLen() === 0, JSON.stringify(raw) + ' changed state/history: ' + state() + '/' + historyLen());
}
// invalid UTF-8 bytes
reset(true); ev('setState("monitoring")');
check(deliver(Buffer.from([0xff, 0xfe, 0x2c, 0x31])), 'invalid UTF-8 flagged');
check(state() === 'monitoring' && historyLen() === 0, 'invalid UTF-8 has no effect');

section = 'lenient inputs the firmware never sends (information only)';
for (const raw of [' S,1 ', 'S,1\n', 'S,01', 'E,01,2,3', 'S,1,50']) {
  reset(true);
  if (!parseThrows(raw)) note('accepted ' + JSON.stringify(raw) + ' -> state ' + state() + ', history ' + historyLen());
}

section = 'dedup memory is bounded';
reset(true);
for (let i = 0; i < 151; i++) deliver(Buffer.from('E,' + (i % 1000) + ',' + (10000 + i) + ',80'));
const newest = ev('history[0].uptime');
deliver(Buffer.from('E,0,10000,80'));     // a repeat of the first packet
if (ev('history[0].uptime') !== newest) note('a packet repeated after 151 others is shown again (seenPackets is cleared at >150); the firmware never repeats packets, so no effect');

console.log('protocol: ' + checks + ' checks, ' + fails + ' failures');
process.exit(fails === 0 ? 0 : 1);
