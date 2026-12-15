// Mr Variogram: the rig, the animations and the three.js model, shared by his authoring page (index.html: preview,
// export for Blender) and the web player (../web/). Page units: x right, y up, z toward the viewer.
import * as THREE from 'three';
import { P, clamp, lerp, sm, V3, hash, makeSweep, tubeAlong, blink, compileAnims, sampleAnim } from '../agentkit/agentkit.js';
// ---------------- palette (shared with Blender through frames.json) ----------------
export const COL = { body: '#e8603f', gold: '#e8b32a', dot: '#3f7ee0', white: '#f7f3ec', black: '#1b1719', brow: '#3a2a26',
  pad: '#f4efe2', ink: '#3a3f6a', dyn: '#d8382c', plane: '#f6f3ea' };

// ---------------- the variogram and the rig ----------------
export const MODELS = [r => r < 1 ? 1.5 * r - 0.5 * r ** 3 : 1, r => 1 - Math.exp(-3 * r), r => 1 - Math.exp(-3 * r * r),   // spherical, exponential, gaussian,
  r => Math.min(r, 1), r => 1 - Math.exp(-1.1 * r) * Math.cos(5.3 * r)];                                                // linear, hole effect (GetTechy)
export const model = (r, mm) => { const i = clamp(Math.floor(mm), 0, MODELS.length - 2), f = clamp(mm - i, 0, 1); return lerp(MODELS[i](r), MODELS[i + 1](r), f); };
export const gammaOf = (h, p) => p.nug + (p.sill - p.nug) * model(h / Math.max(1, p.rng), p.mm);
export const REST = { tx: 0, ty: 0, ry: 0, rz: 0, sq: 0, sw: 0, nug: 3, sill: 70, rng: 45, mm: 0, len: 1.9,
  armA: 0, armC: 0, armZ: 0, eh: 0.82, hx: 0, hy: 0, hz: 0, lx: 0, ly: 0, es: 1, ps: 1, bl: 0, brow: 0, browL: 0, browR: 0, tilt: 0,
  track: 0, dotJ: 0.3, dotF: 0, dotO: 0, dotS: 1, dotY: 0, dotG: 0, dotK: 0, gold: 0, zz: 0, zzT: 0, gs: 1,
  ell: 0, ellA: 0, pad: 0, padW: 0, map: 0, mapY: 0, plane: 0, planeT: 0, ros: 0, rosA: 0, blk: 0, blkK: 0, dyn: 0,
  art: 0, artA: 1, sim: 0, simD: 0 };
export const LR = 2.6, NL = 120, DOTH = [10, 21, 33, 58, 74], DOTD = [-11, 9, -10, -14, -7];
// GetArtsy: each dot blooms into a blob of paint; the blobs blend into a smooth (kriging-ish) surface on a clay slab behind him
export const ARTV = [0.15, 0.7, 0.35, 1.0, 0.55], ARTPAL = ['#2f4b9a', '#3f9fd0', '#6cc56a', '#e8d14a', '#f29a3a'];
export const ARTG = { x0: -28, x1: 118, y0: -12, y1: 114, nx: 74, ny: 64, z: -18, R: 40, edge: 8, kw: 22, relief: 6 };
export const artSeeds = () => DOTH.map((h, i) => [h, gammaOf(h, REST) + DOTD[i], ARTV[i], i * 0.11]);
export function artAt(x, y, bloom, seeds) { let a = 0, ws = 0, vs = 0;
  seeds.forEach(([sx, sy, v, d], i) => { const dx = x - sx, dy = y - sy, dist = Math.hypot(dx, dy), th = Math.atan2(dy, dx);
    const R = ARTG.R * sm(0, 1, clamp((bloom - d) / (1 - 0.44), 0, 1)) * (1 + 0.1 * Math.sin(5 * th + i * 1.7) + 0.06 * Math.sin(9 * th - i));
    a = Math.max(a, clamp((R - dist) / ARTG.edge, 0, 1)); const w = Math.exp(-((dist / ARTG.kw) ** 2)) + 1e-4; ws += w; vs += w * v; });
  return [vs / ws, a]; }
// GetWizardy: conditional simulation. Four ghost realisations fan out from the origin (other sills, ranges) and dance in canon
export const SIMS = [{ rz: 0.2, sill: 0.78, rng: 0.98, ph: 1.0, z: -12 }, { rz: 0.1, sill: 0.9, rng: 0.82, ph: 2.0, z: -6 },
  { rz: -0.1, sill: 1.06, rng: 0.92, ph: 3.0, z: -6 }, { rz: -0.2, sill: 1.12, rng: 1.15, ph: 4.0, z: -12 }];
export const dance = (p, t, ph) => { const w = t / 1000 * 2 * P / 1.2 + ph, k = p.simD;   // one sway per 1.2 s, a bounce on every beat
  return { ...p, sw: p.sw + k * 0.16 * Math.sin(w), hz: p.hz + k * 0.2 * Math.sin(w + 0.7), ty: p.ty + k * 5 * Math.abs(Math.sin(w)), armA: p.armA + k * 0.35 * Math.sin(w + 1.2) }; };
