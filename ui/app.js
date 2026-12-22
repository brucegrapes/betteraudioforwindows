'use strict';
/* SurroundSwitch dashboard. Talks only to the local SurroundSwitch process (same origin + token). */

const token = new URLSearchParams(location.search).get('t') || '';
const CH = [
  { id: 'FL', name: 'Front L', grp: 'front' }, { id: 'FR', name: 'Front R', grp: 'front' },
  { id: 'C', name: 'Centre', grp: 'center' }, { id: 'LFE', name: 'Sub', grp: 'lfe' },
  { id: 'RL', name: 'Rear L', grp: 'rear' }, { id: 'RR', name: 'Rear R', grp: 'rear' },
];
const MODES = ['Off', 'Auto', 'Always'];
const GROUPS = [
  { id: 'centre', title: 'Centre & dialogue', params: ['center', 'focus', 'dialog'] },
  { id: 'surround', title: 'Surround', params: ['surround', 'sdelay', 'shicut', 'matrix', 'wrap', 'space'] },
  { id: 'bass', title: 'Subwoofer & bass', params: ['lfe', 'xover', 'bass', 'bassf', 'punch', 'redirect'] },
  { id: 'output', title: 'Output', params: ['master', 'front', 'night'] },
];
const FULL_ONLY = new Set(['front', 'center', 'focus', 'dialog', 'wrap', 'sdelay', 'redirect']);
const OFF_AT_MIN = new Set(['center', 'surround', 'lfe']);

let meta = null, state = null, appInfo = null, metersMsg = null;
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; };
const svgEl = (tag, attrs = {}) => { const e = document.createElementNS('http://www.w3.org/2000/svg', tag); for (const k in attrs) e.setAttribute(k, attrs[k]); return e; };
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const dbFrac = (db, floor = -60) => clamp((db - floor) / -floor, 0, 1);

// ---------------------------------------------------------------------------------------------
// commands
// ---------------------------------------------------------------------------------------------
async function api(op, params = {}) {
  try {
    const body = new URLSearchParams({ op, ...params });
    const r = await fetch(`/api/cmd?t=${encodeURIComponent(token)}`, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
    if (!r.ok) toast('Command failed');
  } catch { toast('SurroundSwitch is not responding'); }
}
let toastTimer = 0;
function toast(msg) {
  const t = $('#toast'); t.textContent = msg; t.classList.add('show');
  clearTimeout(toastTimer); toastTimer = setTimeout(() => t.classList.remove('show'), 2200);
}

// ---------------------------------------------------------------------------------------------
// theme: system accent for selection/focus, kept at >= 3:1 against the background
// ---------------------------------------------------------------------------------------------
function lum(hex) {
  const v = hex.replace('#', ''); const c = [0, 2, 4].map(i => parseInt(v.substr(i, 2), 16) / 255).map(x => x <= 0.03928 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4);
  return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
}
const contrast = (a, b) => { const la = lum(a), lb = lum(b); return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05); };
function hexA(hex, a) { const v = hex.replace('#', ''); return `rgba(${parseInt(v.substr(0, 2), 16)}, ${parseInt(v.substr(2, 2), 16)}, ${parseInt(v.substr(4, 2), 16)}, ${a})`; }

function applyTheme(a) {
  const dark = a.dark !== false;
  document.documentElement.dataset.theme = dark ? 'dark' : 'light';
  const bg = dark ? '#1b1b1d' : '#f3f3f3';
  const cands = dark ? [a.accentLight2, a.accentLight3, a.accentLight1] : [a.accentDark1, a.accentDark2, a.accent];
  let acc = cands.find(c => c && contrast(c, bg) >= 3) || (dark ? '#60cdff' : '#005fb8');
  const root = document.documentElement.style;
  root.setProperty('--accent', acc);
  root.setProperty('--accent-tint', hexA(acc, dark ? 0.16 : 0.13));
  root.setProperty('--on-accent', lum(acc) > 0.35 ? '#000' : '#fff');
  colors = null; // re-read category colours
}
let colors = null;
function catColors() {
  if (colors) return colors;
  const cs = getComputedStyle(document.documentElement);
  colors = { front: cs.getPropertyValue('--c-front').trim(), center: cs.getPropertyValue('--c-center').trim(), lfe: cs.getPropertyValue('--c-lfe').trim(), rear: cs.getPropertyValue('--c-rear').trim(),
    grid: cs.getPropertyValue('--grid').trim(), text3: cs.getPropertyValue('--text-3').trim(), text: cs.getPropertyValue('--text').trim() };
  return colors;
}
const chColor = i => catColors()[CH[i].grp];

