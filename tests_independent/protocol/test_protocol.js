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
  TextDecoder, TextEncoder, setTimeout, clearTimeout, URL, Blob: function () {},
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
// Live values arrive on their own characteristic (onLiveChanged / parseLive).
function deliverLive(bytes) {
  const buf = new ArrayBuffer(bytes.length + 5);
  new Uint8Array(buf).set(bytes, 2);
  const before = logs.length;
  ev('onLiveChanged')({ target: { value: new DataView(buf, 2, bytes.length) } });
  return logs.slice(before).some(l => l.includes('Bad live line'));
}
function liveThrows(raw) {
  try { ev('parseLive')(raw); return false; } catch (e) { return true; }
}

// ---------------------------------------------------------------- constants parity
section = 'UUIDs and name: firmware vs dashboard';
const alertsSrc = fs.readFileSync(path.join(root, 'src/Alerts.cpp'), 'utf8');
const fwSvc = (alertsSrc.match(/kServiceUuid\[\]\s*=\s*"([^"]+)"/) || [])[1];
const fwChr = (alertsSrc.match(/kNotifyUuid\[\]\s*=\s*"([^"]+)"/) || [])[1];
const fwName = (alertsSrc.match(/setLocalName\("([^"]+)"\)/) || [])[1];
check(fwSvc && fwSvc === ev('SERVICE_UUID'), 'service UUID ' + fwSvc + ' vs ' + ev('SERVICE_UUID'));
const fwLive = (alertsSrc.match(/kLiveUuid\[\]\s*=\s*"([^"]+)"/) || [])[1];
check(fwLive && fwLive === ev('LIVE_UUID'), 'live UUID ' + fwLive + ' vs ' + ev('LIVE_UUID'));
check(fwLive === 'c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11', 'live UUID as in docs/ROADMAP.md appendix A: ' + fwLive);
const fwCmd = (alertsSrc.match(/kCommandUuid\[\]\s*=\s*"([^"]+)"/) || [])[1];
check(fwCmd && fwCmd === ev('COMMAND_UUID'), 'command UUID ' + fwCmd + ' vs ' + ev('COMMAND_UUID'));
check(fwCmd === 'c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11', 'command UUID as in docs/ROADMAP.md appendix A: ' + fwCmd);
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
let nE = 0, nT = 0, nS = 0, nP = 0, nC = 0, nLive = 0, nAfter = 0, nK = 0;
const seqSeen = { E: new Set(), T: new Set() };
for (const msg of lines) {
  const bytes = Buffer.from(msg.raw, 'latin1');
  check(bytes.length >= 1 && bytes.length <= 20, 'length ' + bytes.length + ': ' + msg.raw);
  const len0 = historyLen();
  const st0 = state();
  if (msg.type === 'live') {
    nLive++;
    check(!deliverLive(bytes), 'rejected valid live line ' + msg.raw);
    const p = msg.raw.split(',');
    const L = ev('live');
    const num = i => Number(p[i]);
    const want = {
      D: () => L.D && L.D.state === num(1) && L.D.score === num(2) && L.D.prob === num(3) && L.D.level1 === num(4) && L.D.flags === num(5),
      M: () => L.M && L.M.acc === num(1) && L.M.gyro === num(2) && L.M.fdom === num(3) && L.M.orient === num(4),
      H: () => L.H && L.H.ok === num(1) && L.H.missed === num(2) && L.H.errors === num(3) && L.H.rate === num(4),
      U: () => L.U && L.U.falls === num(1) && L.U.impacts === num(2) && L.U.tilts === num(3) && L.U.steps === num(4),
      G: () => L.G && L.G.gestures === num(1) && L.G.orientChanges === num(2) && L.G.progress === num(3),
    }[p[0]];
    check(want && want(), msg.raw + ' read as ' + JSON.stringify(L[p[0]]));
    check(historyLen() === len0 && state() === st0, msg.raw + ' must not touch history or state');
    continue;
  }
  const toastBefore = elements.alertToast && elements.alertToast.classList.contains('show');
  if (elements.alertToast) elements.alertToast.classList.remove('show');
  const bad = deliver(bytes);
  check(!bad, 'rejected valid firmware message ' + JSON.stringify(msg.raw));
  if (msg.type === 'K') {
    nK++;
    check(historyLen() === len0 && state() === st0, msg.raw + ' must not touch history or state');
    check(!elements.alertToast.classList.contains('show'), msg.raw + ' must not show the toast');
    continue;
  }
  if (msg.type === 'P' || msg.type === 'C') {
    if (msg.type === 'P') nP++; else nC++;
    const h = ev('history[0]');
    check(historyLen() === Math.min(len0 + 1, 100), msg.raw + ' adds one (quiet) history entry');
    check(h && h.kind === msg.type && h.sequence === msg.seq, msg.raw + ' read as ' + JSON.stringify(h && { kind: h.kind, sequence: h.sequence }));
    check(!elements.alertToast.classList.contains('show'), msg.raw + ' must not show the toast (no alarm before stage 2)');
    check(state() === st0, msg.raw + ' keeps the state ' + st0 + ', got ' + state());
    continue;
  }
  void toastBefore;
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
    if (msg.type === 'E') {
      check(h.afterCancel === !!msg.afterCancel, msg.raw + ' after a cancel: ' + !!msg.afterCancel + ', read ' + h.afterCancel);
      if (msg.afterCancel) {
        nAfter++;
        check(elements.toastTitle.textContent.includes('cancelled'), 'toast says the wearer cancelled: ' + elements.toastTitle.textContent);
      }
    }
  }
}
check(nP >= 3 && nC >= 2 && nAfter >= 1 && nLive >= 15 && nK >= 9, 'counts P/C/after-cancel/live/K ' + nP + '/' + nC + '/' + nAfter + '/' + nLive + '/' + nK);
check(nS >= 5 && nE > 1000 && nT > 500, 'counts S/E/T ' + nS + '/' + nE + '/' + nT);
check(seqSeen.E.size === 1000 && seqSeen.T.size === 1000, 'every sequence number 0..999 seen for E and T: ' + seqSeen.E.size + '/' + seqSeen.T.size);