export const PROP = { pad: V3(80, 30, 8), map: V3(84, 28, 4), ros: V3(84, 34, 4), blk: V3(80, 14, 0), plane0: V3(92, 74, 4), dyn: V3(66, 40, 6) };
// the rig: params -> world-space geometry (page units: x right, y up, z toward the viewer). The page and Blender both draw this.
export function rig(p, t) {
  const p0 = p; if (p.simD > 0) p = dance(p, t, 0);
  const pts = [], rad = [], root = p.rng * 1.02, L = p.rng * p.len, c = Math.cos(p.rz), s = Math.sin(p.rz);
  const at = h => { let x = h, y = gammaOf(h, p); y *= 1 - p.sq; x += p.sw * Math.sin(P * clamp(h / p.rng, 0, 1)) * 10;
    return V3(p.tx + x * c - y * s, p.ty + x * s + y * c, 0); };
  for (let i = 0; i < NL; i++) { const h = L * i / (NL - 1);
    if (h <= root || i === 0) { pts.push(at(h)); continue; }
    // the arm: past the range the line bends (armA at its root, curl armC along it, armZ toward the viewer)
    const u = (h - root) / (L - root), prevH = L * (i - 1) / (NL - 1), seg = at(h).sub(at(prevH)), w = sm(0, 0.35, u);
    seg.applyAxisAngle(V3(0, 0, 1), p.armA * w + p.armC * u).applyAxisAngle(V3(0, 1, 0), -p.armZ * w);
    pts.push(pts[i - 1].clone().add(seg)); }
  for (let i = 0; i < NL; i++) rad.push(LR * (1 + (p.sq > 0 ? p.sq * 0.6 : 0)));
  // eyes: perched on the shoulder, a little above the line
  const eh = p.eh * p.rng, A = at(eh).add(V3(0, LR + 5.8, 0));
  const q = new THREE.Quaternion().setFromEuler(new THREE.Euler(p.hx, p.hy, p.hz + p.rz * 0.5));
  const eyes = [-1, 1].map(side => { const c0 = V3(side * 4.6, 0, 0).applyQuaternion(q).add(A);
    let yaw = clamp(side * -0.06 + p.lx / 5.2, -1.1, 1.1), pitch = clamp(p.ly / 6.2, -1.0, 1.0);
    return { c: c0, r: [5.2 * p.es, 6.2 * p.es, 5.2 * p.es], q, yaw, pitch, ps: p.ps, bl: clamp(p.bl, 0, 1) }; });
  const brows = [-1, 1].map(side => { const y = 8.6 + p.brow + (side < 0 ? p.browL : p.browR) + (p.es - 1) * 5.5, ti = side < 0 ? -p.tilt : p.tilt;
    return [[-3, -0.4], [0, 1.0], [3, -0.4]].map(([bx, by]) => V3(side * 4.6 + bx * Math.cos(ti) - by * Math.sin(ti), y + bx * Math.sin(ti) + by * Math.cos(ti), 1.5).applyQuaternion(q).add(A)); });
  // the dots: at their lags, jiggling; orbiting his eyes; or, as pure nugget, all at the sill (dotK)
  const dots = DOTH.map((h, i) => { const base = V3(h, gammaOf(h, REST) + DOTD[i], 6), ph = t / 1000 * 2.2 + i * 1.7;
    base.y += p.dotJ * 1.6 * Math.sin(ph) + p.dotY * (1 + 0.4 * Math.sin(i * 2.1)) * Math.max(0, Math.sin(t / 1000 * 3 + i * 0.6));
    const ang = t / 1000 * 2.4 + i * 2 * P / DOTH.length, orb = V3(A.x + Math.cos(ang) * 22, A.y + 4 + Math.sin(ang * 2) * 4, Math.sin(ang) * 16);
    const heap = V3(h, p.sill * (1 - p.sq) + p.ty + DOTD[i] * 0.3, 6);   // pure nugget: every lag at the sill (dotK)
    const c0 = base.clone().lerp(orb, clamp(p.dotO, 0, 1)).lerp(heap, clamp(p.dotK, 0, 1)), tt = t / 1000;
    if (p.dotF) c0.add(V3(5 * Math.sin(tt * 0.8 + i * 1.9), 4 * Math.sin(tt * 1.1 + i * 2.7) + 2.5, 3 * Math.sin(tt * 0.6 + i)).multiplyScalar(p.dotF));   // floaty drift
    return { c: c0, r: 3.3 * p.dotS, gold: p.dotG, spin: p.dotF * (tt * 0.7 + i * 1.3) }; });
  if (p.track > 0 && trackTarget) eyes.forEach(e => { const d = trackTarget.clone().sub(e.c).applyQuaternion(q.clone().invert());
    e.yaw = lerp(e.yaw, clamp(Math.atan2(d.x, d.z), -1, 1), p.track); e.pitch = lerp(e.pitch, clamp(Math.atan2(d.y, Math.hypot(d.x, d.z)), -0.8, 0.9), p.track); });
  const zs = p.zz > 0.01 ? [0, 1, 2].map(k => { const ph = ((p.zzT / 3 + k / 3) % 1 + 1) % 1;
    return { kind: 'z', c: A.clone().add(V3(10 + 8 * ph + 2 * Math.sin(ph * 6), 10 + 15 * ph, 4)), size: 5 + 6 * ph, a: p.zz * Math.sin(ph * P) }; }) : [];
  // the realisations: each is the same rig with its own sill/range/tilt, dancing on its own beat (its phase), pushed back in depth
  const clones = p0.sim > 0.01 ? SIMS.map(c => { const dz = V3(0, 0, c.z * p0.sim);
    const q = dance({ ...p0, sim: 0, rz: p0.rz + c.rz * p0.sim, sill: p0.sill * lerp(1, c.sill, p0.sim), rng: p0.rng * lerp(1, c.rng, p0.sim),
      lx: p0.lx + 2.5 * Math.sin(c.ph * 2.3) * p0.sim }, t, c.ph); q.simD = 0;
    const D = rig(q, t);
    return { line: { pts: D.line.pts.map(v => v.add(dz)), rad: D.line.rad }, eyes: D.eyes.map(e => ({ ...e, c: e.c.add(dz) })), brows: D.brows.map(b => b.map(v => v.add(dz))), a: 0.36 * p0.sim }; }) : [];
  return { gs: p.gs, line: { pts, rad, gold: p.gold }, eyes, brows, dots, zs, clones,
    props: { ell: [p.ell, p.ellA], pad: [p.pad, p.padW], map: [p.map, p.mapY], plane: [p.plane, p.planeT], ros: [p.ros, p.rosA], blk: [p.blk, p.blkK], dyn: [p.dyn], ...(p.art > 0.001 ? { art: [p.art, p.artA] } : {}) } };
}
let trackTarget = null;
export const planePath = new THREE.CubicBezierCurve3(PROP.plane0, V3(110, 95, 20), V3(140, 110, 0), V3(190, 125, -60));

