'use strict';
/* BetterAudioForWindows dashboard. Talks only to the local BetterAudioForWindows process (same origin + token). */

const token = new URLSearchParams(location.search).get('t') || '';
const CH = [
  { id: 'FL', name: 'Front L', grp: 'front' }, { id: 'FR', name: 'Front R', grp: 'front' },
  { id: 'C', name: 'Centre', grp: 'center' }, { id: 'LFE', name: 'Sub', grp: 'lfe' },
  { id: 'RL', name: 'Rear L', grp: 'rear' }, { id: 'RR', name: 'Rear R', grp: 'rear' },
];
const MODES = ['Off', 'Auto', 'Always'];
const GROUPS = [
  { id: 'centre', title: 'Centre & dialogue', params: ['center', 'focus', 'dialog'] },
  { id: 'surround', title: 'Surround', params: ['surround', 'space', 'wrap', 'sdelay', 'shicut', 'matrix'], more: 3 },
  { id: 'bass', title: 'Subwoofer & bass', params: ['redirect', 'lfe', 'xover', 'bass', 'punch', 'bassf', 'sublow', 'subalign', 'subpol'], more: 5 },
  { id: 'output', title: 'Output', params: ['master', 'front', 'night'] },
];
const FULL_ONLY = new Set(['front', 'center', 'focus', 'dialog', 'wrap', 'sdelay', 'redirect', 'subalign']);
const TOGGLES = new Set(['redirect', 'subpol']);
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
    if (!r.ok) { const d = await r.json().catch(() => ({})); toast(d.error || 'Command failed'); }
    return r.ok;
  } catch { toast('BetterAudioForWindows is not responding'); return false; }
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
const chColor = i => catColors()[CH[i].grp];      // resolved colour, for the canvases
const chVar = i => `var(--c-${CH[i].grp})`;        // for elements: follows a light/dark switch by itself

// ---------------------------------------------------------------------------------------------
// pages + keyboard (Ctrl+1..5, Ctrl+Tab, Ctrl+F)
// ---------------------------------------------------------------------------------------------
const PAGES = ['live', 'sound', 'room', 'apps', 'setup'];
let page = 'live';
function setPage(p) {
  page = p; try { localStorage.setItem('page', p); } catch { /* private window */ }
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
  if (e.ctrlKey && !e.altKey && e.key >= '1' && e.key <= String(PAGES.length)) { setPage(PAGES[+e.key - 1]); e.preventDefault(); }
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
  document.addEventListener('visibilitychange', () => { if (document.hidden) set(false); });
})();