section = 'firmware messages through parsePacket / parseLive (fresh state each)';
for (const msg of lines) {
  reset(true);
  if (msg.type === 'live') {
    check(!liveThrows(msg.raw), 'parseLive threw on ' + msg.raw);
    check(parseThrows(msg.raw), 'a live line must not be accepted as an alert message: ' + msg.raw);
  } else {
    check(!parseThrows(msg.raw), 'parsePacket threw on ' + msg.raw);
  }
}

section = 'two-stage messages: malformed P / C rejected; a cancel then an alert with another seq is a plain alert';
for (const raw of ['P', 'P,', 'P,1000', 'P,-1', 'P,1,2', 'P,a', 'p,1', 'C', 'C,', 'C,1000', 'C,1,2', 'C,1.0', 'C, 1', 'P,1e2']) {
  reset(true);
  check(parseThrows(raw), 'accepted malformed ' + JSON.stringify(raw));
}
reset(true);
ev('cancelledSeqs.clear()');
deliver(Buffer.from('P,12')); deliver(Buffer.from('C,12'));
deliver(Buffer.from('E,13,5000,90'));
check(ev('history[0].afterCancel') === false, 'E,13 after C,12: not after a cancel');
deliver(Buffer.from('E,12,6000,95'));
check(ev('history[0].afterCancel') === true, 'E,12 after C,12: after a cancel');
section = 'a cancel on the watch: the status card shows it in green, then the real state again';
reset(true);
ev('respondedUntil = 0; setState("candidate")');
deliver(Buffer.from('P,40'));
check(elements.statusHeading.textContent === 'Checking movement', 'prompt: ' + elements.statusHeading.textContent);
deliver(Buffer.from('C,40'));
check(elements.statusHeading.textContent === 'Wearer answered on the watch' && elements.statusPanel.classList.contains('ok'),
      'after C: ' + elements.statusHeading.textContent);
deliver(Buffer.from('S,1'));
check(elements.statusHeading.textContent === 'Wearer answered on the watch' && state() === 'candidate',
      'a status within 30 s keeps the message (real state ' + state() + ')');
ev('respondedUntil = Date.now() - 1');
deliver(Buffer.from('S,0'));
check(elements.statusHeading.textContent === 'Monitoring' && !elements.statusPanel.classList.contains('ok'), 'after 30 s: ' + elements.statusHeading.textContent);
deliver(Buffer.from('C,41'));
deliver(Buffer.from('E,41,9900,97'));
check(elements.statusHeading.textContent === 'Motion alert' && !elements.statusPanel.classList.contains('ok'), 'an alert overrides it: ' + elements.statusHeading.textContent);
reset(true);
ev('respondedUntil = 0');
deliver(Buffer.from('P,14'));
deliver(Buffer.from('E,14,7000,70'));
check(ev('history[0].asked') === true && /asked and the wearer did not respond/.test(elements.toastText.textContent),
      'E after an unanswered P: ' + elements.toastText.textContent);