// ---------------- the model: three.js meshes for a rig state (materials from clay(colour): preview or real look) ----------------
export function makeView(clay) {
  const world = new THREE.Group();
  const M = Object.fromEntries(Object.entries(COL).map(([k, v]) => [k, clay(v)]));
  const lineM = makeSweep(NL, 16, M.body); world.add(lineM);
  const caps = [0, 1].map(() => { const m = new THREE.Mesh(new THREE.SphereGeometry(1, 16, 10), M.body); world.add(m); return m; });
  const eyeObjs = [0, 1].map(() => { const g = new THREE.Group(), ball = new THREE.Mesh(new THREE.SphereGeometry(1, 32, 20), M.white);
    const pupil = new THREE.Mesh(new THREE.SphereGeometry(1, 20, 12), M.black), lid = new THREE.Mesh(new THREE.SphereGeometry(1.08, 24, 12, 0, 2 * P, 0, P / 2), M.body);
    g.add(ball, lid); world.add(g, pupil); return { g, ball, pupil, lid }; });
  const browObjs = [0, 1].map(() => { const m = new THREE.Mesh(new THREE.BufferGeometry(), M.brow); world.add(m); return m; });
  const dotObjs = DOTH.map(() => { const m = new THREE.Mesh(new THREE.SphereGeometry(1, 24, 16), clay(COL.dot)); world.add(m); return m; });
  const propObjs = {
    ell: new THREE.Mesh(new THREE.TorusGeometry(1, 0.035, 8, 64), clay('#7a6fd8')),
    pad: new THREE.Group(), map: new THREE.Group(), plane: new THREE.Mesh(new THREE.ConeGeometry(4, 12, 3).rotateX(P / 2), M.plane),
    ros: new THREE.Group(), blk: new THREE.Group(), dyn: new THREE.Mesh(new THREE.CylinderGeometry(2, 2, 12, 16), M.dyn) };
  { const pd = new THREE.Mesh(new THREE.BoxGeometry(24, 1.2, 17), M.pad); propObjs.pad.add(pd); propObjs.pad.rotation.x = 0.9;
    for (let i = 0; i < 5; i++) { const l = new THREE.Mesh(new THREE.BoxGeometry(16, 0.6, 0.8), M.ink); l.position.set(-1, 0.9, -5 + i * 2.6); l.userData.i = i; propObjs.pad.add(l); }
    const heat = ['#2b5fbf', '#3f9fd0', '#6cc56a', '#f0c63a', '#e8603f'];
    for (let i = 0; i < 25; i++) { const m = new THREE.Mesh(new THREE.BoxGeometry(4, 4, 1.6), clay(heat[Math.floor(hash(i, 2, 5) * 5)])); m.position.set((i % 5 - 2) * 4.3, (Math.floor(i / 5) - 2) * 4.3, 0); propObjs.map.add(m); }
    for (let i = 0; i < 8; i++) { const L = 8 + 9 * hash(i, 7, 1), m = new THREE.Mesh(new THREE.CapsuleGeometry(1.6, L, 4, 8), clay(['#e8603f', '#f0c63a', '#3f7ee0', '#6cc56a'][i % 4]));
      m.position.set(Math.cos(i * P / 4) * L / 2, Math.sin(i * P / 4) * L / 2, 0); m.rotation.z = i * P / 4 - P / 2; propObjs.ros.add(m); }
    for (let i = 0; i < 48; i++) { const m = new THREE.Mesh(new THREE.BoxGeometry(3.8, 3.8, 3.8), clay(heat[Math.floor(hash(i, 4, 9) * 5)]));
      m.position.set((i % 4 - 1.5) * 4, Math.floor(i / 16) * 4 + 2, (Math.floor(i / 4) % 4 - 1.5) * 4); m.userData.i = i; propObjs.blk.add(m); } }
  Object.values(propObjs).forEach(o => world.add(o));
  const ghostM = { body: clay(COL.body), white: clay(COL.white), black: clay(COL.black) }; Object.values(ghostM).forEach(m => { m.transparent = true; m.depthWrite = false; });
  const ghosts = SIMS.map(() => { const line = makeSweep(NL, 12, ghostM.body), eyes = [0, 1].map(() => new THREE.Mesh(new THREE.SphereGeometry(1, 20, 12), ghostM.white)),
    pupils = [0, 1].map(() => new THREE.Mesh(new THREE.SphereGeometry(1, 12, 8), ghostM.black)); world.add(line, ...eyes, ...pupils); return { line, eyes, pupils }; });
  const artGeo = new THREE.PlaneGeometry(1, 1, ARTG.nx - 1, ARTG.ny - 1); artGeo.setAttribute('color', new THREE.BufferAttribute(new Float32Array(ARTG.nx * ARTG.ny * 4), 4));
  const artMesh = new THREE.Mesh(artGeo, new THREE.MeshLambertMaterial({ vertexColors: true, transparent: true, depthWrite: false, side: THREE.DoubleSide })); world.add(artMesh);
  const artPal = ARTPAL.map(c => new THREE.Color(c)), ART_SEEDS = artSeeds();
  const artColor = v => { const x = clamp(v, 0, 1) * (artPal.length - 1), i = Math.min(artPal.length - 2, Math.floor(x)); return artPal[i].clone().lerp(artPal[i + 1], x - i); };
  const fxSprites = Array.from({ length: 16 }, () => { const s = new THREE.Sprite(new THREE.SpriteMaterial({ color: '#ffe9a8', transparent: true, depthTest: false })); s.visible = false; world.add(s); return s; });
  function draw(R) {
    world.visible = R.gs > 0.01; const gs = Math.max(0.001, R.gs); world.scale.setScalar(gs); world.position.set(30 * (1 - gs), 0, 0);
    tubeAlong(lineM, R.line.pts, u => R.line.rad[Math.round(u * (NL - 1))]);
    lineM.material.color.set(COL.body).lerp(new THREE.Color(COL.gold), R.line.gold);
    caps[0].position.copy(R.line.pts[0]); caps[1].position.copy(R.line.pts[NL - 1]); caps.forEach(c => { c.scale.setScalar(R.line.rad[0]); c.material = lineM.material; });
    R.eyes.forEach((e, i) => { const o = eyeObjs[i]; o.g.position.copy(e.c); o.g.quaternion.copy(e.q); o.g.scale.set(...e.r);
      o.lid.visible = e.bl > 0.02; o.lid.rotation.x = -P / 2 + e.bl * P * 0.98; o.lid.material = lineM.material;
      const d = V3(Math.sin(e.yaw) * Math.cos(e.pitch), Math.sin(e.pitch), Math.cos(e.yaw) * Math.cos(e.pitch));
      o.pupil.position.copy(V3(d.x * e.r[0] * 0.93, d.y * e.r[1] * 0.93, d.z * e.r[2] * 0.93).applyQuaternion(e.q).add(e.c));
      const n = V3(d.x / e.r[0], d.y / e.r[1], d.z / e.r[2]).normalize().applyQuaternion(e.q);
      o.pupil.quaternion.setFromUnitVectors(V3(0, 0, 1), n); o.pupil.scale.set(2.3 * e.ps, 3.0 * e.ps, 1.0); o.pupil.visible = e.bl < 0.55; });
    R.brows.forEach((b, i) => { browObjs[i].geometry.dispose(); browObjs[i].geometry = new THREE.TubeGeometry(new THREE.QuadraticBezierCurve3(...b), 16, 0.85, 8); });
    R.dots.forEach((d, i) => { const m = dotObjs[i]; m.position.copy(d.c); m.scale.setScalar(Math.max(0.001, d.r)); m.visible = d.r > 0.05; m.material.color.set(COL.dot).lerp(new THREE.Color(COL.gold), d.gold); });
    const pr = R.props;
    { const [k, a] = pr.ell; propObjs.ell.visible = k > 0.01; propObjs.ell.position.set(40, 48, 2); propObjs.ell.scale.set(38 * k, 22 * k, 38 * k); propObjs.ell.rotation.z = a; }
    { const [k, w] = pr.pad; propObjs.pad.visible = k > 0.01; propObjs.pad.position.copy(PROP.pad); propObjs.pad.scale.setScalar(Math.max(0.001, k));
      propObjs.pad.children.forEach(c => { if (c.userData.i !== undefined) { const f = clamp(w * 5 - c.userData.i, 0, 1); c.visible = f > 0; c.scale.x = Math.max(0.001, f); c.position.x = -1 - 8 * (1 - f); } }); }
    { const [k, y] = pr.map; propObjs.map.visible = k > 0.01; propObjs.map.position.copy(PROP.map).add(V3(0, -20 * (1 - y), 0)); propObjs.map.scale.setScalar(Math.max(0.001, k)); }
    { const [k, tt] = pr.plane; propObjs.plane.visible = k > 0.01; planePath.getPoint(clamp(tt, 0, 1), propObjs.plane.position); propObjs.plane.scale.setScalar(Math.max(0.001, k));
      propObjs.plane.lookAt(propObjs.plane.position.clone().add(planePath.getTangent(Math.min(0.999, clamp(tt, 0, 1))))); }
    { const [k, a] = pr.ros; propObjs.ros.visible = k > 0.01; propObjs.ros.position.copy(PROP.ros); propObjs.ros.scale.setScalar(Math.max(0.001, k)); propObjs.ros.rotation.z = a; }
    { const [k, kk] = pr.blk; propObjs.blk.visible = k > 0.01; propObjs.blk.position.copy(PROP.blk); propObjs.blk.scale.setScalar(Math.max(0.001, k));
      propObjs.blk.children.forEach(c => c.visible = c.userData.i < kk * 48); }
    { const [k] = pr.dyn; propObjs.dyn.visible = k > 0.01; propObjs.dyn.position.copy(PROP.dyn); propObjs.dyn.scale.setScalar(Math.max(0.001, k)); propObjs.dyn.rotation.z = 0.4; }
    ghosts.forEach((g, k) => { const c = R.clones[k], on = !!c; g.line.visible = on; [...g.eyes, ...g.pupils].forEach(o => o.visible = on); if (!on) return;
      tubeAlong(g.line, c.line.pts, () => c.line.rad[0]); Object.values(ghostM).forEach(m => m.opacity = c.a);
      c.eyes.forEach((e, i) => { g.eyes[i].position.copy(e.c); g.eyes[i].quaternion.copy(e.q); g.eyes[i].scale.set(...e.r);
        const d = V3(Math.sin(e.yaw) * Math.cos(e.pitch), Math.sin(e.pitch), Math.cos(e.yaw) * Math.cos(e.pitch));
        g.pupils[i].position.copy(V3(d.x * e.r[0] * 0.93, d.y * e.r[1] * 0.93, d.z * e.r[2] * 0.93).applyQuaternion(e.q).add(e.c)); g.pupils[i].scale.set(2.3, 3, 1.4); }); });
    { const art = R.props.art; artMesh.visible = !!art; if (art) { const [bloom, alpha] = art, pos = artGeo.attributes.position, col = artGeo.attributes.color;
      for (let j = 0, n = 0; j < ARTG.ny; j++) for (let i = 0; i < ARTG.nx; i++, n++) {
        const x = lerp(ARTG.x0, ARTG.x1, i / (ARTG.nx - 1)), y = lerp(ARTG.y1, ARTG.y0, j / (ARTG.ny - 1)), [v, a] = artAt(x, y, bloom, ART_SEEDS), c = artColor(v);
        pos.setXYZ(n, x, y, ARTG.z + ARTG.relief * v * a); col.setXYZW(n, c.r, c.g, c.b, a * alpha); }
      pos.needsUpdate = col.needsUpdate = true; artGeo.computeVertexNormals(); } }
    fxSprites.forEach(s => s.visible = false); let n = 0;
    for (const f of [...R.zs, ...(R.fx || [])]) { const s = fxSprites[n++ % fxSprites.length]; s.visible = true; s.position.copy(f.c); s.scale.setScalar(f.size || 6); s.material.opacity = f.a ?? 1; s.material.color.set(f.kind === 'z' ? '#5a5f80' : '#ffe9a8'); }
  }
  return { world, draw };
}