// ---------------------------------------------------------------------------------------------
// pages + keyboard (Ctrl+1..4, Ctrl+Tab, Ctrl+F)
// ---------------------------------------------------------------------------------------------
const PAGES = ['live', 'sound', 'apps', 'setup'];
let page = 'live';
function setPage(p) {
  page = p;
  $$('.rail-btn').forEach(b => b.setAttribute('aria-selected', b.dataset.page === p ? 'true' : 'false'));
  $$('.page').forEach(pg => pg.classList.toggle('active', pg.id === 'page-' + p));
  $('.main').scrollTop = 0;
  requestAnimationFrame(sizeCanvases);
}
$$('.rail-btn').forEach(b => b.addEventListener('click', () => setPage(b.dataset.page)));
$('.rail').addEventListener('keydown', e => {
  if (e.key !== 'ArrowDown' && e.key !== 'ArrowUp') return;
  const btns = $$('.rail-btn'); const i = btns.indexOf(document.activeElement); if (i < 0) return;
  const n = btns[(i + (e.key === 'ArrowDown' ? 1 : btns.length - 1)) % btns.length]; n.focus(); setPage(n.dataset.page); e.preventDefault();
});
document.addEventListener('keydown', e => {
  if (e.ctrlKey && !e.altKey && e.key >= '1' && e.key <= '4') { setPage(PAGES[+e.key - 1]); e.preventDefault(); }
  else if (e.ctrlKey && e.key === 'Tab') { const i = PAGES.indexOf(page); setPage(PAGES[(i + (e.shiftKey ? PAGES.length - 1 : 1)) % PAGES.length]); e.preventDefault(); }
  else if (e.ctrlKey && (e.key === 'f' || e.key === 'F')) { setPage('apps'); $('#appSearch').focus(); e.preventDefault(); }
});

// ---------------------------------------------------------------------------------------------
// top bar: mode + A/B
// ---------------------------------------------------------------------------------------------
$$('#modeSeg button').forEach(b => b.addEventListener('click', () => { api('mode', { v: b.dataset.mode }); toast(`Upmix: ${MODES[b.dataset.mode]}`); }));
(function abButton() {
  const b = $('#abBtn'); let on = false;
  const set = v => { if (v === on) return; on = v; b.classList.toggle('pressed', v); api('bypass', { v: v ? 1 : 0 }); };
  b.addEventListener('pointerdown', e => { b.setPointerCapture(e.pointerId); set(true); });
  ['pointerup', 'pointercancel', 'lostpointercapture', 'blur'].forEach(ev => b.addEventListener(ev, () => set(false)));
  b.addEventListener('keydown', e => { if (e.key === ' ' || e.key === 'Enter') { set(true); e.preventDefault(); } });
  b.addEventListener('keyup', e => { if (e.key === ' ' || e.key === 'Enter') set(false); });
})();