// ---------------------------------------------------------------------------------------------
// room (live speaker map): drawn from the layout on the Room page
// ---------------------------------------------------------------------------------------------
const room = { spk: [], g: [], sig: '' };
function buildRoom() {
  const svg = $('#room'); svg.textContent = '';
  room.floor = svgEl('rect', { class: 'floor', rx: 10 }); svg.appendChild(room.floor);
  room.rings = [1, 2].map(() => { const c = svgEl('ellipse', { class: 'arc' }); svg.appendChild(c); return c; });
  const lg = svgEl('g');
  lg.appendChild(svgEl('circle', { class: 'listener', r: 9 }));
  lg.appendChild(svgEl('path', { class: 'listener', d: 'M-14 22 a14 12 0 0 1 28 0 z' }));
  const t = svgEl('text', { class: 'val', y: 42 }); t.textContent = 'you'; lg.appendChild(t);
  svg.appendChild(lg); room.listener = lg;
  CH.forEach((c, i) => {
    const color = chVar(i);
    const g = svgEl('g', { class: 'spk', tabindex: 0, role: 'button', 'aria-label': `${c.name}: play test sound` });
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
    g.appendChild(svgEl('circle', { class: 'cone', r: isSub ? 9 : 7, cy: isSub ? 0 : 3, stroke: color }));
    if (!isSub) g.appendChild(svgEl('circle', { class: 'cone', r: 2.2, cy: -10, stroke: color }));
    const ours = svgEl('circle', { class: 'ours', r: 24, stroke: color, 'stroke-dasharray': '0 151', transform: 'rotate(-90)' });
    g.appendChild(ours);
    const lbl = svgEl('text', { class: 'lbl', y: isSub ? 31 : 34 }); lbl.textContent = c.name; g.appendChild(lbl);
    const val = svgEl('text', { class: 'val', y: isSub ? 45 : 48 }); val.textContent = '–'; g.appendChild(val);
    const test = () => speakerTest(i, g);
    g.addEventListener('click', test);
    g.addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { test(); e.preventDefault(); } });
    svg.appendChild(g);
    room.g.push(g);
    room.spk.push({ glow, ours, val });
  });
  layoutLive(DEFAULT_ROOM);
}
// Each speaker in turn, clockwise from front left, to check the wiring
let testRun = 0;
$('#testAll').addEventListener('click', async e => {
  const b = e.currentTarget;
  if (testRun) { testRun = 0; b.textContent = 'Test all speakers'; return; }
  const run = testRun = Date.now(); b.textContent = 'Stop after this one';
  for (const i of [0, 2, 1, 5, 4, 3]) {
    speakerTest(i, room.g[i]);
    await new Promise(r => setTimeout(r, 2300));
    if (testRun !== run) return;
  }
  testRun = 0; b.textContent = 'Test all speakers';
});
function speakerTest(i, g) {
  api('test', { ch: i });
  if (g) { g.classList.add('testing'); setTimeout(() => g.classList.remove('testing'), 2000); }
  const e = state && state.engine;
  toast(e && e.volFollow && (e.mute || e.vol <= 0) ? 'Windows volume is muted, so the test is silent' : `Test sound: ${CH[i].name}`);
}
// Live view: each speaker drawn in its real direction from the seat (angle-true, distance
// compressed so labels never collide); the Room page has the to-scale floor plan.
function layoutLive(r) {
  const sig = JSON.stringify([r.lx, r.ly, r.spk]);
  if (sig === room.sig) return; room.sig = sig;
  const cx = 210, cy = 170, RX = 150, RY = 115;
  room.floor.setAttribute('x', 14); room.floor.setAttribute('y', 10); room.floor.setAttribute('width', 392); room.floor.setAttribute('height', 320);
  room.rings.forEach((c, k) => { c.setAttribute('cx', cx); c.setAttribute('cy', cy); c.setAttribute('rx', RX * (k ? 1 : 0.55)); c.setAttribute('ry', RY * (k ? 1 : 0.55)); });
  room.listener.setAttribute('transform', `translate(${cx},${cy})`);
  const d = r.spk.map(([x, y]) => Math.max(0.3, Math.hypot(x - r.lx, y - r.ly)));
  const dmax = Math.max(...d.filter((_, i) => i !== 3));
  room.g.forEach((g, i) => {
    const [x, y] = r.spk[i];
    const a = Math.atan2(x - r.lx, -(y - r.ly));
    const k = i === 3 ? 1.3 : 0.7 + 0.3 * Math.min(1, d[i] / dmax);
    const px = clamp(cx + RX * k * Math.sin(a), 26, 394), py = clamp(cy - RY * k * Math.cos(a), 24, 288);
    g.setAttribute('transform', `translate(${px.toFixed(1)},${py.toFixed(1)})`);
  });
}

// ---------------------------------------------------------------------------------------------
// Room page: draggable plan + distance compensation (mirrors dsp::ComputeRoom)
// ---------------------------------------------------------------------------------------------
const SPEED = 343, MAX_DELAY_MS = 40;
const DEFAULT_ROOM = (() => {
  const r = { w: 4.5, d: 4.0, lx: 2.25, ly: 2.4, comp: true, spk: [] };
  [-30, 30, 0, 45, -110, 110].forEach(a => { const t = a * Math.PI / 180; r.spk.push([r.lx + 1.8 * Math.sin(t), r.ly - 1.8 * Math.cos(t)]); });
  return r;
})();
function computeRoom(r, fill) {
  const c = { dist: [], angle: [], delay: Array(6).fill(0), gain: Array(6).fill(0) };
  r.spk.forEach(([x, y], i) => { const dx = x - r.lx, dy = y - r.ly; c.dist[i] = Math.max(0.3, Math.hypot(dx, dy)); c.angle[i] = Math.atan2(dx, -dy) * 180 / Math.PI; });
  if (!r.comp) return c;
  if (!fill) {
    const dmax = Math.max(...c.dist), dmaxMain = Math.max(...c.dist.filter((_, i) => i !== 3));
    c.dist.forEach((d, i) => { c.delay[i] = Math.min(MAX_DELAY_MS, (dmax - d) / SPEED * 1000); c.gain[i] = i === 3 ? 0 : Math.max(-12, 20 * Math.log10(d / dmaxMain)); });
  } else {
    const dref = (c.dist[0] + c.dist[1]) / 2;
    [2, 4, 5].forEach(i => { c.gain[i] = clamp(20 * Math.log10(c.dist[i] / dref), -12, 6); });
  }
  return c;
}
const roomCsv = r => [r.w, r.d, r.comp ? 1 : 0, r.lx, r.ly, ...r.spk.flat()].map(v => (+v).toFixed(2)).join(',');
const snap = v => Math.round(v / 0.05) * 0.05;
const copyRoom = r => ({ w: r.w, d: r.d, lx: r.lx, ly: r.ly, comp: r.comp, spk: r.spk.map(p => p.slice()) });