deliver(Buffer.from('E,15,8000,96'));
check(ev('history[0].asked') === false && /recognised seizure-like jerking/.test(elements.toastText.textContent),
      'a model alert (no P before it): ' + elements.toastText.textContent);

section = 'live lines: malformed rejected, nothing changed';
const goodD = 'D,1,50,50,50,1';
for (const raw of ['', 'D', 'D,', 'D,1,2,3,4', 'D,1,2,3,4,5,6', 'D,10,0,0,0,0', 'D,1,101,0,0,0', 'D,1,0,-2,0,0',
                   'D,1,0,101,0,0', 'D,1,0,0,0,64', 'D,1,0,0,0,1.5', 'D, 1,0,0,0,0', 'M,1,2,3', 'M,100000,0,0,0',
                   'M,0,0,0,64', 'H,2,0,0,0', 'H,1,100000,0,0', 'U,1000,0,0,0', 'U,0,0,0,65536', 'G,1', 'G,1,2', 'G,1,2,3,4', 'G,1,2,10',
                   'X,1', 'S,1', 'E,1,2,3', 'd,1,0,0,0,0', 'constructor,1', '__proto__,1,2']) {
  reset(true);
  ev('parseLive')(goodD);
  const before = JSON.stringify(ev('live.D'));
  check(liveThrows(raw), 'parseLive accepted malformed ' + JSON.stringify(raw));
  check(deliverLive(Buffer.from(raw, 'utf8')), 'onLiveChanged did not flag ' + JSON.stringify(raw));
  check(JSON.stringify(ev('live.D')) === before, JSON.stringify(raw) + ' changed the live values');
}
section = 'live panel text';
reset(true);
ev('connected = true; liveChar = {}');
for (const raw of ['D,1,87,87,74,13', 'M,1235,321,43,32', 'H,1,0,2,5263', 'U,1,3,18,8', 'G,2,19,3']) ev('parseLive')(raw);
check(elements.lvScore.textContent === '87 / 100', 'score ' + elements.lvScore.textContent);
check(elements.lvProb.textContent === '87%', 'probability ' + elements.lvProb.textContent);
check(elements.lvPrompt.textContent === 'Showing (blue)', 'prompt ' + elements.lvPrompt.textContent);
check(elements.lvPromptSub.textContent === 'Gesture: 3 of 5 positions held', 'gesture progress ' + elements.lvPromptSub.textContent);
check(elements.lvAcc.textContent === '1.24 g' || elements.lvAcc.textContent === '1.23 g', 'acc ' + elements.lvAcc.textContent);
check(elements.lvRhythm.textContent === '4.3 Hz', 'rhythm ' + elements.lvRhythm.textContent);
check(elements.lvOrient.textContent === 'Face up', 'orientation ' + elements.lvOrient.textContent);
check(elements.lvHealth.textContent.startsWith('52.63 Hz'), 'health ' + elements.lvHealth.textContent);
check(elements.lvCounters.textContent === '18 tilts · 8 steps', 'counters ' + elements.lvCounters.textContent);
check(elements.liveAge.textContent === 'Live, every second', 'age ' + elements.liveAge.textContent);
ev('parseLive')('D,0,0,-1,0,0');
check(elements.lvProb.textContent === 'No model', 'no model: ' + elements.lvProb.textContent);