// ---------------------------------------------------------------------------------------------
// room (speaker map)
// ---------------------------------------------------------------------------------------------
const room = { spk: [] };
function buildRoom() {
  const svg = $('#room'); svg.textContent = '';
  const cx = 210, cy = 180;
  svg.appendChild(svgEl('rect', { class: 'floor', x: 14, y: 10, width: 392, height: 310, rx: 14 }));
  [60, 110].forEach(r => svg.appendChild(svgEl('ellipse', { class: 'arc', cx, cy, rx: r * 1.35, ry: r })));
  // listener
  const lg = svgEl('g', { transform: `translate(${cx},${cy})` });
  lg.appendChild(svgEl('circle', { class: 'listener', r: 9 }));
  lg.appendChild(svgEl('path', { class: 'listener', d: 'M-14 22 a14 12 0 0 1 28 0 z' }));
  svg.appendChild(lg);
  const t = svgEl('text', { class: 'val', x: cx, y: cy + 42 }); t.textContent = 'you'; svg.appendChild(t);
  const pos = [
    { x: cx - 128, y: 64 }, { x: cx + 128, y: 64 }, { x: cx, y: 44 }, { x: cx + 70, y: 40 },
    { x: cx - 160, y: 268 }, { x: cx + 160, y: 268 },
  ];
  pos.forEach((p, i) => {
    const color = chColor(i);
    const g = svgEl('g', { class: 'spk', transform: `translate(${p.x},${p.y})`, tabindex: 0, role: 'button', 'aria-label': `${CH[i].name}: play test sound` });
    const defs = svgEl('radialGradient', { id: `glow${i}` });
    defs.appendChild(svgEl('stop', { offset: '0', 'stop-color': color, 'stop-opacity': '0.75' }));
    defs.appendChild(svgEl('stop', { offset: '1', 'stop-color': color, 'stop-opacity': '0' }));
    g.appendChild(defs);
    const glow = svgEl('circle', { class: 'glow', r: 46, fill: `url(#glow${i})` });
    g.appendChild(glow);
    const isSub = i === 3;
    const body = isSub ? svgEl('rect', { class: 'body', x: -17, y: -15, width: 34, height: 30, rx: 6, stroke: color })
                       : svgEl('rect', { class: 'body', x: -13, y: -17, width: 26, height: 34, rx: 6, stroke: color });
    g.appendChild(body);
    const coneR = isSub ? 9 : 7;
    g.appendChild(svgEl('circle', { class: 'cone', r: coneR, cy: isSub ? 0 : 3, stroke: color }));
    if (!isSub) g.appendChild(svgEl('circle', { class: 'cone', r: 2.2, cy: -10, stroke: color }));
    const ours = svgEl('circle', { class: 'ours', r: 24, stroke: color, 'stroke-dasharray': '0 151', transform: 'rotate(-90)' });
    g.appendChild(ours);
    const lbl = svgEl('text', { class: 'lbl', y: isSub ? 31 : 34 }); lbl.textContent = CH[i].name; g.appendChild(lbl);
    const val = svgEl('text', { class: 'val', y: isSub ? 45 : 48 }); val.textContent = '–'; g.appendChild(val);
    const test = () => { api('test', { ch: i }); g.classList.add('testing'); setTimeout(() => g.classList.remove('testing'), 2000); toast(`Test sound: ${CH[i].name}`); };
    g.addEventListener('click', test);
    g.addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { test(); e.preventDefault(); } });
    svg.appendChild(g);
    room.spk.push({ glow, ours, val });
  });
}

// ---------------------------------------------------------------------------------------------
// meters
// ---------------------------------------------------------------------------------------------
const meterEls = [];
function buildMeters() {
  const m = $('#meters'); m.textContent = '';
  const scale = el('div', 'scale');
  [0, -12, -24, -36, -48, -60].forEach(d => { const s = el('span', null, d === 0 ? '0' : String(d)); s.style.setProperty('top', `${(-d / 60) * 100}%`); scale.appendChild(s); });
  m.appendChild(scale);
  CH.forEach((c, i) => {
    const wrap = el('div', 'meter');
    const track = el('div', 'meter-track');
    [-12, -24, -36, -48].forEach(d => { const t = el('div', 'tick'); t.style.setProperty('top', `${(-d / 60) * 100}%`); track.appendChild(t); });
    const fill = el('div', 'meter-fill'); fill.style.setProperty('background', `linear-gradient(to top, ${hexA(chColor(i), 0.55)}, ${chColor(i)})`);
    const ours = el('div', 'meter-ours'); const peak = el('div', 'meter-peak');
    track.append(fill, ours, peak);
    const name = el('div', 'meter-name', c.id); name.style.setProperty('color', chColor(i));
    const val = el('div', 'meter-val', '–');
    wrap.append(track, name, val);
    m.appendChild(wrap);
    meterEls.push({ wrap, fill, ours, peak, val, track });
  });
}

// ---------------------------------------------------------------------------------------------
// spectrum + history canvases
// ---------------------------------------------------------------------------------------------
const specOn = [true, true, true, true, true, true];
function buildChips() {
  const box = $('#specChips'); box.textContent = '';
  CH.forEach((c, i) => {
    const b = el('button', 'chip'); b.setAttribute('aria-pressed', 'true');
    const dot = el('i'); dot.style.setProperty('background', chColor(i));
    b.append(dot, document.createTextNode(c.id));
    b.addEventListener('click', () => { specOn[i] = !specOn[i]; b.setAttribute('aria-pressed', String(specOn[i])); });
    box.appendChild(b);
  });
}
function sizeCanvases() {
  const dpr = window.devicePixelRatio || 1;
  ['#spectrum', '#history'].forEach(sel => {
    const c = $(sel); const w = c.clientWidth; const h = +c.getAttribute('height');
    if (!w) return;
    c.width = Math.round(w * dpr); c.height = Math.round(h * dpr); c.style.setProperty('height', h + 'px');
    c.getContext('2d').setTransform(dpr, 0, 0, dpr, 0, 0);
  });
}
window.addEventListener('resize', sizeCanvases);