const plan = { r: copyRoom(DEFAULT_ROOM), editT: -1e9, sendTimer: 0, u: 100, drag: null, sig: '' };
function editRoom(mutate) {
  mutate(plan.r);
  const r = plan.r;
  r.w = clamp(r.w, 2, 15); r.d = clamp(r.d, 2, 15);
  r.lx = clamp(r.lx, 0, r.w); r.ly = clamp(r.ly, 0, r.d);
  r.spk.forEach(p => { p[0] = clamp(p[0], 0, r.w); p[1] = clamp(p[1], 0, r.d); });
  plan.editT = performance.now();
  renderRoom(true);
  if (!plan.sendTimer) plan.sendTimer = setTimeout(() => { plan.sendTimer = 0; api('room', { v: roomCsv(plan.r) }); }, 60);
}
function buildPlan() {
  const svg = $('#plan'); svg.textContent = '';
  plan.gridG = svgEl('g'); svg.appendChild(plan.gridG);
  plan.circle = svgEl('circle', { class: 'vcircle', 'clip-path': 'url(#floorClip)' }); svg.appendChild(plan.circle);
  plan.lines = CH.map((c, i) => { const l = svgEl('line', { class: 'ray', stroke: chVar(i) }); svg.appendChild(l); return l; });
  plan.spk = CH.map((c, i) => {
    const color = chVar(i), isSub = i === 3;
    const g = svgEl('g', { class: 'pspk', tabindex: 0, role: 'button', 'aria-label': `${c.name}. Drag to move, arrow keys to nudge, Enter for a test sound.` });
    g.appendChild(svgEl('circle', { class: 'hit', r: 26 }));
    const rot = svgEl('g');
    if (isSub) { rot.appendChild(svgEl('rect', { class: 'body', x: -15, y: -15, width: 30, height: 30, rx: 5, stroke: color })); rot.appendChild(svgEl('circle', { class: 'cone', r: 8, stroke: color })); }
    else { rot.appendChild(svgEl('rect', { class: 'body', x: -14, y: -9, width: 28, height: 18, rx: 4, stroke: color })); rot.appendChild(svgEl('line', { class: 'baffle', x1: -10, y1: 9, x2: 10, y2: 9, stroke: color })); }
    g.appendChild(rot);
    const lbl = svgEl('text', { class: 'lbl', y: 32 }); lbl.textContent = c.name; g.appendChild(lbl);
    const val = svgEl('text', { class: 'val', y: 46 }); g.appendChild(val);
    svg.appendChild(g);
    makeDraggable(g, { kind: 'spk', i });
    g.addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { speakerTest(i); e.preventDefault(); } });
    return { g, rot, val };
  });
  const seat = svgEl('g', { class: 'pseat', tabindex: 0, role: 'button', 'aria-label': 'Listening seat. Drag to move, arrow keys to nudge.' });
  seat.appendChild(svgEl('circle', { class: 'hit', r: 26 }));
  seat.appendChild(svgEl('circle', { class: 'head', r: 10 }));
  seat.appendChild(svgEl('path', { class: 'head', d: 'M-16 24 a16 13 0 0 1 32 0 z' }));
  seat.appendChild(svgEl('path', { class: 'nose', d: 'M-4 -9 L0 -15 L4 -9' }));
  const sl = svgEl('text', { class: 'lbl', y: 44 }); sl.textContent = 'Your seat'; seat.appendChild(sl);
  svg.appendChild(seat); plan.seat = seat;
  makeDraggable(seat, { kind: 'seat' });

  $('#roomW').addEventListener('change', e => { const v = parseFloat(e.target.value); if (isFinite(v)) editRoom(r => { r.w = v; }); });
  $('#roomD').addEventListener('change', e => { const v = parseFloat(e.target.value); if (isFinite(v)) editRoom(r => { r.d = v; }); });
  $('#roomComp').addEventListener('click', e => { const on = e.currentTarget.getAttribute('aria-checked') !== 'true'; editRoom(r => { r.comp = on; }); toast(on ? 'Distance compensation on' : 'Distance compensation off'); });
  $('#roomReset').addEventListener('click', () => { plan.r = copyRoom(DEFAULT_ROOM); plan.editT = performance.now(); renderRoom(true); api('roomReset'); toast('Standard speaker layout'); });

  const rows = $('#compRows'); rows.textContent = '';
  plan.rows = CH.map((c, i) => {
    const r = el('div', 'ctr'); r.setAttribute('role', 'row');
    const nm = el('div', 'cname'); const dot = el('i'); dot.style.setProperty('background', chVar(i)); nm.append(dot, document.createTextNode(c.name));
    const cells = [el('div', 'num'), el('div', 'num'), el('div', 'num'), el('div', 'num'), el('div', 'num')];
    r.append(nm, ...cells); rows.appendChild(r);
    return cells;
  });
}
function makeDraggable(g, what) {
  const svg = $('#plan');
  const toRoom = e => { const p = svg.createSVGPoint(); p.x = e.clientX; p.y = e.clientY; const q = p.matrixTransform(svg.getScreenCTM().inverse()); return [q.x / plan.u, q.y / plan.u]; };
  const place = (x, y) => editRoom(r => { if (what.kind === 'seat') { r.lx = snap(x); r.ly = snap(y); } else { r.spk[what.i][0] = snap(x); r.spk[what.i][1] = snap(y); } });
  g.addEventListener('pointerdown', e => {
    if (e.button !== 0) return;
    g.setPointerCapture(e.pointerId); g.focus({ preventScroll: true });
    const [mx, my] = toRoom(e);
    const [ox, oy] = what.kind === 'seat' ? [plan.r.lx, plan.r.ly] : plan.r.spk[what.i];
    plan.drag = { g, what, dx: ox - mx, dy: oy - my, sx: e.clientX, sy: e.clientY, moved: false };
    e.preventDefault();
  });
  g.addEventListener('pointermove', e => {
    const d = plan.drag; if (!d || d.g !== g) return;
    if (!d.moved && Math.hypot(e.clientX - d.sx, e.clientY - d.sy) < 4) return;
    d.moved = true; g.classList.add('dragging');
    const [mx, my] = toRoom(e); place(mx + d.dx, my + d.dy);
  });
  const end = () => {
    const d = plan.drag; if (!d || d.g !== g) return;
    plan.drag = null; g.classList.remove('dragging');
    if (!d.moved && what.kind === 'spk') speakerTest(what.i);
  };
  g.addEventListener('pointerup', end); g.addEventListener('pointercancel', end);
  g.addEventListener('keydown', e => {
    const step = e.shiftKey ? 0.25 : 0.05;
    const mv = { ArrowLeft: [-step, 0], ArrowRight: [step, 0], ArrowUp: [0, -step], ArrowDown: [0, step] }[e.key];
    if (!mv) return;
    const [x, y] = what.kind === 'seat' ? [plan.r.lx, plan.r.ly] : plan.r.spk[what.i];
    place(x + mv[0], y + mv[1]); e.preventDefault();
  });
}
const fmtSigned = (v, digits, unit) => { const r = +v.toFixed(digits); return `${r > 0 ? '+' : r < 0 ? '−' : ''}${Math.abs(r).toFixed(digits)} ${unit}`; };
const fmtAngle = a => { const r = Math.round(a); return r === 0 ? '0°' : `${Math.abs(r)}° ${r < 0 ? 'L' : 'R'}`; };
function renderRoom(local) {
  if (!local && state && state.room && performance.now() - plan.editT > 800 && !plan.drag) {
    const s = state.room; plan.r = { w: s.w, d: s.d, lx: s.lx, ly: s.ly, comp: s.comp, spk: s.spk.map(p => p.slice()) };
  }
  const r = plan.r;
  layoutLive(r);
  const full = computeRoom(r, false), fill = computeRoom(r, true);
  // plan geometry: about 560 x 470 units for any room size, labels fit in the margin
  const u = Math.min(560 / r.w, 470 / r.d); plan.u = u;
  const pad = 60, W = r.w * u, H = r.d * u;
  const svg = $('#plan');
  const sig = JSON.stringify([r.w, r.d]);
  if (sig !== plan.sig) {
    plan.sig = sig;
    svg.setAttribute('viewBox', `${-pad} ${-pad} ${W + 2 * pad} ${H + 2 * pad}`);
    const g = plan.gridG; g.textContent = '';
    const clip = svgEl('clipPath', { id: 'floorClip' }); clip.appendChild(svgEl('rect', { x: 0, y: 0, width: W, height: H, rx: 4 })); g.appendChild(clip);
    g.appendChild(svgEl('rect', { class: 'pfloor', x: 0, y: 0, width: W, height: H, rx: 4 }));
    for (let m = 0.5; m < r.w; m += 0.5) g.appendChild(svgEl('line', { class: Number.isInteger(m) ? 'g1' : 'g2', x1: m * u, y1: 0, x2: m * u, y2: H }));
    for (let m = 0.5; m < r.d; m += 0.5) g.appendChild(svgEl('line', { class: Number.isInteger(m) ? 'g1' : 'g2', x1: 0, y1: m * u, x2: W, y2: m * u }));
    for (let m = 1; m < r.w; m++) { const t = svgEl('text', { class: 'axis', x: m * u, y: H + 16 }); t.textContent = `${m} m`; g.appendChild(t); }
    for (let m = 1; m < r.d; m++) { const t = svgEl('text', { class: 'axis end', x: -10, y: m * u + 4 }); t.textContent = `${m} m`; g.appendChild(t); }
    g.appendChild(svgEl('rect', { class: 'screen', x: W * 0.3, y: -9, width: W * 0.4, height: 5, rx: 2 }));
    const st = svgEl('text', { class: 'axis', x: W / 2, y: -18 }); st.textContent = 'Front · screen'; g.appendChild(st);
  }
  const X = m => (m * u).toFixed(1);
  const dmaxMain = Math.max(...full.dist.filter((_, i) => i !== 3));
  plan.circle.setAttribute('cx', X(r.lx)); plan.circle.setAttribute('cy', X(r.ly)); plan.circle.setAttribute('r', X(dmaxMain));
  plan.circle.style.setProperty('display', r.comp ? '' : 'none');
  plan.seat.setAttribute('transform', `translate(${X(r.lx)},${X(r.ly)})`);
  plan.spk.forEach((s, i) => {
    const [x, y] = r.spk[i];
    s.g.setAttribute('transform', `translate(${X(x)},${X(y)})`);
    if (i !== 3) s.rot.setAttribute('transform', `rotate(${(Math.atan2(-(r.lx - x), r.ly - y) * 180 / Math.PI).toFixed(1)})`);
    s.val.textContent = `${full.dist[i].toFixed(2)} m`;
    const l = plan.lines[i];
    l.setAttribute('x1', X(r.lx)); l.setAttribute('y1', X(r.ly)); l.setAttribute('x2', X(x)); l.setAttribute('y2', X(y));
  });
  // inputs + table
  const wIn = $('#roomW'), dIn = $('#roomD');
  if (document.activeElement !== wIn) wIn.value = r.w.toFixed(1);
  if (document.activeElement !== dIn) dIn.value = r.d.toFixed(1);
  $('#roomComp').setAttribute('aria-checked', String(r.comp));
  plan.rows.forEach((cells, i) => {
    cells[0].textContent = `${full.dist[i].toFixed(2)} m`;
    cells[1].textContent = fmtAngle(full.angle[i]);
    cells[2].textContent = r.comp ? `${full.delay[i].toFixed(1)} ms` : '–';
    cells[3].textContent = !r.comp ? '–' : i === 3 ? 'by ear' : fmtSigned(full.gain[i], 1, 'dB');
    cells[4].textContent = !r.comp ? '–' : (i === 2 ? 'not used' : (i < 2 || i === 3) ? 'as is' : fmtSigned(fill.gain[i], 1, 'dB'));
  });
  // placement tips (ITU-R BS.775 / Dolby 5.1 guidance)
  const tips = [];
  const off = (idx, lo, hi) => idx.filter(i => { const a = Math.abs(full.angle[i]); return a < lo || a > hi; });
  const say = idx => idx.map(i => `${CH[i].name} is at ${Math.round(Math.abs(full.angle[i]))}°`).join(' and ');
  let o = off([0, 1], 20, 40);
  if (o.length) tips.push(`${say(o)} from straight ahead; fronts give the most stable image at 22–30°.`);
  o = off([4, 5], 90, 135);
  if (o.length) tips.push(`${say(o)} from straight ahead; rears surround you best at 90–120°, beside to slightly behind you.`);
  CH.forEach((c, i) => { if (i !== 3 && full.dist[i] < 0.75) tips.push(`${c.name} is only ${full.dist[i].toFixed(2)} m away; it will stand out even when turned down.`); });
  const dref = (full.dist[0] + full.dist[1]) / 2;
  if (r.comp && [4, 5].some(i => 20 * Math.log10(full.dist[i] / dref) > 6)) tips.push('The rears are much farther than the fronts; Fill mode raises them by 6 dB at most.');
  const box = $('#roomTips'); box.textContent = '';
  (tips.length ? tips : ['Placement looks good.']).forEach(t => box.appendChild(el('li', tips.length ? null : 'ok', t)));
}

