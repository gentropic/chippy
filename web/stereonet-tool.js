// Mistereo's tool mode in the browser: she turns to face you, grows, and you plot on her as on a pocket stereonet, the
// field way (the same design as ../stereonet/live/snlive.c). Turning the net is the main control: Alt+drag anywhere on it,
// the wheel, the arrow keys, or drag its rim; N turns it back. A click plots a point. A drag traces from the press point
// along the net's great circle (Shift: its small circle; Ctrl: the whole great circle; Ctrl+Shift: the whole small circle;
// the modifiers act live, and what you hold when you let go is inked). Ctrl-click inks a whole circle. Enter submits, Esc
// closes, Ctrl+Z undoes. Directions: x east, y north, z down; Schmidt net, lower hemisphere.
import * as THREE from 'three';
import { lineVec, project, greatCircle, pencil, dot } from '../stereonet/net.js';

const D = Math.PI / 180;
const norm3 = v => { const l = Math.hypot(...v) || 1; return v.map(c => c / l); };
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const dot3 = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const clamp = (x, a, b) => Math.min(b, Math.max(a, x));
function tp(v) { let [x, y, z] = norm3(v); if (z < 0) { x = -x; y = -y; z = -z; } return [((Math.atan2(x, y) / D) + 360) % 360, Math.asin(clamp(z, -1, 1)) / D]; }
function netToTp(u, v) { let r2 = u * u + v * v; if (r2 > 1) { const r = Math.sqrt(r2); u /= r; v /= r; r2 = 1; } const Z = 1 - r2, k = Math.sqrt(1 + Z);
  return [((Math.atan2(u * k, v * k) / D) + 360) % 360, Math.asin(clamp(Z, 0, 1)) / D]; }
const angleBetween = (a, b) => Math.acos(clamp(dot3(lineVec(...a), lineVec(...b)), -1, 1)) / D;