const disp = { rms: Array(6).fill(-120), ours: Array(6).fill(-120), pk: Array(6).fill(-120), hold: Array(6).fill(-120), holdT: Array(6).fill(0), sp: null };
const history = []; // {t, v:[front, centre, lfe, rear]}
let outPeakHold = -120, outPeakT = 0;

function drawSpectrum(now) {
  const c = $('#spectrum'); const ctx = c.getContext('2d'); const W = c.clientWidth, H = +c.getAttribute('height');
  if (!W || !meta) return;
  const col = catColors();
  ctx.clearRect(0, 0, W, H);
  const L = 38, R = 8, T = 8, B = 22, w = W - L - R, h = H - T - B;
  const fx = f => L + (Math.log(f / 25) / Math.log(20000 / 25)) * w;
  const dy = d => T + (clamp(-d, 0, 96) / 96) * h;
  ctx.font = '11px "Segoe UI Variable Text", "Segoe UI", sans-serif'; ctx.fillStyle = col.text3; ctx.strokeStyle = col.grid; ctx.lineWidth = 1;
  [[50, '50'], [100, '100'], [200, '200'], [500, '500'], [1000, '1k'], [2000, '2k'], [5000, '5k'], [10000, '10k'], [20000, '20k']].forEach(([f, s]) => {
    const x = Math.round(fx(f)) + 0.5; ctx.beginPath(); ctx.moveTo(x, T); ctx.lineTo(x, T + h); ctx.stroke(); ctx.textAlign = 'center'; ctx.fillText(s, x, H - 6);
  });
  [0, -24, -48, -72, -96].forEach(d => { const y = Math.round(dy(d)) + 0.5; ctx.beginPath(); ctx.moveTo(L, y); ctx.lineTo(L + w, y); ctx.stroke(); ctx.textAlign = 'right'; ctx.fillText(`${d}`, L - 6, y + 4); });
  if (!disp.sp) return;
  const bands = meta.bands, nb = bands.length;
  for (let ch = 0; ch < 6; ch++) {
    if (!specOn[ch]) continue;
    const color = chColor(ch);
    ctx.beginPath();
    for (let b = 0; b < nb; b++) { const x = fx(bands[b]), y = dy(disp.sp[ch * nb + b]); if (b === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y); }
    ctx.strokeStyle = color; ctx.lineWidth = 1.6; ctx.stroke();
    ctx.lineTo(fx(bands[nb - 1]), T + h); ctx.lineTo(fx(bands[0]), T + h); ctx.closePath();
    ctx.fillStyle = hexA(color, 0.10); ctx.fill();
  }
}

function drawHistory(now) {
  const c = $('#history'); const ctx = c.getContext('2d'); const W = c.clientWidth, H = +c.getAttribute('height');
  if (!W) return;
  const col = catColors();
  ctx.clearRect(0, 0, W, H);
  const L = 38, R = 8, T = 6, B = 18, w = W - L - R, h = H - T - B, span = 30000;
  const dy = d => T + (1 - dbFrac(d)) * h;
  ctx.font = '11px "Segoe UI Variable Text", "Segoe UI", sans-serif'; ctx.fillStyle = col.text3; ctx.strokeStyle = col.grid; ctx.lineWidth = 1;
  [0, -20, -40, -60].forEach(d => { const y = Math.round(dy(d)) + 0.5; ctx.beginPath(); ctx.moveTo(L, y); ctx.lineTo(L + w, y); ctx.stroke(); ctx.textAlign = 'right'; ctx.fillText(`${d}`, L - 6, y + 4); });
  ctx.textAlign = 'center';
  [-30, -20, -10, 0].forEach(s => { const x = L + w + (s * 1000 / span) * w; ctx.fillText(s === 0 ? 'now' : `${s}s`, clamp(x, L + 12, L + w - 12), H - 4); });
  while (history.length && now - history[0].t > span + 1000) history.shift();
  const groups = ['front', 'center', 'lfe', 'rear'];
  groups.forEach((g, gi) => {
    ctx.beginPath(); let started = false;
    for (const p of history) {
      const x = L + w - ((now - p.t) / span) * w; if (x < L) continue;   // scrolls by sample time
      const y = dy(p.v[gi]);
      if (!started) { ctx.moveTo(x, y); started = true; } else ctx.lineTo(x, y);
    }
    ctx.strokeStyle = col[g]; ctx.lineWidth = 1.6; ctx.stroke();
  });
}