section = 'calibration: replies shown, malformed rejected, the button sends K,start';
reset(true);
const written = [];
ev('connected = true');
ctx.__cmd = { writeValueWithResponse: b => { written.push(Buffer.from(b).toString('latin1')); return Promise.resolve(); } };
ev('commandChar = __cmd; calRunning = false; updateCalUI()');
check(elements.calStart.disabled === false, 'Calibrate enabled when connected with a command characteristic');
ev('startCalibration()');
deliver(Buffer.from('K,run,15'));
check(ev('calRunning') === true && elements.calStart.disabled === true, 'running: the button is disabled');
check(/Keep still: 1[45] s/.test(elements.calStatus.textContent), 'countdown ' + elements.calStatus.textContent);
deliver(Buffer.from('K,ok,1024,120,1'));
check(ev('calRunning') === false, 'done');
check(elements.calStatus.textContent === 'Done: 1.024 g at rest, stillness limit 12.0 °/s (saved on the watch).', 'result ' + elements.calStatus.textContent);
check(elements.calState.textContent === 'Calibrated: 1.024 g at rest, stillness limit 12.0 °/s', 'state ' + elements.calState.textContent);
deliver(Buffer.from('K,now,1000,80,0'));
check(elements.calState.textContent === 'Not calibrated (defaults)', 'defaults ' + elements.calState.textContent);
deliver(Buffer.from('K,fail,moved'));
check(/You moved/.test(elements.calStatus.textContent), 'moved ' + elements.calStatus.textContent);
ev('clearCalibration()');
Promise.resolve().then(() => {});
check(written[0] === 'K,start' && written[1] === 'K,clear', 'commands written: ' + JSON.stringify(written));
check(historyLen() === 0, 'calibration messages never enter the history');
for (const raw of ['K', 'K,', 'K,run', 'K,run,0', 'K,run,61', 'K,ok,1024,120', 'K,ok,1024,120,2', 'K,ok,949,120,1',
                   'K,ok,1051,120,1', 'K,ok,1000,79,1', 'K,ok,1000,201,1', 'K,ok,1000,120,1,0', 'K,now,1000,80',
                   'K,fail', 'K,fail,other', 'K,fail,moved,1', 'K,busy,1', 'K,start', 'K,ok,1e3,120,1', 'k,ok,1000,80,0',
                   'K,fail,constructor', 'K,fail,__proto__']) {
  reset(true);
  check(parseThrows(raw), 'accepted malformed calibration message ' + JSON.stringify(raw));
}
ev('commandChar = null; connected = false; updateCalUI()');
check(elements.calStart.disabled === true && elements.calState.textContent === 'Not connected', 'disconnected: disabled');

section = 'family email: never sent when off; sent with the right fields when on';
const sent = [];
ctx.fetch = (url, opts) => { sent.push({ url, body: JSON.parse(opts.body) }); return Promise.resolve({ ok: true, status: 200 }); };
const store = {};
ctx.localStorage = { getItem: k => (k in store ? store[k] : null), setItem: (k, v) => { store[k] = String(v); } };
reset(true);
deliver(Buffer.from('E,21,9000,88'));
check(sent.length === 0, 'no email without settings');
store['synapsense.familyEmail'] = JSON.stringify({ enabled: false, emailTo: 'a@b.c', emailService: 's', emailTemplate: 't', emailKey: 'k' });
deliver(Buffer.from('E,22,9100,88'));
check(sent.length === 0, 'no email when switched off');
store['synapsense.familyEmail'] = JSON.stringify({ enabled: true, emailTo: 'a@b.c', emailService: 's', emailTemplate: 't', emailKey: 'k' });
deliver(Buffer.from('T,23,9200,88'));
deliver(Buffer.from('P,24')); deliver(Buffer.from('C,24'));
check(sent.length === 0, 'no email for a test event, a prompt or a cancel');
deliver(Buffer.from('E,25,9300,88'));
check(sent.length === 1, 'one email for an alert, got ' + sent.length);
if (sent.length === 1) {
  const b = sent[0].body;
  check(sent[0].url === 'https://api.emailjs.com/api/v1.0/email/send', 'EmailJS REST endpoint: ' + sent[0].url);
  check(b.service_id === 's' && b.template_id === 't' && b.user_id === 'k', 'EmailJS ids: ' + JSON.stringify(b));
  check(b.template_params.to_email === 'a@b.c', 'recipient from the settings');
  check(/88\/100/.test(b.template_params.message) && /recognised movement/.test(b.template_params.message), 'model alert message: ' + b.template_params.message);
  check(b.template_params.subject === 'SynapSense: possible seizure', 'model alert subject: ' + b.template_params.subject);
  check(/not an emergency service/.test(b.template_params.message), 'says it is not an emergency service');
}
const addresses = (html.match(/[\w.+-]+@[\w-]+\.[\w.-]+/g) || []).filter(a => a !== 'name@example.com');
check(addresses.length === 0, 'no email address written into web/index.html: ' + addresses.join(', '));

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
