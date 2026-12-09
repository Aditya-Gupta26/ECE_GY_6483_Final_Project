// SynapSense website: media slots, tabs, the opening texture and the alert replay.
{
// ---------------------------------------------------------------------------------------
// MEDIA: paste a link or a file path for each slot, then reload. Empty = placeholder.
//   YouTube:       'https://youtu.be/XXXXXXXXXXX' (unlisted videos work)
//   Google Drive:  'https://drive.google.com/file/d/FILE_ID/view' (shared "anyone with the link")
//   A file here:   'media/demo.mp4' or 'media/wrist.jpg' (put the file in website/media/;
//                  GitHub refuses files over 100 MB, so long videos are better on YouTube)
// ---------------------------------------------------------------------------------------
const MEDIA = {
  'demo': '',             // Product specifications: the main demo video
  'phone-alert': '',      // Product specifications: the alert arriving on the phone
  'everyday': '',         // Product specifications: everyday movements, no alert
  'assembly': '',         // Product specifications: putting the watch together
  'photo-wrist': '',      // Product specifications: photo on the wrist
  'photo-inside': '',     // Product specifications: photo inside the case
  'photo-parts': '',      // Design decisions: photo of the printed parts
  'photo-assembled': '',  // Design decisions: photo of the assembled watch
  'two-step-answer': '',  // Technical overview: the watch asks and the wearer answers
  'two-step-alert': '',   // Technical overview: the watch asks and nobody answers
  'test-shake': '',       // Testing: shake test video
  'test-selftest': '',    // Testing: hardware self-test video
  'test-worn': '',        // Testing, physical testing: shaking with the watch worn on the wrist
};

const reduceMotion = window.matchMedia('(prefers-reduced-motion: reduce)').matches;

function embedFor(src, label) {
  const yt = /(?:youtu\.be\/|[?&]v=|\/embed\/|\/shorts\/)([\w-]{11})/.exec(src);
  const drive = /drive\.google\.com\/file\/d\/([\w-]+)/.exec(src);
  if (yt || drive) {
    const f = document.createElement('iframe');
    f.src = yt ? 'https://www.youtube-nocookie.com/embed/' + yt[1] : 'https://drive.google.com/file/d/' + drive[1] + '/preview';
    f.title = label;
    f.allow = 'accelerometer; autoplay; clipboard-write; encrypted-media; gyroscope; picture-in-picture; fullscreen';
    f.allowFullscreen = true;
    f.loading = 'lazy';
    f.referrerPolicy = 'strict-origin-when-cross-origin';
    return f;
  }
  if (/\.(mp4|webm|mov|m4v)(\?|#|$)/i.test(src)) {
    const v = document.createElement('video');
    v.src = src;
    v.controls = true;
    v.preload = 'metadata';
    v.playsInline = true;
    v.setAttribute('aria-label', label);
    return v;
  }
  const img = document.createElement('img');
  img.src = src;
  img.alt = label;
  img.loading = 'lazy';
  return img;
}

for (const fig of document.querySelectorAll('[data-media]')) {
  const src = (MEDIA[fig.dataset.media] || '').trim();
  if (!src) continue;
  const frame = fig.querySelector('.frame');
  const label = (fig.querySelector('.ph span') || fig.querySelector('.ph b') || {}).textContent || '';
  frame.replaceChildren(embedFor(src, label));
  fig.classList.add('filled');
}

// Phone layout of wordy tables: each cell carries its column name.
for (const t of document.querySelectorAll('table.stack')) {
  const heads = [...t.tHead.rows[0].cells].map(c => c.textContent);
  for (const r of t.tBodies[0].rows) [...r.cells].forEach((c, i) => { c.dataset.l = heads[i] || ''; });
}

// ---------------------------------------------------------------------------------------
// Tabs: #specs, #technical, #design, #testing
// ---------------------------------------------------------------------------------------
const tabs = [...document.querySelectorAll('.tab')];
const ids = tabs.map(t => t.getAttribute('aria-controls'));
const bar = document.querySelector('.tabbar');

function select(id, opts) {
  const o = opts || {};
  if (!ids.includes(id)) id = ids[0];
  for (const t of tabs) {
    const on = t.getAttribute('aria-controls') === id;
    t.setAttribute('aria-selected', on ? 'true' : 'false');
    t.tabIndex = on ? 0 : -1;
    if (on && o.focus) t.focus();
    if (on) t.scrollIntoView({ block: 'nearest', inline: 'nearest' });
  }
  for (const i of ids) document.getElementById(i).hidden = i !== id;
  if (o.scroll) {
    const top = bar.getBoundingClientRect().top + window.scrollY - parseFloat(getComputedStyle(bar).top || 0);
    if (window.scrollY > top) window.scrollTo({ top, behavior: reduceMotion ? 'auto' : 'smooth' });
  }
}

for (const t of tabs) {
  t.addEventListener('click', e => {
    e.preventDefault();
    const id = t.getAttribute('aria-controls');
    if (location.hash !== '#' + id) history.pushState(null, '', '#' + id);
    select(id, { scroll: true });
  });
  t.addEventListener('keydown', e => {
    const i = tabs.indexOf(t);
    let j = -1;
    if (e.key === 'ArrowRight') j = (i + 1) % tabs.length;
    else if (e.key === 'ArrowLeft') j = (i - 1 + tabs.length) % tabs.length;
    else if (e.key === 'Home') j = 0;
    else if (e.key === 'End') j = tabs.length - 1;
    if (j < 0) return;
    e.preventDefault();
    const id = ids[j];
    history.replaceState(null, '', '#' + id);
    select(id, { focus: true });
  });
}
window.addEventListener('popstate', () => select(location.hash.slice(1)));
window.addEventListener('hashchange', () => select(location.hash.slice(1)));
select(location.hash.slice(1));

// ---------------------------------------------------------------------------------------
// The opening band: stacked traces of our real shake test, fading behind the name.
// ---------------------------------------------------------------------------------------
const T = window.SYNAPSENSE_TRACE;
const heroSvg = document.querySelector('.hero-art');

function drawHero() {
  const W = heroSvg.clientWidth, H = heroSvg.clientHeight;
  if (!W || !H) return;
  let seed = 20261206;
  const rnd = () => (seed = seed * 16807 % 2147483647) / 2147483647;
  // Envelope of the shake test: distance from 1 g, rolling maximum, then smoothed (0..1).
  const acc = T ? T.acc_g : [];
  const dev = acc.map(v => Math.min(Math.abs(v - 1), 6));
  const env = dev.map((_, i) => { let m = 0; for (let k = Math.max(0, i - 5); k <= Math.min(dev.length - 1, i + 5); k++) m = Math.max(m, dev[k]); return m; });
  const avg = (a, i, r) => { let t = 0, c = 0; for (let k = Math.max(0, i - r); k <= Math.min(a.length - 1, i + r); k++) { t += a[k]; c++; } return t / c; };
  // Smooth ridge plus some of the real wiggle on top of it.
  const sig = env.map((_, i) => (0.55 * avg(env, i, 9) + 0.45 * avg(dev, i, 1)) / 6);
  const lines = Math.max(16, Math.min(40, Math.round(H / 15)));
  const sp = H / (lines + 2);
  const amp = sp * 3.6;
  const n = Math.max(60, Math.ceil(W / 3));
  const L = Math.floor(sig.length * 0.6);
  let paths = '';
  for (let i = 0; i < lines; i++) {
    const y0 = sp * (i + 1.8);
    const start = Math.floor(rnd() * Math.max(1, sig.length - L));
    const gain = 0.35 + 0.8 * rnd();
    let d = 'M0 ' + H.toFixed(1) + ' L0 ' + y0.toFixed(1);
    for (let k = 0; k <= n; k++) {
      const x = k * W / n;
      const v = sig.length ? sig[start + Math.floor(k / n * (L - 1))] : 0;
      d += ' L' + x.toFixed(1) + ' ' + (y0 - amp * gain * Math.pow(v, 0.8)).toFixed(1);
    }
    d += ' L' + W.toFixed(1) + ' ' + H.toFixed(1) + 'Z';
    const o = (0.12 + 0.34 * i / lines).toFixed(2);
    paths += '<path d="' + d + '" fill="url(#hg)" stroke="rgba(255,255,255,' + o + ')" stroke-width="0.9"/>';
  }
  const rx = Math.min(W * 0.42, 620), ry = Math.min(H * 0.3, 190);
  heroSvg.setAttribute('viewBox', '0 0 ' + W + ' ' + H);
  heroSvg.innerHTML =
    '<defs>' +
    '<linearGradient id="hg" gradientUnits="userSpaceOnUse" x1="0" y1="' + H + '" x2="' + W + '" y2="0">' +
    '<stop offset="0" stop-color="#05143a"/><stop offset=".45" stop-color="#0b2e86"/><stop offset=".8" stop-color="#1a56db"/><stop offset="1" stop-color="#3b82f6"/></linearGradient>' +
    '<radialGradient id="hglow"><stop offset="0" stop-color="#93c5fd" stop-opacity=".32"/><stop offset="1" stop-color="#93c5fd" stop-opacity="0"/></radialGradient>' +
    '<radialGradient id="hf"><stop offset="0" stop-color="#1a1a1a"/><stop offset=".55" stop-color="#262626"/><stop offset="1" stop-color="#fff"/></radialGradient>' +
    '<mask id="hm" maskUnits="userSpaceOnUse" x="0" y="0" width="' + W + '" height="' + H + '"><rect width="' + W + '" height="' + H + '" fill="#fff"/>' +
    '<ellipse cx="' + W / 2 + '" cy="' + H / 2 + '" rx="' + rx + '" ry="' + ry + '" fill="url(#hf)"/></mask>' +
    '</defs>' +
    '<rect width="' + W + '" height="' + H + '" fill="url(#hg)"/>' +
    '<g mask="url(#hm)">' + paths + '</g>' +
    '<ellipse cx="' + W / 2 + '" cy="' + H / 2 + '" rx="' + rx * 1.1 + '" ry="' + ry * 1.5 + '" fill="url(#hglow)"/>';
}
const heroObserver = new ResizeObserver(drawHero);
heroObserver.observe(heroSvg);

// ---------------------------------------------------------------------------------------
// One real alert, second by second (Technical overview)
// ---------------------------------------------------------------------------------------
const svg = document.getElementById('trace-svg');
if (T && svg) {
  const acc = T.acc_g;
  const N = acc.length;
  const t0 = (T.first_ms - T.t0_ms) / 1000;
  const DUR = 34;
  const tAt = i => t0 + i / T.hz;
  const STATES = ['Monitoring', 'Candidate', 'Alert', 'Cooldown'];
  const COLOR = { Monitoring: 'var(--mon)', Candidate: 'var(--cand)', Alert: 'var(--alert)', Cooldown: 'var(--cool)' };
  const evT = T.event[0], evMsg = T.event[1];
  const onset = T.onset_s;
  const calmT = (T.states.find(s => s[0] > evT && s[1] === 'Monitoring') || [DUR])[0];
  const aMax = Math.ceil(Math.max(...acc) / 2) * 2;

  // State segments [from, to, name]
  const segs = [];
  T.states.forEach((s, i) => {
    const from = i === 0 ? 0 : s[0];
    if (segs.length && segs[segs.length - 1][2] === s[1]) return;
    if (segs.length) segs[segs.length - 1][1] = from;
    segs.push([from, DUR, s[1]]);
  });
  // What the phone has last received at time t (state changes, then the event).
  const msgs = [];
  let prev = null;
  for (const s of T.states) {
    if (s[1] !== prev) {
      msgs.push([prev === null ? 0 : s[0], 'S,' + STATES.indexOf(s[1])]);
      if (s[1] === 'Alert') msgs.push([s[0], evMsg]);
      prev = s[1];
    }
  }
  const stateAt = t => { let s = T.states[0]; for (const x of T.states) if (x[0] <= t) s = x; return s; };
  const msgAt = t => { let m = msgs[0][1]; for (const x of msgs) if (x[0] <= t) m = x[1]; return m; };
  const idxAt = t => Math.max(0, Math.min(N - 1, Math.round((t - t0) * T.hz)));

  const ro = {
    time: document.getElementById('ro-time'), state: document.getElementById('ro-state'),
    score: document.getElementById('ro-score'), acc: document.getElementById('ro-acc'),
    phone: document.getElementById('ro-phone'),
  };
  let cur = evT;
  let geo = null;

  function draw() {
    const W = svg.clientWidth, H = svg.clientHeight;
    if (!W || !H) return;
    const narrow = W < 560;
    const m = { l: 40, r: 10, t: 30, b: 24 };
    const pw = W - m.l - m.r;
    const band = 24, gap = 22;
    const inner = H - m.t - m.b - band - 2 * gap;
    const scH = Math.max(56, inner * 0.3);
    const aH = inner - scH;
    const aTop = m.t, aBot = aTop + aH, sTop = aBot + gap, sBot = sTop + scH, bTop = sBot + gap, bBot = bTop + band;
    const x = t => m.l + Math.max(0, Math.min(DUR, t)) / DUR * pw;
    const yA = v => aBot - v / aMax * aH;
    const yS = v => sBot - v / 100 * scH;
    geo = { x, yA, yS, aTop, bBot, m, pw };

    let s = '';
    // gridlines and y labels
    for (const v of [0, aMax / 2, aMax]) {
      s += '<line x1="' + m.l + '" x2="' + (W - m.r) + '" y1="' + yA(v) + '" y2="' + yA(v) + '" stroke="var(--line)"/>';
      s += '<text x="' + (m.l - 8) + '" y="' + (yA(v) + 4) + '" text-anchor="end">' + v + (v === aMax ? ' g' : '') + '</text>';
    }
    s += '<line x1="' + m.l + '" x2="' + (W - m.r) + '" y1="' + sBot + '" y2="' + sBot + '" stroke="var(--line)"/>';
    s += '<text x="' + (m.l - 8) + '" y="' + (sBot + 4) + '" text-anchor="end">0</text>';
    s += '<text x="' + (m.l - 8) + '" y="' + (sTop + 4) + '" text-anchor="end">100</text>';
    s += '<line x1="' + m.l + '" x2="' + (W - m.r) + '" y1="' + yS(70) + '" y2="' + yS(70) + '" stroke="var(--muted)" stroke-dasharray="4 4"/>';
    if (narrow) s += '<text x="' + (m.l - 8) + '" y="' + (yS(70) + 4) + '" text-anchor="end">70</text>';
    else s += '<text x="' + (W - m.r) + '" y="' + (yS(70) - 6) + '" text-anchor="end">threshold 70</text>';

    // acceleration trace
    let d = '';
    for (let i = 0; i < N; i++) d += (i ? 'L' : 'M') + x(tAt(i)).toFixed(1) + ' ' + yA(acc[i]).toFixed(1);
    s += '<path d="' + d + '" fill="none" stroke="var(--blue)" stroke-width="1.2" stroke-linejoin="round"/>';

    // score, stepped
    let sd = '', sa = '';
    T.states.forEach((st, i) => {
      const xa = x(i === 0 ? 0 : st[0]);
      const xb = x(i + 1 < T.states.length ? T.states[i + 1][0] : DUR);
      sd += (i ? 'L' : 'M') + xa.toFixed(1) + ' ' + yS(st[2]).toFixed(1) + 'L' + xb.toFixed(1) + ' ' + yS(st[2]).toFixed(1);
    });
    sa = sd + 'L' + x(DUR) + ' ' + sBot + 'L' + x(0) + ' ' + sBot + 'Z';
    s += '<path d="' + sa + '" fill="color-mix(in srgb, var(--ink) 8%, transparent)"/>';
    s += '<path d="' + sd + '" fill="none" stroke="var(--ink)" stroke-width="1.6"/>';

    // state band
    for (const g of segs) {
      const xa = x(g[0]), xb = x(g[1]);
      s += '<rect x="' + xa + '" y="' + bTop + '" width="' + Math.max(0, xb - xa - 1) + '" height="' + band + '" rx="3" fill="' + COLOR[g[2]] + '"/>';
      const label = g[2];
      if (xb - xa > label.length * 7.6 + 12) {
        s += '<text x="' + (xa + 6) + '" y="' + (bTop + 16) + '" style="fill:' + (g[2] === 'Alert' ? '#fff' : 'var(--ink)') + ';stroke:none">' + label + '</text>';
      }
    }

    // markers: shaking starts, alert, calm again
    const mark = (t, color, text, anchor, cls) => {
      const xx = x(t);
      s += '<line x1="' + xx + '" x2="' + xx + '" y1="' + (aTop - 8) + '" y2="' + bBot + '" stroke="' + color + '" stroke-width="' + (cls === 'hot' ? 2 : 1) + '"' + (cls === 'hot' ? '' : ' stroke-dasharray="3 3"') + '/>';
      s += '<text class="' + (cls || '') + '" x="' + (xx + (anchor === 'end' ? -6 : 6)) + '" y="' + (aTop - 12) + '" text-anchor="' + anchor + '">' + text + '</text>';
    };
    mark(onset, 'var(--muted)', narrow ? 'shaking' : 'shaking starts', 'end');
    mark(evT, 'var(--alert)', narrow ? 'alert' : 'alert sent, ' + (evT - onset).toFixed(1) + ' s later', 'start', 'hot');
    mark(calmT, 'var(--muted)', narrow ? 'calm' : 'monitoring again', 'end');

    // lane titles last, so their outline masks the lines behind them; on a phone they go
    // to the right, where the recording is calm and the cursor doesn't start
    const tx = narrow ? W - m.r : m.l + 8, ta = narrow ? 'end' : 'start';
    s += '<text class="strong" x="' + tx + '" y="' + (aTop + 4) + '" text-anchor="' + ta + '">Acceleration</text>';
    s += '<text class="strong" x="' + tx + '" y="' + (sTop + 4) + '" text-anchor="' + ta + '">' + (narrow ? 'Score' : 'Detector score') + '</text>';
    // time axis
    const step = narrow ? 10 : 5;
    for (let t = 0; t <= DUR; t += step) {
      s += '<text x="' + x(t) + '" y="' + (bBot + 18) + '" text-anchor="' + (t === 0 ? 'start' : 'middle') + '">' + t + (t === 0 ? ' s' : '') + '</text>';
    }
    // cursor
    s += '<g id="cursor"><line id="cur-line" y1="' + (aTop - 4) + '" y2="' + bBot + '" stroke="var(--ink)" stroke-width="1.5"/>' +
      '<circle id="cur-a" r="4.5" fill="var(--panel)" stroke="var(--blue)" stroke-width="2"/>' +
      '<circle id="cur-s" r="4.5" fill="var(--panel)" stroke="var(--ink)" stroke-width="2"/></g>';
    svg.setAttribute('viewBox', '0 0 ' + W + ' ' + H);
    svg.innerHTML = s;
    setCursor(cur);
  }

  function setCursor(t) {
    cur = Math.max(0, Math.min(DUR, t));
    const st = stateAt(cur);
    const a = acc[idxAt(cur)];
    ro.time.textContent = cur.toFixed(1) + ' s';
    ro.state.textContent = st[1];
    ro.state.style.color = st[1] === 'Alert' ? 'var(--alert)' : '';
    ro.score.textContent = st[2];
    ro.acc.textContent = a.toFixed(1) + ' g';
    ro.phone.textContent = msgAt(cur);
    ro.phone.style.color = ro.phone.textContent.startsWith('E,') ? 'var(--alert)' : '';
    if (!geo) return;
    const xx = geo.x(cur);
    const line = svg.querySelector('#cur-line');
    if (!line) return;
    line.setAttribute('x1', xx); line.setAttribute('x2', xx);
    const ca = svg.querySelector('#cur-a'), cs = svg.querySelector('#cur-s');
    ca.setAttribute('cx', xx); ca.setAttribute('cy', geo.yA(a));
    cs.setAttribute('cx', xx); cs.setAttribute('cy', geo.yS(st[2]));
  }

  const traceObserver = new ResizeObserver(draw);
  traceObserver.observe(svg);

  // Dragging, hovering and keys move the cursor.
  let dragging = false;
  const fromEvent = e => {
    if (!geo) return;
    const r = svg.getBoundingClientRect();
    setCursor((e.clientX - r.left - geo.m.l) / geo.pw * DUR);
  };
  svg.addEventListener('pointerdown', e => { stop(); dragging = true; svg.setPointerCapture(e.pointerId); fromEvent(e); });
  svg.addEventListener('pointermove', e => { if (dragging || (e.pointerType === 'mouse' && !playing)) fromEvent(e); });
  svg.addEventListener('pointerup', () => { dragging = false; });
  svg.addEventListener('pointercancel', () => { dragging = false; });
  svg.addEventListener('keydown', e => {
    const k = { ArrowLeft: -0.5, ArrowRight: 0.5 }[e.key];
    if (k) { e.preventDefault(); stop(); setCursor(cur + k); }
    else if (e.key === 'Home') { e.preventDefault(); stop(); setCursor(0); }
    else if (e.key === 'End') { e.preventDefault(); stop(); setCursor(DUR); }
  });

  // Replay at 3x
  const btn = document.getElementById('replay');
  const btnLabel = btn.querySelector('span');
  let playing = false, last = 0, raf = 0;
  function frame(now) {
    if (!playing) return;
    const dt = Math.min(0.1, (now - last) / 1000);
    last = now;
    setCursor(cur + dt * 3);
    if (cur >= DUR) { stop(); return; }
    raf = requestAnimationFrame(frame);
  }
  function stop() {
    playing = false;
    cancelAnimationFrame(raf);
    btnLabel.textContent = 'Replay at 3× speed';
  }
  btn.addEventListener('click', () => {
    if (playing) { stop(); return; }
    if (reduceMotion) { setCursor(evT); return; }
    playing = true;
    btnLabel.textContent = 'Pause';
    if (cur >= DUR - 0.05 || cur === evT) setCursor(0);
    last = performance.now();
    raf = requestAnimationFrame(frame);
  });
}
}