// ---------------------------------------------------------------------------------------------
// animation loop: meters rise instantly, fall at 24 dB/s, peak hold 1.5 s
// ---------------------------------------------------------------------------------------------
let lastFrame = performance.now();
function frame(now) {
  const dt = Math.min(0.1, (now - lastFrame) / 1000); lastFrame = now;
  const m = metersMsg;
  if (m) {
    for (let i = 0; i < 6; i++) {
      disp.rms[i] = m.rms[i] > disp.rms[i] ? m.rms[i] : Math.max(m.rms[i], disp.rms[i] - 24 * dt);
      disp.ours[i] = m.ours[i] > disp.ours[i] ? m.ours[i] : Math.max(m.ours[i], disp.ours[i] - 24 * dt);
      if (m.pk[i] >= disp.hold[i] || now - disp.holdT[i] > 1500) { disp.hold[i] = Math.max(m.pk[i], disp.hold[i] - 30 * dt); if (m.pk[i] >= disp.hold[i]) disp.holdT[i] = now; }
    }
    if (m.sp) {
      if (!disp.sp || disp.sp.length !== m.sp.length) disp.sp = m.sp.slice();
      for (let k = 0; k < m.sp.length; k++) disp.sp[k] = m.sp[k] > disp.sp[k] ? m.sp[k] : Math.max(m.sp[k], disp.sp[k] - 40 * dt);
    }
  }
  if (page === 'live') {
    for (let i = 0; i < 6; i++) {
      const me = meterEls[i]; if (!me) continue;
      me.fill.style.setProperty('transform', `scaleY(${dbFrac(disp.rms[i])})`);
      me.ours.style.setProperty('transform', `scaleY(${dbFrac(disp.ours[i])})`);
      me.peak.style.setProperty('bottom', `calc(${dbFrac(disp.hold[i]) * 100}% - 2px)`);
      me.wrap.classList.toggle('clip', disp.hold[i] > -0.5);
      me.val.textContent = disp.rms[i] > -90 ? disp.rms[i].toFixed(1) : '–';
      const s = room.spk[i];
      if (s) {
        const f = dbFrac(disp.rms[i], -54);
        s.glow.style.setProperty('opacity', (f * 0.95).toFixed(3));
        s.glow.setAttribute('r', (26 + 26 * f).toFixed(1));
        const of = dbFrac(disp.ours[i], -54); const circ = 150.8;
        s.ours.setAttribute('stroke-dasharray', `${(of * circ).toFixed(1)} ${circ}`);
        s.val.textContent = disp.rms[i] > -90 ? `${disp.rms[i].toFixed(0)} dB` : 'silent';
      }
    }
    drawSpectrum(now); drawHistory(now);
  }
  requestAnimationFrame(frame);
}