// ---------------- sounds (mksounds.py order) ----------------
export const SOUNDS = ['pop', 'whoosh', 'boing', 'chime', 'tink', 'babble', 'ding', 'kaboom', 'click', 'tada', 'swoosh', 'boop'];
export const EVSOUND = { knock: 'tink', sparkle: 'chime', morph: 'click', blast: 'kaboom' };

// ---------------- animations ----------------
export const CALM = { lx: 0, ly: 0, es: 1, ps: 1, brow: 0, browL: 0, browR: 0, tilt: 0 };
export const BODY0 = { tx: 0, ty: 0, rz: 0, sq: 0, sw: 0, hx: 0, hy: 0, hz: 0, armA: 0, armC: 0, armZ: 0 };
export const GLAD = { brow: 1.6, bl: 0.35, ps: 1.15 };
function look(lx, ly, hy, hx) { return { keys: [[300, { lx, ly, hy, hx, brow: ly > 0 ? 1.4 : 0.4 }, 'o'], ...blink(900), [1500, { lx, ly, hy, hx }, 'l'], [1800, { lx: 0, ly: 0, hy: 0, hx: 0, brow: 0 }, 'io']], exit: 1500 }; }
function gesture(pose, face) { return { keys: [[400, { ...pose, ...face, brow: 2 }, 'b'], [1750, pose, 'l'], ...blink(1100), [2300, { ...BODY0, lx: 0, ly: 0, brow: 0, len: 1.9, sill: 70 }, 'io']], exit: 1750 }; }
const nod = (t, k = 0.12) => [[t, { hx: k }, 'io'], [t + 200, { hx: -0.03 }, 'io'], [t + 380, { hx: 0 }, 'io']];
const sway = (t0, t1, amp = 0.06, per = 900) => { const k = []; for (let t = t0, i = 0; t <= t1; t += per / 2, i++) k.push([t, { rz: i % 2 ? amp : -amp, sw: i % 2 ? 0.08 : -0.08 }, 'io']); return k; };
export const ANIMS = {
  RestPose: { keys: [[0, {}, 'l']] },
  // the plot draws itself: the curve springs up from the floor, the dots pop in
  Show: { keys: [[0, { gs: 0, sill: 6, dotS: 0, bl: 1 }, 'l'], [250, { gs: 1 }, 'o'], [1000, { sill: 70 }, 'e'], [1100, { bl: 0 }, 'o'],
    [700, { dotS: 0 }, 'l'], [1100, { dotS: 1 }, 'b'], [1500, {}, 'l']], events: [[0, 'pop'], [250, 'swoosh'], [700, 'boop']] },
  Hide: { keys: [[200, { sill: 76, es: 1.15, brow: 2 }, 'o'], [550, { sill: 4, dotS: 0, es: 1, bl: 1 }, 'i'], [750, { gs: 0 }, 'i']], events: [[200, 'whoosh']] },
  Explain: { keys: [[250, { hz: 0.1, brow: 1.4, armA: 0.6, armC: 0.5 }, 'o'], [700, { armA: 0.25, armC: 0.2 }, 'io'], [1100, { armA: 0.7, armC: 0.6 }, 'io'],
    ...nod(1400), [1700, { armA: 0.3 }, 'io'], [2200, { ...BODY0, ...CALM }, 'io']] },
  Alert: { keys: [[150, { sill: 86, es: 1.3, ps: 0.75, brow: 4 }, 'o'], [450, { sill: 66 }, 'io'], [650, { sill: 70 }, 'io'], [1000, { es: 1.3, brow: 4 }, 'l'], [1400, CALM, 'io']], events: [[0, 'boop']] },
  Greeting: { keys: [[250, { sq: 0.12 }, 'o'], [450, { ty: 10, sq: -0.1, ...GLAD }, 'o'], [650, { ty: 0, sq: 0.08 }, 'i'], [800, { sq: 0 }, 'io'],
    [1050, { armA: 1.3, armC: 0.9 }, 'b'], [1300, { armA: 1.6 }, 'io'], [1550, { armA: 1.1 }, 'io'], [1800, { armA: 1.5 }, 'io'], [2300, { ...BODY0, ...CALM, bl: 0 }, 'io']],
    events: [[450, 'boing']] },
  GoodBye: { keys: [[300, { armA: 1.3, armC: 0.9, ...GLAD }, 'b'], [550, { armA: 1.6 }, 'io'], [800, { armA: 1.1 }, 'io'], [1050, { armA: 1.5 }, 'io'],
    [1500, { armA: 0, armC: 0, sill: 40, bl: 0.8, brow: 0.5 }, 'io'], [2100, { sill: 40 }, 'l'], [2700, { sill: 70, ...CALM, bl: 0 }, 'io']] },
  Wave: { keys: [[300, { armA: 1.3, armC: 0.9, ...GLAD }, 'b'], [550, { armA: 1.65 }, 'io'], [800, { armA: 1.05 }, 'io'], [1050, { armA: 1.65 }, 'io'], [1300, { armA: 1.05 }, 'io'],
    [1550, { armA: 1.5 }, 'io'], [2000, { ...BODY0, ...CALM, bl: 0 }, 'io'], [2400, {}, 'l']] },
  // taps the screen glass with the end of his arm
  GetAttention: { keys: [[200, { armA: 0.25, sq: 0.08, brow: -0.6 }, 'o'], [420, { armZ: 1.25, armA: 0.1, hx: -0.2, sq: -0.05, brow: 2.2, es: 1.12 }, 'i'],
    [480, { armZ: 1.0 }, 'o'], [580, { armZ: 1.25 }, 'i'], [640, { armZ: 1.0 }, 'o'], [740, { armZ: 1.25 }, 'i'],
    [1000, { armZ: 0, armA: 0, hx: 0, sq: 0, brow: 3.5, es: 1.25 }, 'o'], [2300, { es: 1.25, brow: 3.5 }, 'l'], [2800, CALM, 'io']],
    events: [[420, 'knock'], [580, 'knock'], [740, 'knock']] },
  Congratulate: { keys: [[250, { sq: 0.14 }, 'o'], [520, { ty: 4, sq: -0.06, sill: 70, ...GLAD, armA: 0.45, armC: 0.3 }, 'o'],
    [520, { dotY: 0 }, 'l'], [900, { dotY: 10, dotJ: 1.2 }, 'o'], [1900, { dotY: 0, dotJ: 0.3 }, 'io'],
    [850, { ty: 5 }, 'io'], [1100, { ty: 0, sq: 0.12, sill: 70 }, 'i'], [1300, { sq: -0.04 }, 'o'], [1450, { sq: 0 }, 'io'], [2600, GLAD, 'l'], [3200, { ...BODY0, ...CALM, bl: 0 }, 'io']],
    events: [[520, 'tada'], [800, 'sparkle', 'eyes'], [1150, 'sparkle', 'dots']] },
  // thinking: the dots orbit his eyes while his model morphs spherical -> exponential -> gaussian (loops)
  Thinking: { keys: [[400, { lx: -2.5, ly: 3, hz: 0.15, browL: 2.4, browR: -0.4, armA: 1.5, armC: 1.1 }, 'io'],
    [900, { dotO: 1 }, 'io'], [1500, { mm: 1 }, 'io'], [2300, { mm: 2 }, 'io'], [2900, { mm: 2, lx: 2, ly: 2.5 }, 'io'], [3100, { mm: 2 }, 'l'],
    [3700, { mm: 0, dotO: 0, ...BODY0, ...CALM }, 'io'], [4100, {}, 'l']],
    events: [[1500, 'morph'], [2300, 'morph'], [3700, 'morph']], loop: { at: 3100, to: 1000, p: 0.55 }, exit: 3100 },
  // a search ellipse sweeps round the data (loops)
  Searching: { keys: [[300, { ly: -1, brow: 1.2 }, 'io'], [350, { ell: 0, ellA: 0 }, 'l'], [700, { ell: 1 }, 'b'], [4600, { ellA: 2 * P }, 'l'],
    [1200, { lx: -3, ly: -2 }, 'io'], [2200, { lx: 3, ly: -1 }, 'io'], [3200, { lx: -1, ly: -3 }, 'io'], [4300, { lx: 2, ly: -2 }, 'io'],
    [4900, { ell: 0, ...CALM }, 'i'], [5300, {}, 'l']], events: [[350, 'pop']], loop: { at: 4300, to: 1000, p: 0.5 }, exit: 4300 },
  // checks the fit: looks at each dot in turn, a little nod for each
  CheckingSomething: (() => { const k = [[300, { brow: 1, ly: -2 }, 'io']]; DOTH.forEach((h, i) => { const t = 600 + i * 650;
      k.push([t, { lx: lerp(-3, 3, i / 4), ly: i === 0 ? -3 : i > 2 ? -1 : 0.5, hz: lerp(0.1, -0.1, i / 4) }, 'io'], ...nod(t + 250, 0.08)); });
    k.push([4100, { ...CALM, hz: 0, browL: 1.8 }, 'io'], [4600, { browL: 0 }, 'io']); return { keys: k, loop: { at: 3900, to: 600, p: 0.4 }, exit: 3900 }; })(),
  // writes on a notepad with the end of his arm
  Writing: (() => { const k = [[300, { ly: -2.5, lx: 3, brow: 0.5 }, 'io'], [350, { pad: 0 }, 'l'], [650, { pad: 1 }, 'b'], [900, { armA: -0.9, armC: -0.6, brow: -0.6, tilt: 0.25 }, 'io'],
    [1000, { padW: 0 }, 'l'], [3600, { padW: 1 }, 'l']];
    for (let t = 1000, i = 0; t <= 3600; t += 160, i++) k.push([t, { armA: -0.9 + (i % 2 ? 0.08 : -0.04), armC: -0.6 + (i % 2 ? -0.06 : 0.04) }, 'io']);
    k.push([3900, { armA: 0, armC: 0, brow: 2, tilt: 0, ...GLAD }, 'io'], [4600, { pad: 1 }, 'l'], [4900, { pad: 0, ...CALM, bl: 0 }, 'i'], [5400, {}, 'l']);
    return { keys: k, events: [[350, 'pop'], [1000, 'click'], [2000, 'click'], [3000, 'click']], exit: 3700 }; })(),
  // saves the data: the dots hop up and gather round him, then settle back
  Save: { keys: [[300, { lx: -2, ly: -2, brow: 1 }, 'io'], [500, { dotY: 0 }, 'l'], [1100, { dotY: 9, dotJ: 0.9 }, 'o'], [1700, { dotO: 0.6 }, 'io'],
    [2600, { dotO: 0.6, ...GLAD }, 'l'], [3200, { dotO: 0, dotY: 0, dotJ: 0.3 }, 'io'], [3800, { ...CALM, bl: 0 }, 'io']], events: [[1100, 'boop'], [2600, 'ding']] },
  // prints a kriged map: a grade map slides up
  Print: { keys: [[300, { lx: 3, ly: -2, brow: 1 }, 'io'], [400, { map: 0, mapY: 0 }, 'l'], [700, { map: 1 }, 'b'], [2200, { mapY: 1 }, 'l'],
    [2500, { ...GLAD }, 'io'], [3600, { map: 1 }, 'l'], [3900, { map: 0, ...CALM, bl: 0 }, 'i'], [4300, {}, 'l']], events: [[400, 'pop'], [700, 'click'], [1300, 'click'], [1900, 'click'], [2500, 'ding']] },
  // flicks a paper plane off with his arm
  SendMail: { keys: [[300, { lx: 3, ly: 1 }, 'io'], [350, { plane: 0, planeT: 0 }, 'l'], [650, { plane: 1 }, 'b'], [1100, { armA: -0.5, armC: -0.4, sq: 0.06 }, 'io'],
    [1250, { armA: 0.9, armC: 0.8, sq: -0.05 }, 'i'], [1250, { planeT: 0, track: 0 }, 'l'], [1450, { track: 1 }, 'io'], [2700, { planeT: 1 }, 'l'], [2650, { track: 1 }, 'l'], [2750, { track: 0, plane: 1 }, 'io'],
    [2760, { plane: 0 }, 'l'], [1700, { ...BODY0 }, 'io'], [3100, { ...GLAD }, 'io'], [3800, { ...CALM, bl: 0 }, 'io']], events: [[350, 'pop'], [1250, 'whoosh']], track: 'plane' },
  // blasts the outlier: dynamite by the far dot, kaboom, the dot is gone (and comes back)
  EmptyTrash: { keys: [[300, { lx: 2.5, ly: -1.5, brow: -0.6, tilt: 0.3 }, 'io'], [500, { dyn: 0 }, 'l'], [800, { dyn: 1 }, 'b'], [1500, { dyn: 1, es: 1.1 }, 'l'],
    [1550, { dyn: 0, dotS: 1 }, 'l'], [1560, { dotS: 0 }, 'l'], [1700, { sq: 0.1, es: 1.3, brow: 3.5, bl: 0 }, 'o'], [2200, { sq: 0, ...GLAD, tilt: 0 }, 'io'],
    [3200, { dotS: 0 }, 'l'], [3500, { dotS: 1 }, 'b'], [4100, { ...CALM, bl: 0 }, 'io']], events: [[500, 'pop'], [1550, 'blast'], [3200, 'pop']] },
  // painting the map: each dot blooms into a blob of paint, the blobs blend into a smooth surface, he admires it like a painter
  GetArtsy: { keys: [[300, { lx: -1.5, ly: -2.5, brow: 1.5, hz: 0.08 }, 'io'], [450, { armA: 1.0, armC: 1.5 }, 'io'],
    [500, { art: 0, artA: 1, dotS: 1 }, 'l'], [800, { dotS: 1.3 }, 'o'], [2300, { art: 1 }, 'l'], [1500, { dotS: 1.1 }, 'io'],
    [700, { armA: 0.6 }, 'io'], [950, { armA: 1.1 }, 'io'], [1200, { armA: 0.6 }, 'io'], [1450, { armA: 1.1 }, 'io'], [1700, { armA: 0.7 }, 'io'],   // dabbing
    [2500, { lx: 0, ly: -1, hz: 0.22, browL: 1.8, browR: -0.3, bl: 0.4, tilt: 0.15, armA: 0.2, armC: 0.4 }, 'io'],   // the painter's squint
    [3100, { hz: -0.18, browL: -0.3, browR: 1.8 }, 'io'], [3600, { hz: 0.05, ...GLAD, browL: 0, browR: 0, tilt: 0 }, 'io'],
    [3800, { artA: 1 }, 'l'], [4400, { artA: 0, dotS: 1 }, 'i'], [4500, { ...BODY0, ...CALM, bl: 0 }, 'io'], [4800, {}, 'l']],
    events: [[550, 'pop'], [750, 'pop'], [950, 'pop'], [1150, 'pop'], [1350, 'pop'], [2500, 'chime'], [3600, 'tada']] },
  // trying on models like outfits: exponential, gaussian, linear (stiff), hole effect (all wavy; the dots recoil), back to spherical, ding
  GetTechy: { keys: [[300, { lx: -2, ly: -2, brow: 1, tilt: 0.2 }, 'io'],
    [700, { mm: 1 }, 'b'], [900, { lx: -2.5, ly: -2.5, brow: -0.4 }, 'io'], [1100, { hy: 0.15 }, 'io'], [1250, { hy: -0.15 }, 'io'], [1400, { hy: 0 }, 'io'],
    [1700, { mm: 2 }, 'b'], [1900, { brow: 0.8, tilt: -0.1 }, 'io'], [2200, { brow: -0.6, tilt: 0.2 }, 'io'],
    [2600, { mm: 3, es: 1.1, sq: -0.04 }, 'b'], [2900, { brow: 0.2 }, 'io'],
    [3400, { mm: 4, sill: 48, es: 1.3, ps: 0.8, brow: 3.5, dotJ: 2.6, dotY: 6, sq: 0 }, 'b'],
    [3600, { sw: 0.12 }, 'io'], [3800, { sw: -0.12 }, 'io'], [4000, { sw: 0.12 }, 'io'], [4200, { sw: 0 }, 'io'], [4250, { mm: 4, sill: 48 }, 'l'],
    [4550, { mm: 0, sill: 70, es: 1, ps: 1, brow: 0.5, dotJ: 0.3, dotY: 0 }, 'b'],
    [5000, { ...GLAD, tilt: 0, lx: 0, ly: 0 }, 'io'], [5600, { ...CALM, bl: 0 }, 'io'], [5800, {}, 'l']],
    events: [[700, 'click'], [1700, 'click'], [2600, 'click'], [3400, 'boing'], [4550, 'click'], [4900, 'ding']] },
  // conditional simulation: with a flourish he splits into four ghost realisations that fan out and dance in canon, then snap back into one
  GetWizardy: { keys: [[300, { lx: 2, ly: 3, brow: 2 }, 'io'], [600, { armA: 1.5, armC: 1.2, sq: 0.06 }, 'b'], [800, { armC: 0.6 }, 'io'],
    [900, { sim: 0, simD: 0 }, 'l'], [1500, { sim: 1 }, 'b'], [1700, { simD: 1, es: 1.15, ...GLAD, lx: 0, ly: 0, armA: 0.2, armC: 0 }, 'io'],
    [3900, { sim: 1, simD: 1 }, 'l'], [4200, { simD: 0 }, 'io'], [4500, { sim: 0, sq: 0.1 }, 'i'], [4700, { sq: -0.05 }, 'o'], [4850, { sq: 0 }, 'io'],
    [5000, { ...BODY0, ...GLAD, es: 1 }, 'io'], [5600, { ...CALM, bl: 0 }, 'io'], [5800, {}, 'l']],
    events: [[650, 'sparkle', 'eyes'], [900, 'whoosh'], [1800, 'tink'], [2400, 'tink'], [3000, 'tink'], [3600, 'tink'], [4500, 'sparkle', 'line'], [4600, 'chime']] },
  Hearing_1: { keys: [[400, { hz: 0.2, hy: 0.3, lx: -2.5, ly: 2, browL: 2.2, browR: 0.3, armA: 2.4, armC: 1.4 }, 'io'], ...nod(1200, 0.1), ...blink(2000), ...nod(2400, 0.08),
    [3600, { lx: -2, ly: 1.5 }, 'io'], [4200, { browL: 2.2 }, 'l'], [4800, { ...BODY0, ...CALM }, 'io'], [5400, {}, 'l']], loop: { at: 4200, to: 1000, p: 0.6 }, exit: 4200 },
  // working on it: the dots shuffle, the line wiggles like a progress wave (loops)
  Processing: (() => { const k = [[300, { brow: -0.5, tilt: 0.25, lx: -1, ly: -2 }, 'io'], [400, { dotJ: 1.6 }, 'io']];
    for (let t = 500, i = 0; t <= 2900; t += 300, i++) k.push([t, { sw: i % 2 ? 0.25 : -0.25, armC: i % 2 ? 0.5 : -0.5 }, 'io']);
    k.push([3300, { ...BODY0, ...CALM, dotJ: 0.3 }, 'io'], [3700, {}, 'l']); return { keys: k, events: [[500, 'click'], [1400, 'click'], [2300, 'click']], loop: { at: 2900, to: 500, p: 0.7 }, exit: 2900 }; })(),
  GestureRight: gesture({ armA: -0.1, len: 2.1, rz: -0.05 }, { lx: 3 }),
  GestureLeft: gesture({ armA: 2.9, armZ: 0.5, rz: 0.08, hz: 0.1 }, { lx: -3 }),
  GestureUp: gesture({ armA: 1.5, sill: 74 }, { ly: 3, lx: 1 }),
  GestureDown: gesture({ armA: -1.3, armC: -0.3 }, { ly: -3, lx: 1.5 }),
  LookLeft: look(-3, 0, -0.3, 0), LookRight: look(3, 0, 0.3, 0), LookUp: look(0, 3, 0, -0.15), LookDown: look(0, -3, 0, 0.15),
  LookUpLeft: look(-2.4, 2.4, -0.2, -0.1), LookUpRight: look(2.4, 2.4, 0.2, -0.1), LookDownLeft: look(-2.4, -2.4, -0.2, 0.1), LookDownRight: look(2.4, -2.4, 0.2, 0.1),
  // idles
  Idle1_1: { keys: [[400, { lx: -3, hy: -0.2 }, 'io'], ...blink(900), [1600, { lx: -3 }, 'l'], [2000, { lx: 3, hy: 0.2 }, 'io'], [3000, { lx: 3 }, 'l'],
    [3400, { lx: 0, ly: 3, hy: 0, hx: -0.1, brow: 1.5 }, 'io'], ...blink(4000), [4600, { ly: 3 }, 'l'], [5000, { ly: 0, hx: 0, brow: 0 }, 'io'], ...blink(5800), [7000, {}, 'l']] },
  IdleSideToSide: { keys: [...sway(600, 4200), ...blink(2100), [4800, { rz: 0, sw: 0 }, 'io'], [5400, {}, 'l']] },
  IdleEyeBrowRaise: { keys: [[200, { brow: 3 }, 'o'], [450, { brow: 0 }, 'io'], [650, { brow: 3 }, 'o'], [900, { brow: 0 }, 'io'], [1500, { brow: 0 }, 'l']] },
  IdleBlink: { keys: [...blink(300), ...blink(700), [1200, {}, 'l']] },
  IdleHeadScratch: { keys: [[400, { armA: 2.5, armC: 1.9, hz: 0.12, browL: 2, browR: -0.5, lx: -1.5, ly: 2 }, 'io'],   // the arm's end scratches above his eyes
    [600, { armC: 2.1 }, 'io'], [750, { armC: 1.8 }, 'io'], [900, { armC: 2.1 }, 'io'], [1050, { armC: 1.8 }, 'io'], [1600, { ...BODY0, ...CALM }, 'io'], [2000, {}, 'l']] },
  IdleFingerTap: { keys: [[200, { bl: 0.35, lx: 2.5, ly: -1, tilt: 0.1 }, 'io'], [300, { armA: -0.5 }, 'io'],   // impatient: the arm taps
    [400, { armA: -0.75 }, 'i'], [500, { armA: -0.5 }, 'o'], [600, { armA: -0.75 }, 'i'], [700, { armA: -0.5 }, 'o'], [800, { armA: -0.75 }, 'i'], [900, { armA: -0.5 }, 'o'],
    [1300, { ...BODY0, ...CALM, bl: 0 }, 'io'], [1700, {}, 'l']], events: [[400, 'click'], [600, 'click'], [800, 'click']] },
  IdleModelMorph: { keys: [[400, { lx: -2, ly: -2, brow: 1 }, 'io'], [900, { mm: 1 }, 'io'], [1500, { mm: 1, tilt: 0.15 }, 'io'],
    [2100, { mm: 2 }, 'io'], [2700, { mm: 2, ...GLAD, tilt: 0 }, 'io'], [3300, { mm: 0 }, 'io'], [3900, { ...CALM, bl: 0 }, 'io']], events: [[900, 'morph'], [2100, 'morph'], [3300, 'morph']] },
  IdleDots: { keys: [[300, { lx: -2, ly: -2.5 }, 'io'], [600, { dotY: 0 }, 'l'], [1000, { dotY: 7 }, 'io'], [2200, { dotY: 7, lx: 2.5 }, 'io'], [2700, { dotY: 0 }, 'io'],
    [2900, GLAD, 'io'], [3600, { ...CALM, bl: 0 }, 'io']] },
  // snooze: lies down low with Zzz
  IdleSnooze: (() => { const k = [[800, { bl: 0.45, brow: -0.5, tilt: -0.2 }, 'io'], [1300, { bl: 0.2 }, 'io'], [2000, { bl: 0.7 }, 'io'],
    [3200, { sill: 22, rng: 62, len: 1.45, bl: 1, brow: -1, tilt: -0.3, hz: -0.1 }, 'io'], [9600, { sill: 22, rng: 62, len: 1.45, bl: 1, brow: -1, tilt: -0.3, hz: -0.1 }, 'l'],
    [3200, { zz: 0, zzT: 0 }, 'l'], [3600, { zz: 1 }, 'io'], [9600, { zz: 1, zzT: 6.6 }, 'l'], [9700, { zz: 0 }, 'l']];
    for (let t = 3650, i = 0; t <= 9200; t += 900, i++) k.push([t, { sq: i % 2 ? 0.05 : -0.01 }, 'io']);
    k.push([9900, { ...BODY0, sill: 70, rng: 45, len: 1.9, bl: 0, brow: 4, es: 1.3, ps: 0.75, tilt: 0, hz: 0, sq: -0.12, ty: 6 }, 'o'], [10200, { ty: 0, sq: 0.08 }, 'i'], [10400, { sq: 0 }, 'io'],
      [10800, { lx: -3 }, 'io'], [11300, { lx: 3 }, 'io'], [11800, CALM, 'io'], [12000, {}, 'l']);
    return { keys: k, events: [[9900, 'boing']] }; })(),
  // his dream: he and the data turn into pure nugget, a flat golden model (gamma = sill for every lag), then he wakes
  IdleNuggetDream: (() => { const k = [[700, { bl: 0.5, brow: -0.4, tilt: -0.2 }, 'io'], [1400, { bl: 1 }, 'io'],
    [2600, { nug: 70, gold: 1, dotG: 1, dotK: 1, dotJ: 0.1, dotF: 1 }, 'io'], [2600, { zz: 0, zzT: 0 }, 'l'], [3000, { zz: 1 }, 'io'],
    [8000, { nug: 70, gold: 1, dotG: 1, dotK: 1, dotF: 1, bl: 1, zz: 1, zzT: 5.5 }, 'l'], [8100, { zz: 0 }, 'l'],
    [8300, { nug: 3, gold: 0, dotG: 0, dotK: 0, dotF: 0, dotJ: 0.3, bl: 0, es: 1.3, ps: 0.75, brow: 4, tilt: 0, sq: -0.1 }, 'o'], [8500, { sq: 0.06 }, 'io'], [8700, { sq: 0 }, 'io'],
    [9200, { lx: -3, ly: -2 }, 'io'], [9800, { lx: 2, ly: -2 }, 'io'], [10400, { ...CALM, bl: 0 }, 'io'], [10800, {}, 'l']];
    for (let t = 3100, i = 0; t <= 7700; t += 900, i++) k.push([t, { sq: i % 2 ? 0.04 : -0.01 }, 'io']);
    return { keys: k, events: [[2600, 'chime'], [4200, 'sparkle', 'line'], [6300, 'sparkle', 'dots'], [8300, 'boing']] }; })(),
};
compileAnims(ANIMS, REST, (a, ev) => {
  const p = sampleAnim(a, ev.t, REST), R = rig(p, ev.t);
  if (ev.name === 'knock') ev.pos = R.line.pts[NL - 1].clone().add(V3(0, 0, 4));
  if (ev.name === 'blast') ev.pos = R.dots[3].c.clone();
  if (ev.name === 'sparkle') ev.pos = ev.arg === 'eyes' ? R.eyes[0].c.clone().lerp(R.eyes[1].c, 0.5).add(V3(0, 2, 0)) : ev.arg === 'dots' ? V3(40, 55, 8)
    : ev.arg === 'blk' ? PROP.blk.clone().add(V3(0, 14, 6)) : ev.arg === 'line' ? R.line.pts[60].clone().add(V3(0, 4, 4)) : ev.arg === 'tip' ? R.line.pts[NL - 1].clone().add(V3(0, 0, 4)) : V3(40, 60, 8);
});
// the 2D effects at time t: positions in world, drawn by the page (sprites) and by pack.py (projected by Blender)
export function fxAt(a, t) {
  const out = []; if (!a) return out;
  for (const ev of a.events) { if (ev.t > t || !ev.pos) continue; const age = (t - ev.t) / 1000;
    if (ev.name === 'knock' && age < 0.5) out.push({ kind: 'ring', c: ev.pos, size: 2 + 30 * age / 0.5, a: 0.9 * (1 - age / 0.5) }, { kind: 'star', c: ev.pos, size: 14 * Math.sin(Math.min(1, age / 0.18) * P) + 0.01, a: 1 - Math.min(1, age / 0.18) });
    if (ev.name === 'sparkle' && age < 0.9) for (let i = 0; i < 6; i++) { const ang = i * P / 3 + age * 2, r = 8 + 10 * age;
      out.push({ kind: 'star', c: ev.pos.clone().add(V3(Math.cos(ang) * r, Math.sin(ang) * r, 4)), size: 9 * Math.sin(Math.min(1, age / 0.9) * P) + 0.01, a: 1 }); }
    if (ev.name === 'blast' && age < 0.9) { out.push({ kind: 'boom', c: ev.pos, size: 10 + 36 * Math.min(1, age / 0.3), a: 1 - age / 0.9 });
      for (let i = 0; i < 7; i++) { const ang = i * 2 * P / 7; out.push({ kind: 'puff', c: ev.pos.clone().add(V3(Math.cos(ang) * (6 + 22 * age), Math.sin(ang) * (6 + 22 * age) * 0.7 + 8 * age, 2)), size: 6 + 10 * age, a: 0.7 * (1 - age / 0.9) }); } }
  }
  return out;
}
export const stateAt = (a, t, p = sampleAnim(a, t, REST)) => {
  trackTarget = a?.track === 'plane' ? planePath.getPoint(clamp(p.planeT, 0, 1)) : null;
  const R = rig(p, t); R.fx = fxAt(a, t); return R;
};

// ---------------- camera (the export camera is the one Blender uses) ----------------
export const CAM = { pos: V3(44, 64, 290), target: V3(44, 52, 0), FW: 190, FH: 160, VIEW: 122 };
CAM.fov = 2 * Math.atan(CAM.VIEW / 2 / CAM.pos.distanceTo(CAM.target)) * 180 / P;   // 122 units of height in the sprite