export class StereonetTool {
  constructor(player) {
    this.p = player; this.S = player.ch.stage.S; this.stage = player.ch.stage;
    this.items = []; this.live = null; this.net = 0;              // net: the net's turn (rad, counterclockwise)
    this.k = 0; this.dir = 1; this.closing = null; this.last = 0;  // the turn: k 0 = her sprite, 1 = facing you
  }
  // ---------------------------------------------------------------- open / close
  open(size = 'medium', { lines = [], planes = [] } = {}) {   // lines [trend, plunge] or {trend, plunge}; planes [dip direction, dip] or {dip_direction, dip}
    for (const l of lines) this.items.push({ kind: 'line', a: Array.isArray(l) ? l : [l.trend, l.plunge] });
    for (const q of planes) this.items.push({ kind: 'plane', a: Array.isArray(q) ? q : [q.dip_direction, q.dip] });
    const p = this.p, f = { small: 1.6, medium: 2.1, large: 2.6 }[size] ?? 2.1;
    this.sprite = [p.W, p.H]; this.from = { ...(p.lastPose ?? this.S.REST) };
    this.T = Math.round(p.W * f);
    p.resize(this.T, this.T);
    this.cam0 = { pos: this.S.CAM.pos.clone(), target: this.S.CAM.target.clone(), fov: this.S.CAM.fov };
    this.readout = Object.assign(p.doc.createElement('div'), { className: 'sn-readout' });
    Object.assign(this.readout.style, { position: 'absolute', left: '10px', bottom: '10px', background: 'rgba(0,0,0,.6)', color: '#fff',
      font: '600 12px Segoe UI, system-ui, sans-serif', padding: '5px 10px', borderRadius: '10px', pointerEvents: 'none', whiteSpace: 'pre', display: 'none' });
    p.el.appendChild(this.readout);
    this.bind();
    return new Promise(res => { this.resolve = res; });
  }
  finish(result) {   // turn back, then hand back to the player
    if (this.closing) return;
    this.closing = result; this.dir = -1; this.readout.style.display = 'none';
  }
  done() {
    const p = this.p;
    this.unbind(); this.readout.remove();
    const c = this.stage.camera; c.position.copy(this.cam0.pos); c.fov = this.cam0.fov; c.lookAt(this.cam0.target); c.updateProjectionMatrix();
    p.resize(...this.sprite);
    this.S.redrawInk();
    p.tool = null; p.dirty = true; p.animate(this.closing.submitted ? 'Congratulate' : 'RestPose');
    this.resolve(this.closing);
  }
  // ---------------------------------------------------------------- the view: from her sprite to facing you
  view(k) {
    const e = k * k * (3 - 2 * k), c = this.stage.camera, S = this.S;
    const eyeB = S.CAM.pos, atB = S.CAM.target, z = eyeB.clone().sub(atB).normalize(), x = new THREE.Vector3(0, 1, 0).cross(z).normalize(), y = z.clone().cross(x);
    const viewS = 235 * this.T / this.sprite[1], upp = viewS / this.T, dx = (this.T - this.sprite[0]) / 2, dy = (this.T - this.sprite[1]) / 2;
    const shift = x.clone().multiplyScalar(-dx * upp).addScaledVector(y, dy * upp);
    const eye0 = eyeB.clone().add(shift), at0 = atB.clone().add(shift), eye1 = new THREE.Vector3(0, 61, 345), at1 = new THREE.Vector3(0, 59, 0);
    const eye = eye0.lerp(eye1, e), at = at0.lerp(at1, e), view = Math.exp(Math.log(viewS) + (Math.log(128) - Math.log(viewS)) * e);
    c.position.copy(eye); c.fov = 2 * Math.atan(view / 2 / eye.distanceTo(at)) / D; c.aspect = 1; c.lookAt(at); c.updateProjectionMatrix();
    const a = this.closing ? { ...S.REST } : this.from, b = { ...S.REST, lean: 0.03, net: this.net }, pose = { ...a };
    for (const key of ['gs', 'lean', 'roll', 'yaw', 'tx', 'ty', 'tz', 'sq', 'net']) pose[key] = a[key] + (b[key] - a[key]) * e;
    this.stage.desk.material.opacity = this.stage.look.shadow * (1 - e);   // facing you, the desk is out of the picture
    S.draw(pose);   // her own ink while she turns (sn.js draws it from the pose's ink parameters)
    if (e >= 0.5 && !this.inkMine) { this.inkMine = true; this.drawInk(); }
    if (e < 0.5 && this.inkMine) { this.inkMine = false; S.redrawInk(); S.draw(pose); }
  }
  frame(now) {
    const dt = this.last ? Math.min(100, now - this.last) : 0; this.last = now;
    if (this.dir) { this.k = clamp(this.k + this.dir * dt / 450, 0, 1); if (this.k === 1 && this.dir > 0) { this.dir = 0; this.readout.style.display = ''; this.say(); }
      if (this.k === 0 && this.dir < 0) { this.dir = 0; this.view(0); this.p.render(); this.done(); return; } }
    this.view(this.k);
    this.p.render();
  }
  // ---------------------------------------------------------------- the net's frame (it turns under the acetate)
  geoToNet(g) { const c = Math.cos(-this.net), s = Math.sin(-this.net); return [g[0] * c - g[1] * s, g[0] * s + g[1] * c, g[2]]; }
  netToGeo(n) { const c = Math.cos(this.net), s = Math.sin(this.net); return [n[0] * c - n[1] * s, n[0] * s + n[1] * c, n[2]]; }
  netGcPlane(d) {   // the net's great circle through d: the plane holding the net's N-S axis and d
    const n = this.geoToNet(d); let c = cross([0, 1, 0], n); if (c[0] * c[0] + c[2] * c[2] < 1e-10) c = [1, 0, 0];
    const [t, p] = tp(this.netToGeo(c)); return [(t + 180) % 360, 90 - p];
  }
  whole(shift, u, v) {
    const d = lineVec(...netToTp(u, v));
    if (!shift) return { kind: 'plane', a: this.netGcPlane(d) };
    let half = Math.acos(clamp(this.geoToNet(d)[1], -1, 1)) / D, ax = ((-this.net / D) % 360 + 720) % 360;
    if (half > 90) { half = 180 - half; ax = (ax + 180) % 360; }
    return { kind: 'small', a: [ax, 0, half] };
  }
  traceBegin() {
    const n = this.geoToNet(lineVec(...netToTp(this.pu, this.pv)));
    let w = [n[0], 0, n[2]], l = Math.hypot(w[0], w[2]); if (l < 1e-5) { w = [1, 0, 0]; l = 1; }
    this.tw = [w[0] / l, 0, w[2] / l]; this.phi0 = Math.atan2(n[0] * this.tw[0] + n[2] * this.tw[2], n[1]);
    this.alpha = Math.acos(clamp(n[1], -1, 1)); this.psi0 = Math.atan2(n[2], n[0]); this.tracing = true;
  }
  traceUpdate(u, v, mods) {
    this.lu = u; this.lv = v; this.liveMods = mods;
    if (mods & 2) this.live = this.whole(mods & 1, this.pu, this.pv);
    else {
      const n = this.geoToNet(lineVec(...netToTp(u, v)));
      if (!(mods & 1)) {
        const phi = clamp(Math.atan2(n[0] * this.tw[0] + n[2] * this.tw[2], n[1]), 0, Math.PI), at = f => [this.tw[0] * Math.sin(f), Math.cos(f), this.tw[2] * Math.sin(f)];
        this.live = { kind: 'arc', a: [...tp(this.netToGeo(at(this.phi0))), ...tp(this.netToGeo(at(phi)))] };
      } else this.live = { kind: 'sarc', a: [((-this.net / D) % 360 + 720) % 360, this.alpha / D, this.psi0, clamp(Math.atan2(n[2], n[0]), 0, Math.PI)] };
    }
    this.drawInk(); this.say();
  }
  // ---------------------------------------------------------------- the ink: the index, then the plot (net.js pencil)
  drawInk() {
    const tex = this.S.inkTex, x = tex.userData.x, w = tex.userData.c.width, S = this.S, m = 1 - S.DIMS.NETR / (S.DIMS.SCREEN / 2), c = w / 2, R = c * (1 - m);
    x.clearRect(0, 0, w, w);
    x.strokeStyle = 'rgba(200,40,40,0.95)'; x.lineWidth = w * 0.004; x.lineCap = 'round';
    x.beginPath(); x.moveTo(c, c - R * 1.1); x.lineTo(c, c - R * 0.93); x.stroke();
    x.fillStyle = 'rgba(200,40,40,0.95)'; x.font = `700 ${w * 0.035}px Georgia, serif`; x.textAlign = 'left'; x.fillText('N', c + w * 0.015, c - R * 0.95);
    const draw = (it, i) => this.drawItem(x, w, m, it, i);
    this.items.forEach(draw); if (this.live) draw(this.live, this.items.length);
    tex.needsUpdate = true; this.p.dirty = true;
  }
  curve(x, w, m, dirs, width, seed) {   // projected; broken where it crosses to the other side of the net (it wraps)
    let run = [];
    const flush = () => { if (run.length > 1) pencil(x, w, run, { margin: m, seed, width, alpha: 0.9 }); run = []; };
    for (const d of dirs) { const o = project(d); if (run.length && (o[0] - run.at(-1)[0]) ** 2 + (o[1] - run.at(-1)[1]) ** 2 > 0.25) flush(); run.push(o); }
    flush();
  }
  drawItem(x, w, m, it, i) {
    if (it.kind === 'line') return dot(x, w, project(lineVec(...it.a)), { margin: m, r: 0.0085 });
    if (it.kind === 'plane') return pencil(x, w, greatCircle(...it.a), { margin: m, seed: 3 + i, width: 0.0045, alpha: 0.9 });
    if (it.kind === 'arc') { const a = lineVec(it.a[0], it.a[1]), b = lineVec(it.a[2], it.a[3]), om = Math.acos(clamp(dot3(a, b), -1, 1)), so = Math.sin(om), dirs = [];
      for (let k = 0; k <= 90; k++) { const t = k / 90, ka = so > 1e-5 ? Math.sin((1 - t) * om) / so : 1 - t, kb = so > 1e-5 ? Math.sin(t * om) / so : t; dirs.push(a.map((v, j) => v * ka + b[j] * kb)); }
      return this.curve(x, w, m, dirs, 0.0045, 7 + i); }
    const T = it.a[0] * D, e0 = [Math.sin(T), Math.cos(T), 0], e1 = [Math.cos(T), -Math.sin(T), 0], e2 = [0, 0, 1], dirs = [];
    if (it.kind === 'small') { const h = it.a[2] * D; for (let k = 0; k <= 180; k++) { const t = 2 * Math.PI * k / 180; dirs.push(e0.map((v, j) => v * Math.cos(h) + (e1[j] * Math.cos(t) + e2[j] * Math.sin(t)) * Math.sin(h))); } }
    else { const h = it.a[1] * D; for (let k = 0; k <= 90; k++) { const ps = it.a[2] + (it.a[3] - it.a[2]) * k / 90; dirs.push(e0.map((v, j) => v * Math.cos(h) + (e1[j] * Math.cos(ps) + e2[j] * Math.sin(ps)) * Math.sin(h))); } }
    this.curve(x, w, m, dirs, 0.004, 11 + i);
  }
  // ---------------------------------------------------------------- input
  pick(ev) {   // the pointer -> where it meets the acetate, in net units (u east, v north), and which zone
    const cv = this.p.renderer.domElement, r = cv.getBoundingClientRect();
    const ndc = new THREE.Vector2(((ev.clientX - r.left) / r.width) * 2 - 1, -((ev.clientY - r.top) / r.height) * 2 + 1);
    const ink = this.S.inkMesh(), ray = new THREE.Raycaster(); ray.setFromCamera(ndc, this.stage.camera);
    ink.updateMatrixWorld(true);
    const plane = new THREE.Plane().setFromNormalAndCoplanarPoint(new THREE.Vector3(0, 0, 1).transformDirection(ink.matrixWorld), new THREE.Vector3().setFromMatrixPosition(ink.matrixWorld));
    const hit = ray.ray.intersectPlane(plane, new THREE.Vector3()); if (!hit) return { zone: 'out' };
    const l = ink.worldToLocal(hit), u = l.x / this.S.DIMS.NETR, v = l.y / this.S.DIMS.NETR, rr = Math.hypot(u, v);
    return { u, v, zone: rr <= 1 ? 'net' : rr <= 1.13 ? 'rim' : Math.abs(l.x) <= 60 && Math.abs(l.y) <= 60 ? 'board' : 'out' };
  }
  mods(ev) { return (ev.shiftKey ? 1 : 0) | (ev.ctrlKey || ev.metaKey ? 2 : 0); }
  bind() {
    const cv = this.p.renderer.domElement, doc = this.p.doc;
    this.h = {
      down: ev => { if (this.dir || ev.button !== 0) return; const q = this.pick(ev);
        if (q.zone === 'net' || q.zone === 'rim') { ev.preventDefault(); ev.stopImmediatePropagation(); }   // the board outside still drags the window
        if (q.zone === 'rim' || (q.zone === 'net' && ev.altKey)) { this.turning = { from: Math.atan2(q.v, q.u), net: this.net }; cv.setPointerCapture(ev.pointerId); }
        else if (q.zone === 'net') { this.press = { x: ev.clientX, y: ev.clientY }; this.pu = q.u; this.pv = q.v; this.tracing = false; cv.setPointerCapture(ev.pointerId); } },
      move: ev => { const q = this.pick(ev);
        if (this.turning && q.zone !== 'out') { this.net = this.turning.net + Math.atan2(q.v, q.u) - this.turning.from; this.say(); return; }
        if (this.press) { if (!this.tracing && Math.hypot(ev.clientX - this.press.x, ev.clientY - this.press.y) > 4) this.traceBegin();
          if (this.tracing) { let { u, v } = q; const r = Math.hypot(u, v); if (r > 1) { u /= r; v /= r; } this.traceUpdate(u, v, this.mods(ev)); return; } }
        this.hover = q.zone === 'net' ? q : null; this.say(); },
      up: ev => {
        if (this.turning) { this.turning = null; return; }
        if (!this.press) return; this.press = null;
        if (this.tracing) { this.tracing = false; if (this.mods(ev) !== this.liveMods) this.traceUpdate(this.lu, this.lv, this.mods(ev));
          const L = this.live; this.live = null; if (L && (L.kind === 'plane' || L.kind === 'small' || Math.abs((L.a[3] ?? 0) - (L.a[2] ?? 0)) > 0.002 || Math.abs(L.a[1] - L.a[3]) > 0.05)) this.items.push(L); this.drawInk(); this.say(); return; }
        const m = this.mods(ev); this.items.push(m & 2 ? this.whole(m & 1, this.pu, this.pv) : { kind: 'line', a: netToTp(this.pu, this.pv) }); this.drawInk(); this.say(); },
      wheel: ev => { if (this.dir) return; ev.preventDefault(); this.net += Math.sign(-ev.deltaY) * (ev.shiftKey ? 10 : 1) * D; this.say(); },
      key: ev => {
        if (ev.type === 'keyup') { if (this.tracing && this.mods(ev) !== this.liveMods) this.traceUpdate(this.lu, this.lv, this.mods(ev)); return; }
        if (this.tracing && (ev.key === 'Shift' || ev.key === 'Control')) { this.traceUpdate(this.lu, this.lv, this.mods(ev)); return; }
        if (ev.key === 'Escape') { if (this.tracing) { this.tracing = false; this.press = null; this.live = null; this.drawInk(); } else this.finish({ submitted: false }); }
        else if (ev.key === 'Enter') this.finish({ submitted: true, plot: this.plot() });
        else if (ev.key === 'ArrowLeft') this.net += (ev.shiftKey ? 10 : 1) * D;
        else if (ev.key === 'ArrowRight') this.net -= (ev.shiftKey ? 10 : 1) * D;
        else if (ev.key.toLowerCase() === 'n') this.net = 0;
        else if (ev.key.toLowerCase() === 'z' && (ev.ctrlKey || ev.metaKey)) { this.items.pop(); this.drawInk(); }
        else return;
        ev.preventDefault(); this.say(); },
      menu: ev => { ev.preventDefault(); ev.stopImmediatePropagation(); this.menu(ev); },
    };
    cv.addEventListener('pointerdown', this.h.down, true); cv.addEventListener('pointermove', this.h.move); cv.addEventListener('pointerup', this.h.up);
    cv.addEventListener('wheel', this.h.wheel, { passive: false }); cv.addEventListener('contextmenu', this.h.menu, true);
    doc.addEventListener('keydown', this.h.key); doc.addEventListener('keyup', this.h.key);
    cv.style.cursor = 'crosshair';
  }
  unbind() {
    const cv = this.p.renderer.domElement, doc = this.p.doc;
    cv.removeEventListener('pointerdown', this.h.down, true); cv.removeEventListener('pointermove', this.h.move); cv.removeEventListener('pointerup', this.h.up);
    cv.removeEventListener('wheel', this.h.wheel); cv.removeEventListener('contextmenu', this.h.menu, true);
    doc.removeEventListener('keydown', this.h.key); doc.removeEventListener('keyup', this.h.key);
    cv.style.cursor = '';
  }
  menu(ev) {
    this.p.el.querySelector('.menu')?.remove();
    const m = this.p.doc.createElement('div'); m.className = 'menu';
    const item = (label, fn, on = true) => { const d = this.p.doc.createElement('div'); d.textContent = label; if (!on) d.style.opacity = 0.4; else d.onclick = () => { m.remove(); fn(); }; m.appendChild(d); };
    item('Undo (Ctrl+Z)', () => { this.items.pop(); this.drawInk(); }, this.items.length > 0);
    item('Clear the acetate', () => { this.items = []; this.drawInk(); }, this.items.length > 0);
    item('Turn the net back to north (N)', () => { this.net = 0; this.say(); }, this.net !== 0);
    m.appendChild(this.p.doc.createElement('hr'));
    item('Submit (Enter)', () => this.finish({ submitted: true, plot: this.plot() }));
    item('Close (Esc)', () => this.finish({ submitted: false }));
    this.p.el.appendChild(m);
    const away = e => { if (!m.contains(e.target)) { m.remove(); this.p.doc.removeEventListener('pointerdown', away, true); } };
    this.p.doc.addEventListener('pointerdown', away, true);
  }
  say() {
    const turn = ((-this.net / D) % 360 + 720) % 360, L = this.live;
    let at = '';
    if (this.tracing && L) at = L.kind === 'arc' ? `tracing ${angleBetween(L.a.slice(0, 2), L.a.slice(2)).toFixed(0)}° along the net's great circle`
      : L.kind === 'sarc' ? `tracing ${(Math.abs(L.a[3] - L.a[2]) / D).toFixed(0)}° along the net's small circle`
      : L.kind === 'plane' ? `the whole great circle ${L.a[0].toFixed(0).padStart(3, '0')}/${L.a[1].toFixed(0).padStart(2, '0')} (let go of Ctrl for an arc)` : `the whole small circle (let go of Ctrl for an arc)`;
    else if (this.hover) { const t = netToTp(this.hover.u, this.hover.v), g = this.netGcPlane(lineVec(...t));
      at = `${t[0].toFixed(0).padStart(3, '0')}/${t[1].toFixed(0).padStart(2, '0')} · on great circle ${g[0].toFixed(0).padStart(3, '0')}/${g[1].toFixed(0).padStart(2, '0')}`; }
    this.readout.textContent = `${at ? at + '\n' : ''}net turned ${turn.toFixed(0)}° · ${this.items.length} plotted\nclick: point · drag: trace · Ctrl: whole · Shift: small · Alt+drag: turn`;
    this.p.dirty = true;
  }
  plot() {
    const out = { net: 'schmidt (equal-area, lower hemisphere)', net_turn_deg: +(((-this.net / D) % 360 + 720) % 360).toFixed(1), lines: [], planes: [], arcs: [], small_circles: [], small_circle_arcs: [] };
    const r = v => +v.toFixed(1);
    for (const it of this.items) {
      if (it.kind === 'line') out.lines.push({ trend: r(it.a[0]), plunge: r(it.a[1]) });
      else if (it.kind === 'plane') out.planes.push({ dip_direction: r(it.a[0]), dip: r(it.a[1]) });
      else if (it.kind === 'arc') out.arcs.push({ from: { trend: r(it.a[0]), plunge: r(it.a[1]) }, to: { trend: r(it.a[2]), plunge: r(it.a[3]) }, angle: r(angleBetween(it.a.slice(0, 2), it.a.slice(2))) });
      else if (it.kind === 'small') out.small_circles.push({ axis: { trend: r(it.a[0]), plunge: 0 }, half_angle: r(it.a[2]) });
      else out.small_circle_arcs.push({ axis: { trend: r(it.a[0]), plunge: 0 }, half_angle: r(it.a[1]), turned: r((it.a[3] - it.a[2]) / D) });
    }
    return out;
  }
}