// ---------------------------------------------------------------------------------------------
// presets + parameters
// ---------------------------------------------------------------------------------------------
const paramEls = {};
let dragging = null;
function fmtParam(p, v) {
  if (OFF_AT_MIN.has(p.id) && v <= p.min + 0.01) return 'Off';
  if (p.id === 'redirect') return v >= 0.5 ? 'On' : 'Off';
  if (p.unit === 'dB') return `${v > 0 ? '+' : v < 0 ? '−' : ''}${Math.abs(v).toFixed(p.step < 1 ? 1 : 0)} dB`;
  if (p.unit === 'kHz') return `${v.toFixed(1)} kHz`;
  if (p.unit === '%') return `${Math.round(v)} %`;
  return `${Math.round(v)} ${p.unit}`;
}
function buildPresets() {
  const box = $('#presets'); box.textContent = '';
  meta.presets.forEach(p => {
    const b = el('button', 'preset'); b.setAttribute('role', 'radio'); b.dataset.id = p.id; b.setAttribute('aria-checked', 'false');
    b.append(el('div', 'p-name', p.name), el('div', 'p-basis', p.basis), el('div', 'p-desc', p.desc));
    b.addEventListener('click', () => { api('preset', { id: p.id }); toast(`Preset: ${p.name}`); });
    box.appendChild(b);
  });
  $('#resetPreset').addEventListener('click', () => { if (state) api('preset', { id: state.preset }); });
}
function buildParams() {
  const box = $('#paramGroups'); box.textContent = '';
  const byId = {}; meta.params.forEach((p, i) => { byId[p.id] = { ...p, index: i }; });
  GROUPS.forEach(g => {
    const card = el('section', 'card'); const head = el('div', 'card-head'); head.appendChild(el('h2', null, g.title)); card.appendChild(head);
    g.params.forEach(id => {
      const p = byId[id]; if (!p) return;
      const row = el('div', 'param'); const top = el('div', 'param-top');
      const lab = el('label', 'param-label', p.label); lab.htmlFor = 'p_' + id;
      const val = el('span', 'slider-val', '');
      top.append(lab, val); row.appendChild(top);
      let input;
      if (id === 'redirect') {
        input = el('button', 'toggle'); input.id = 'p_' + id; input.setAttribute('role', 'switch'); input.setAttribute('aria-checked', 'false'); input.appendChild(el('span'));
        input.addEventListener('click', () => { const on = input.getAttribute('aria-checked') !== 'true'; input.setAttribute('aria-checked', String(on)); api('param', { id: p.index, v: on ? 1 : 0 }); });
        top.insertBefore(input, val); val.remove();
      } else {
        input = el('input'); input.type = 'range'; input.id = 'p_' + id; input.min = p.min; input.max = p.max; input.step = p.step;
        let timer = 0, pending = null;
        const send = () => { if (pending != null) { api('param', { id: p.index, v: pending }); pending = null; } timer = 0; };
        input.addEventListener('input', () => {
          const v = +input.value; val.textContent = fmtParam(p, v); setFill(input, p);
          pending = v; if (!timer) timer = setTimeout(send, 40);
        });
        input.addEventListener('pointerdown', () => { dragging = id; });
        input.addEventListener('pointerup', () => { setTimeout(() => { if (dragging === id) dragging = null; }, 400); });
        input.addEventListener('dblclick', () => { input.value = p.def; input.dispatchEvent(new Event('input')); });
        row.appendChild(input);
      }
      row.appendChild(el('div', 'param-help', p.help + (FULL_ONLY.has(id) && !p.help.includes('Full mode') ? ' (Full mode)' : '')));
      card.appendChild(row);
      paramEls[id] = { p, input, val, row };
    });
    box.appendChild(card);
  });
}
function setFill(input, p) { input.style.setProperty('--fill', `${((+input.value - p.min) / (p.max - p.min)) * 100}%`); }

// ---------------------------------------------------------------------------------------------
// apps table: rows keep their positions while the pointer is over the list
// ---------------------------------------------------------------------------------------------
const rowEls = new Map();
let hoverHold = false, selectedKey = null;
$('#appTable').addEventListener('pointerenter', () => { hoverHold = true; });
$('#appTable').addEventListener('pointerleave', () => { hoverHold = false; if (state) renderApps(); });
$('#appSearch').addEventListener('input', () => state && renderApps());