// ---------------------------------------------------------------------------------------------
// meters
// ---------------------------------------------------------------------------------------------
const meterEls = [];
function buildMeters() {
  const m = $('#meters'); m.textContent = '';
  const scaleCol = el('div', 'meter'), scale = el('div', 'scale');      // same rows as a meter, so the numbers line up with the bars
  [0, -12, -24, -36, -48, -60].forEach(d => { const s = el('span', null, d === 0 ? '0' : String(d)); s.style.setProperty('top', `${(-d / 60) * 100}%`); scale.appendChild(s); });
  scaleCol.append(scale, el('div', 'meter-name', '\u00a0'), el('div', 'meter-val', '\u00a0')); m.appendChild(scaleCol);
  CH.forEach((c, i) => {
    const wrap = el('div', 'meter');
    const track = el('div', 'meter-track');
    [-12, -24, -36, -48].forEach(d => { const t = el('div', 'tick'); t.style.setProperty('top', `${(-d / 60) * 100}%`); track.appendChild(t); });
    const fill = el('div', 'meter-fill'); fill.style.setProperty('background', `linear-gradient(to top, color-mix(in srgb, ${chVar(i)} 55%, transparent), ${chVar(i)})`);
    const ours = el('div', 'meter-ours'); const peak = el('div', 'meter-peak');
    track.append(fill, ours, peak);
    const name = el('div', 'meter-name', c.id); name.style.setProperty('color', chVar(i));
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
    const dot = el('i'); dot.style.setProperty('background', chVar(i));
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
  if (page === 'live' && !(window.surroundDemo && surroundDemo.visible)) {      // the demo covers the page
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
  if (TOGGLES.has(p.id)) return v >= 0.5 ? 'On' : 'Off';
  if (p.id === 'subalign') return v === 0 ? '0 ms' : `${v > 0 ? '+' : '−'}${Math.abs(v).toFixed(1)} ms`;
  if (p.unit === 'dB') return `${v > 0 ? '+' : v < 0 ? '−' : ''}${Math.abs(v).toFixed(p.step < 1 ? 1 : 0)} dB`;
  if (p.unit === 'kHz') return `${v.toFixed(1)} kHz`;
  if (p.unit === '%') return `${Math.round(v)} %`;
  return `${Math.round(v)} ${p.unit}`;
}
const allPresets = () => [...meta.presets, ...((state && state.userPresets) || [])];
const currentPreset = () => state && allPresets().find(p => p.id === state.preset);
let presetSig = '';
function buildPresets() {
  const list = allPresets(), sig = JSON.stringify(list.map(p => [p.id, p.name]));
  if (sig === presetSig) return; presetSig = sig;
  const box = $('#presets'); box.textContent = '';
  list.forEach(p => {
    const b = el('button', 'preset'); b.setAttribute('role', 'radio'); b.dataset.id = p.id; b.setAttribute('aria-checked', 'false');
    b.append(el('div', 'p-name', p.name), el('div', 'p-basis', p.basis || 'Your own preset'));
    if (p.desc) b.append(el('div', 'p-desc', p.desc));
    b.addEventListener('click', () => { api('preset', { id: p.id }); toast(`Preset: ${p.name}`); });
    box.appendChild(b);
  });
}
$('#resetPreset').addEventListener('click', () => { if (state) api('preset', { id: state.preset }); });
$('#deletePreset').addEventListener('click', async () => {
  const p = currentPreset(); if (!p || p.basis) return;
  if (!confirm(`Delete your preset "${p.name}"?`)) return;
  if (await api('deletePreset', { id: p.id })) toast(`Deleted: ${p.name}`);
});
$('#saveForm').addEventListener('submit', async e => {
  e.preventDefault();
  const i = $('#presetName'), name = i.value.trim() || (currentPreset() && !currentPreset().basis ? currentPreset().name : '');
  if (!name) { i.focus(); toast('Type a name first'); return; }
  if (await api('savePreset', { name })) { i.value = ''; i.blur(); toast(`Saved: ${name}`); }
});
function buildParams() {
  const box = $('#paramGroups'); box.textContent = '';
  const byId = {}; meta.params.forEach((p, i) => { byId[p.id] = { ...p, index: i }; });
  GROUPS.forEach(g => {
    const card = el('section', 'card'); const head = el('div', 'card-head'); head.appendChild(el('h2', null, g.title)); card.appendChild(head);
    let into = card;
    g.params.forEach((id, n) => {
      if (n === g.more) { into = el('details', 'more'); into.appendChild(el('summary', null, 'More settings')); card.appendChild(into); }
      const p = byId[id]; if (!p) return;
      const row = el('div', 'param'); const top = el('div', 'param-top');
      const lab = el('label', 'param-label', p.label); lab.htmlFor = 'p_' + id;
      const val = el('span', 'slider-val', '');
      top.append(lab, val); row.appendChild(top);
      let input;
      if (TOGGLES.has(id)) {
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
        input.addEventListener('dblclick', () => { const cp = currentPreset(); input.value = cp ? cp.v[p.index] : p.def; input.dispatchEvent(new Event('input')); });
        row.appendChild(input);
      }
      row.appendChild(el('div', 'param-help', p.help + (FULL_ONLY.has(id) && !p.help.includes('Full mode') ? ' (Full mode)' : '')));
      into.appendChild(row);
      paramEls[id] = { p, input, val, row };
    });
    box.appendChild(card);
  });
}
// Full-mode-only settings are dimmed while everything that plays uses Fill mode (still adjustable)
function renderRoute() {
  const on = state.apps.filter(a => a.upmixing), fillOnly = on.length > 0 && !on.some(a => a.route === 'full');
  $('#routeNote').hidden = !fillOnly;
  FULL_ONLY.forEach(id => { if (paramEls[id]) paramEls[id].row.classList.toggle('na', fillOnly); });
}
$('#toFull').addEventListener('click', () => { setPage('apps'); $('#fullCard').scrollIntoView({ block: 'center' }); });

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
  $('#appNoMatch').hidden = !state.apps.length || list.length > 0;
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
  buildPresets();
  const pr = currentPreset();
  renderOverview(pr);
  const t = state.target;
  $('#deviceLine').textContent = t ? `${t.name} · ${t.ch} channels · ${(t.rate / 1000).toFixed(t.rate % 1000 ? 1 : 0)} kHz${state.sink ? ` · silent output for Full mode: ${state.sink.name}` : ''}` : 'No 5.1 output found';
  const w = $('#warnings'), wsig = JSON.stringify(state.warnings);
  if (w.dataset.sig !== wsig) { w.dataset.sig = wsig; w.textContent = '';
  state.warnings.forEach(x => {
    const d = el('div', 'warn'); d.appendChild(el('span', null, x));
    const fix = el('button', 'btn', 'Windows sound settings'); fix.addEventListener('click', () => api('soundSettings'));
    d.appendChild(fix); w.appendChild(d);
  }); }

  $$('#presets .preset').forEach(b => b.setAttribute('aria-checked', String(b.dataset.id === state.preset)));
  $('#editedBadge').hidden = !state.edited; $('#resetPreset').disabled = !state.edited;
  const own = !!pr && !pr.basis;
  $('#deletePreset').hidden = !own;
  $('#presetName').placeholder = own ? `Update "${pr.name}"` : 'Name your own preset';
  meta.params.forEach((p, i) => {
    const pe = paramEls[p.id]; if (!pe) return;
    const v = state.params[i];
    if (TOGGLES.has(p.id)) pe.input.setAttribute('aria-checked', String(v >= 0.5));
    else if (dragging !== p.id && document.activeElement !== pe.input) { pe.input.value = v; pe.val.textContent = fmtParam(p, v); setFill(pe.input, p); }
    else if (dragging !== p.id) { pe.val.textContent = fmtParam(p, +pe.input.value); }
  });
  renderRoute();
  renderApps();
  renderRoom(false);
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
  $('#enOut').textContent = e.outCh === 8 ? '7.1 (surrounds shared by side and back)' : e.outCh === 6 ? '5.1' : '–';
  $('#enMonitor').textContent = e.monitor ? 'Running' : 'Stopped';
  $('#enLatFill').textContent = e.render && e.latFill ? `${Math.round(e.latFill)} ms` : '–';
  $('#enLatFull').textContent = e.render && e.latFull ? `${Math.round(e.latFull)} ms` : '–';
  $('#enCpu').textContent = e.render ? `${e.cpu.toFixed(1)} %` : '–';
  const inFull = state.apps.filter(a => a.active && a.route === 'full').map(a => a.name);
  $('#fullNow').hidden = !inFull.length;
  $('#fullNow').textContent = inFull.length ? `Set up: ${inFull.join(', ')} ${inFull.length > 1 ? 'play' : 'plays'} in Full mode now.` : '';
  $('#enX').textContent = `${e.xruns} / ${e.drops}`;
}
function renderOverview(pr) {
  const e = state.engine, playing = state.apps.filter(a => a.active), up = playing.filter(a => a.upmixing), full = up.some(a => a.route === 'full');
  const show = up.length ? up : playing;
  $('#ovNow').textContent = show.length ? show[0].name + (show.length > 1 ? ` +${show.length - 1}` : '') : 'Nothing';
  $('#ovNow').title = show.map(a => a.name).join(', ');
  $('#ovNowSub').textContent = up.length ? (full ? 'Full mode: all speakers' : 'Fill mode: rears + sub')
    : state.mode === 0 ? 'Upmix is off' : playing.length ? show[0].status : 'Play something to hear it in 5.1';
  const ab = $('#abBtn');
  if (!ab.classList.contains('pressed')) { ab.disabled = !up.length; ab.title = up.length ? 'Hold to hear the original stereo (A/B compare)' : 'Works while an app is being upmixed'; }
  const sel = $('#ovPresetSel'), list = allPresets(), sig = JSON.stringify(list.map(p => [p.id, p.name]));
  if (sel.dataset.sig !== sig) { sel.dataset.sig = sig; sel.textContent = ''; list.forEach(p => { const o = el('option', null, p.name); o.value = p.id; sel.appendChild(o); }); }
  if (document.activeElement !== sel || sel.dataset.sent === '1') { sel.value = state.preset; sel.dataset.sent = ''; }
  $('#ovPresetSub').textContent = state.edited ? 'Edited, not saved' : pr && pr.basis ? 'Built-in' : 'Your own preset';
  $('#ovLat').textContent = up.length ? Math.round(full ? e.latFull : e.latFill) || '–' : '–';
  $('#ovLatLabel').textContent = up.length && !full ? 'Rear delay' : 'Sound delay';
  $('#ovLatSub').textContent = !up.length ? '' : full ? 'All speakers in step' : 'Behind the fronts';
  // volume: whatever the Windows volume keys control, if we can hear it
  const has = e.vol >= 0, vol = $('#vol'), pct = Math.round(e.vol * 100);
  vol.disabled = !has; $('#muteBtn').disabled = !has;
  if (has && !volHeld && performance.now() - volSent > 500) { vol.value = pct; showVol(); }
  if (!has) $('#volVal').textContent = '–';
  $('#muteBtn').setAttribute('aria-pressed', String(!!e.mute));
  $('#muteBtn').title = e.mute ? 'Unmute' : 'Mute';
  $('#volSub').textContent = !has ? '' : e.mute ? 'Muted' : e.volFollow ? 'Windows volume' : 'Windows volume of your speakers';
}
let volHeld = false, volSent = -1e9, volTimer = 0;
function showVol() { const v = $('#vol'); $('#volVal').textContent = `${v.value} %`; v.style.setProperty('--fill', `${v.value}%`); }
$('#vol').addEventListener('pointerdown', () => { volHeld = true; });
['pointerup', 'pointercancel', 'blur'].forEach(ev => $('#vol').addEventListener(ev, () => { volHeld = false; }));
$('#vol').addEventListener('input', () => {
  showVol(); volSent = performance.now();
  if (!volTimer) volTimer = setTimeout(() => { volTimer = 0; volSent = performance.now(); api('volume', { v: $('#vol').value / 100 }); }, 50);
});
$('#muteBtn').addEventListener('click', () => { if (state) api('mute', { v: state.engine.mute ? 0 : 1 }); });
$('#ovPresetSel').addEventListener('change', e => { e.target.dataset.sent = '1'; api('preset', { id: e.target.value }); });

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
  if (window.surroundDemo) surroundDemo.onMessage(m);
  const now = performance.now();
  const pk = Math.max(...m.pk);
  if (pk >= outPeakHold || now - outPeakT > 1000) { outPeakHold = pk; outPeakT = now; }
  $('#ovPeak').textContent = outPeakHold > -90 ? outPeakHold.toFixed(1) : '–';
  $('#ovPeakSub').textContent = outPeakHold <= -90 ? 'Silent' : m.lim < -0.5 ? 'Limiter is protecting' : 'No clipping';
  $('#enLim').textContent = m.lim < -0.05 ? `${m.lim.toFixed(1)} dB` : 'idle';
  history.push({ t: now, v: [Math.max(m.rms[0], m.rms[1]), m.rms[2], m.rms[3], Math.max(m.rms[4], m.rms[5])] });
}
let offTimer = 0, offMsg = '';
function setOnline(ok, msg) {
  $('#conn').classList.toggle('ok', ok);
  if (ok) { clearTimeout(offTimer); offTimer = 0; $('#offline').hidden = true; return; }
  offMsg = msg;
  if (!$('#offline').hidden) $('#offline').textContent = msg;
  if (offTimer) return;                    // retries must not restart the wait
  offTimer = setTimeout(() => {
    $('#offline').textContent = offMsg; $('#offline').hidden = false; metersMsg = null;
    for (const k of ['rms', 'ours', 'hold']) disp[k].fill(-120);
  }, 1500);
}
function connect() {
  const es = new EventSource(`/events?t=${encodeURIComponent(token)}`);
  es.onopen = () => setOnline(true);
  es.onerror = () => {
    // CLOSED = refused: the app was restarted and this window belongs to the earlier run
    if (es.readyState === EventSource.CLOSED) setOnline(false, 'BetterAudioForWindows was restarted. Close this window and open the dashboard again from the tray icon.');
    else setOnline(false, 'BetterAudioForWindows is not running. Start it again, then open the dashboard from its tray icon.');
  };
  es.addEventListener('m', e => onMeters(JSON.parse(e.data)));
  es.addEventListener('s', e => { const d = JSON.parse(e.data); state = d.state; appInfo = d.app; renderApp(); renderState(); });
}

async function init() {
  if (!token) { $('#deviceLine').textContent = 'Open the dashboard from the BetterAudioForWindows tray icon.'; return; }
  const r = await fetch(`/api/meta?t=${encodeURIComponent(token)}`);
  if (!r.ok) { $('#deviceLine').textContent = 'Could not reach BetterAudioForWindows.'; return; }
  const d = await r.json(); meta = d.meta; appInfo = d.app;
  renderApp();
  buildRoom(); buildPlan(); buildMeters(); buildChips(); buildPresets(); buildParams();
  renderRoom(true);
  let last = null; try { last = localStorage.getItem('page'); } catch { /* private window */ }
  if (PAGES.includes(last)) setPage(last);
  sizeCanvases();
  connect();
  requestAnimationFrame(frame);
}
init();