function makeRow(a) {
  const r = el('div', 'tr row'); r.setAttribute('role', 'row'); r.tabIndex = 0;
  const nameCell = el('div'); const nm = el('div', 'app-name'); const key = el('div', 'app-key'); nameCell.append(nm, key);
  const route = el('div'), content = el('div'), status = el('div');
  const lvl = el('div', 'lvl-cell'); const mini = el('div', 'mini'); const bar = el('i'); mini.appendChild(bar); const lv = el('span', 'num'); lvl.append(mini, lv);
  const rule = el('div', 'segmented small'); rule.setAttribute('role', 'radiogroup'); rule.setAttribute('aria-label', 'Upmix rule');
  [['0', 'Default'], ['1', 'On'], ['2', 'Off']].forEach(([v, t]) => {
    const b = el('button', null, t); b.setAttribute('role', 'radio'); b.dataset.v = v;
    b.addEventListener('click', e => { e.stopPropagation(); api('rule', { key: r.dataset.key, v }); });
    rule.appendChild(b);
  });
  r.append(nameCell, route, content, status, lvl, rule);
  r.addEventListener('click', () => { selectedKey = r.dataset.key; $$('#appRows .tr').forEach(x => x.classList.toggle('sel', x.dataset.key === selectedKey)); });
  r.addEventListener('keydown', e => {
    const rows = $$('#appRows .tr'); const i = rows.indexOf(r);
    if (e.key === 'ArrowDown' && rows[i + 1]) { rows[i + 1].focus(); e.preventDefault(); }
    if (e.key === 'ArrowUp' && rows[i - 1]) { rows[i - 1].focus(); e.preventDefault(); }
    if (e.key === 'Enter') r.click();
  });
  r._c = { nm, key, route, content, status, bar, lv, rule };
  return r;
}
function fillRow(r, a) {
  const c = r._c; r.dataset.key = a.key;
  c.nm.textContent = a.name; c.key.textContent = a.key;
  c.route.textContent = a.route === 'full' ? 'Full' : a.route === 'fill' ? 'Fill' : '–';
  c.content.textContent = '';
  const ct = { stereo: 'Stereo', multi: '5.1 / multi', silent: 'Silent', unknown: '–' }[a.content] || '–';
  const pill = el('span', 'pill' + (a.content === 'multi' ? ' multi' : ''), ct); c.content.appendChild(pill);
  c.status.textContent = '';
  c.status.appendChild(el('span', 'pill' + (a.upmixing ? ' on' : ''), a.status));
  c.bar.style.setProperty('width', `${dbFrac(a.level) * 100}%`);
  c.lv.textContent = a.level > -90 ? a.level.toFixed(0) : '–';
  $$('button', c.rule).forEach(b => {
    b.setAttribute('aria-checked', String(+b.dataset.v === a.rule));
    if (b.dataset.v === '0') b.title = a.media ? 'Default: upmix in Auto mode (media app)' : 'Default: upmix only in Always mode';
  });
  r.classList.toggle('idle', !a.active);
  r.classList.toggle('sel', a.key === selectedKey);
}
function renderApps() {
  const rowsBox = $('#appRows');
  const q = $('#appSearch').value.trim().toLowerCase();
  const list = state.apps.filter(a => !q || a.name.toLowerCase().includes(q) || a.key.includes(q));
  $('#appEmpty').hidden = state.apps.length > 0;
  const keep = new Set(list.map(a => a.key));
  if (hoverHold) {
    list.forEach(a => { let r = rowEls.get(a.key); if (!r) { r = makeRow(a); rowEls.set(a.key, r); rowsBox.appendChild(r); } fillRow(r, a); });
    return; // hold positions: no reorder / removal while hovering
  }
  for (const [k, r] of rowEls) if (!keep.has(k)) { r.remove(); rowEls.delete(k); }
  list.forEach(a => { let r = rowEls.get(a.key); if (!r) { r = makeRow(a); rowEls.set(a.key, r); } fillRow(r, a); rowsBox.appendChild(r); });
}

// ---------------------------------------------------------------------------------------------
// state rendering
// ---------------------------------------------------------------------------------------------
function renderState() {
  if (!state || !meta) return;
  $$('#modeSeg button').forEach(b => b.setAttribute('aria-checked', String(+b.dataset.mode === state.mode)));
  const pr = meta.presets.find(p => p.id === state.preset);
  $('#ovMode').textContent = MODES[state.mode];
  $('#ovPreset').textContent = (pr ? pr.name : 'Custom') + (state.edited ? '*' : '');
  $('#ovApps').textContent = state.apps.filter(a => a.upmixing).length;
  $('#ovCpu').textContent = state.engine.render ? state.engine.cpu.toFixed(1) : '0';
  $('#ovLat').textContent = state.engine.render && state.engine.latFill > 0 ? Math.round(state.engine.latFill) : '–';
  const t = state.target;
  $('#deviceLine').textContent = t ? `${t.name} · ${t.ch} channels · ${(t.rate / 1000).toFixed(t.rate % 1000 ? 1 : 0)} kHz${state.sink ? ` · Full-mode output: ${state.sink.name}` : ''}` : 'No 5.1 output found';
  const w = $('#warnings'); w.textContent = '';
  state.warnings.forEach(x => w.appendChild(el('div', 'warn', x)));

  $$('#presets .preset').forEach(b => b.setAttribute('aria-checked', String(b.dataset.id === state.preset)));
  $('#editedBadge').hidden = !state.edited;
  meta.params.forEach((p, i) => {
    const pe = paramEls[p.id]; if (!pe) return;
    const v = state.params[i];
    if (p.id === 'redirect') pe.input.setAttribute('aria-checked', String(v >= 0.5));
    else if (dragging !== p.id && document.activeElement !== pe.input) { pe.input.value = v; pe.val.textContent = fmtParam(p, v); setFill(pe.input, p); }
    else if (dragging !== p.id) { pe.val.textContent = fmtParam(p, +pe.input.value); }
  });
  renderApps();
  // setup
  const tsel = $('#targetSel'), ssel = $('#sinkSel');
  const optSig = JSON.stringify([state.devices.map(d => d.id + d.ch), state.targetAuto, state.sinkAuto, t && t.id, state.sink && state.sink.id]);
  if (tsel.dataset.sig !== optSig) {
    tsel.dataset.sig = optSig; tsel.textContent = ''; ssel.textContent = '';
    const o0 = el('option', null, 'Automatic (default or first 5.1 output)'); o0.value = ''; tsel.appendChild(o0);
    const s0 = el('option', null, 'Automatic (Steam Streaming Speakers)'); s0.value = ''; ssel.appendChild(s0);
    state.devices.forEach(d => {
      const o = el('option', null, `${d.name} (${d.ch} ch${d.def ? ', default' : ''})`); o.value = d.id; tsel.appendChild(o);
      if (!t || d.id !== t.id) { const s = el('option', null, `${d.name}`); s.value = d.id; ssel.appendChild(s); }
    });
    tsel.value = state.targetAuto ? '' : (t ? t.id : '');
    ssel.value = state.sinkAuto ? '' : (state.sink ? state.sink.id : '');
  }
  $('#sinkName').textContent = state.sink ? state.sink.name : 'a silent output (e.g. Steam Streaming Speakers)';
  const e = state.engine;
  $('#enRender').textContent = e.render ? 'Running' : 'Idle (nothing to upmix)';
  $('#enMonitor').textContent = e.monitor ? 'Running' : 'Stopped';
  $('#enLatFill').textContent = e.render && e.latFill ? `${Math.round(e.latFill)} ms` : '–';
  $('#enLatFull').textContent = e.render && e.latFull ? `${Math.round(e.latFull)} ms` : '–';
  $('#enX').textContent = `${e.xruns} / ${e.drops}`;
}
function renderApp() {
  if (!appInfo) return;
  applyTheme(appInfo);
  $('#version').textContent = appInfo.version;
  $('#autostart').setAttribute('aria-checked', String(!!appInfo.autostart));
  $('#hotkeyState').textContent = appInfo.hotkeyOk ? '' : '(in use by another app)';
}
$('#targetSel').addEventListener('change', e => api('target', { id: e.target.value }));
$('#sinkSel').addEventListener('change', e => api('sink', { id: e.target.value }));
$('#autostart').addEventListener('click', e => { const on = e.currentTarget.getAttribute('aria-checked') !== 'true'; e.currentTarget.setAttribute('aria-checked', String(on)); api('autostart', { v: on ? 1 : 0 }); });
$('#openMixer').addEventListener('click', () => api('volumeMixer'));
$('#openSound').addEventListener('click', () => api('soundSettings'));

// ---------------------------------------------------------------------------------------------
// live connection
// ---------------------------------------------------------------------------------------------
function onMeters(m) {
  metersMsg = m;
  const now = performance.now();
  const pk = Math.max(...m.pk);
  if (pk >= outPeakHold || now - outPeakT > 1000) { outPeakHold = pk; outPeakT = now; }
  $('#ovPeak').textContent = outPeakHold > -90 ? outPeakHold.toFixed(1) : '–';
  $('#enLim').textContent = m.lim < -0.05 ? `${m.lim.toFixed(1)} dB` : 'idle';
  history.push({ t: now, v: [Math.max(m.rms[0], m.rms[1]), m.rms[2], m.rms[3], Math.max(m.rms[4], m.rms[5])] });
}
function connect() {
  const es = new EventSource(`/events?t=${encodeURIComponent(token)}`);
  es.onopen = () => $('#conn').classList.add('ok');
  es.onerror = () => $('#conn').classList.remove('ok');
  es.addEventListener('m', e => onMeters(JSON.parse(e.data)));
  es.addEventListener('s', e => { const d = JSON.parse(e.data); state = d.state; appInfo = d.app; renderApp(); renderState(); });
}

async function init() {
  if (!token) { $('#deviceLine').textContent = 'Open the dashboard from the SurroundSwitch tray icon.'; return; }
  const r = await fetch(`/api/meta?t=${encodeURIComponent(token)}`);
  if (!r.ok) { $('#deviceLine').textContent = 'Could not reach SurroundSwitch.'; return; }
  const d = await r.json(); meta = d.meta; appInfo = d.app;
  renderApp();
  buildRoom(); buildMeters(); buildChips(); buildPresets(); buildParams();
  sizeCanvases();
  connect();
  requestAnimationFrame(frame);
}
init();
