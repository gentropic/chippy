// Chip: the rig, the meshes, the poses and the animations, shared by his authoring page (index.html: preview, sheets,
// export for chippy.exe and Blender) and the web player (../web/). Page units: x right, y up, z toward the viewer.
// The page owns the renderer, the scene, the lights and the camera: it adds `world` to its scene and calls setFxCam(camera).
import * as THREE from 'three';
import { mergeVertices } from 'three/addons/utils/BufferGeometryUtils.js';

export const P = Math.PI, clamp = (v, a, b) => Math.min(b, Math.max(a, v)), lerp = (a, b, t) => a + (b - a) * t;
export const sm = (e0, e1, x) => { const t = clamp((x - e0) / (e1 - e0), 0, 1); return t * t * (3 - 2 * t); };
export const V3 = (x, y, z) => new THREE.Vector3(x, y, z);

// everything that Show/Hide scales (gs); the page adds it to its scene
export const world = new THREE.Group();

// ---------------- sweeps: rings of superellipse sections along a spine ----------------
export const R = { c: new THREE.Vector3(), e1: new THREE.Vector3(), e2: new THREE.Vector3(), a: 1, b: 1, n: 2 };
export function makeSweep(nRings, nSeg, mat) {
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.BufferAttribute(new Float32Array(nRings * (nSeg + 1) * 3), 3));
  const idx = [];
  for (let i = 0; i < nRings - 1; i++) for (let j = 0; j < nSeg; j++) {
    const a = i * (nSeg + 1) + j, b = a + nSeg + 1; idx.push(a, a + 1, b, b, a + 1, b + 1);
  }
  g.setIndex(idx);
  const m = new THREE.Mesh(g, mat); m.castShadow = m.receiveShadow = true; m.frustumCulled = false;
  m.userData = { nRings, nSeg }; return m;
}
export function fillSweep(m, ring) {
  const { nRings, nSeg } = m.userData, pos = m.geometry.attributes.position.array; let k = 0;
  for (let i = 0; i < nRings; i++) {
    ring(i, R); const e = 2 / R.n;
    for (let j = 0; j <= nSeg; j++) {
      const t = j / nSeg * 2 * P, c = Math.cos(t), s = Math.sin(t);
      const x = R.a * Math.sign(c) * Math.abs(c) ** e, y = R.b * Math.sign(s) * Math.abs(s) ** e;
      pos[k++] = R.c.x + R.e1.x * x + R.e2.x * y; pos[k++] = R.c.y + R.e1.y * x + R.e2.y * y; pos[k++] = R.c.z + R.e1.z * x + R.e2.z * y;
    }
  }
  m.geometry.attributes.position.needsUpdate = true; m.geometry.computeVertexNormals(); m.geometry.computeBoundingSphere();
}

// ---------------- materials ----------------
export const steel = new THREE.MeshStandardMaterial({ color: '#8c91a0', metalness: 0.8, roughness: 0.27, envMapIntensity: 1.0 });
export const grip = new THREE.MeshStandardMaterial({ color: '#2a3f94', metalness: 0, roughness: 0.62 });   // the geologist's blue grip
export const white = new THREE.MeshStandardMaterial({ color: '#ebe9e1', roughness: 0.32, metalness: 0.02 });
export const black = new THREE.MeshStandardMaterial({ color: '#000000', roughness: 0.55, envMapIntensity: 0 });
export const lidMat = new THREE.MeshStandardMaterial({ color: '#a2a6b4', roughness: 0.35, metalness: 0.5 });
export const chrome = new THREE.MeshStandardMaterial({ color: '#c9ccd4', metalness: 1, roughness: 0.15 });
Object.entries({ steel, grip, white, black, lidMat, chrome }).forEach(([n, m]) => m.name = n === 'lidMat' ? 'lid' : n);   // names survive glTF: Blender remaps by name
export const shadowy = o => { o.traverse(m => { if (m.isMesh) m.castShadow = true; }); return o; };

// ---------------- body: the handle on a spine ----------------
export const HANDLE = 50, GRIP = 29.5, G = GRIP / HANDLE;   // grip length kept; the steel shank is the short part (20 u)
export const FLARE = 1 - 14 / HANDLE;                       // the shank flares into the head over its last 14 u
export const bodyG = new THREE.Group(); world.add(bodyG);
export const NH = 80, spC = Array.from({ length: NH + 1 }, () => new THREE.Vector3());
export const _e = new THREE.Euler(0, 0, 0, 'ZYX'), _m = new THREE.Matrix4(), _v = new THREE.Vector3();
export let SP = null, RF = 1;
export const eulerAt = (p, u) => _e.set(p.rx + p.bx * u, 0, p.rz + p.bz * u + p.sz * Math.sin(2 * P * u));
export function spine(p) {
  const sq = clamp(p.sq, -0.4, 0.4), ds = HANDLE * (1 - sq) / NH;
  spC[0].set(0, 0, 0);
  for (let i = 1; i <= NH; i++) { _v.set(0, ds, 0).applyEuler(eulerAt(p, (i - 0.5) / NH)); spC[i].copy(spC[i - 1]).add(_v); }
  SP = p; RF = 1 / Math.sqrt(1 - sq);
}
export function frameAt(u, out) {
  const f = clamp(u, 0, 1) * NH, i = Math.min(NH - 1, Math.floor(f));
  out.c.lerpVectors(spC[i], spC[i + 1], f - i);
  _m.makeRotationFromEuler(eulerAt(SP, u));
  out.e1.set(1, 0, 0).applyMatrix4(_m); out.e2.set(0, 0, -1).applyMatrix4(_m);
}
export function handR(u) {                  // straight, flat oval
  let a, b;
  if (u < G) { const t = u / G; a = lerp(5.2, 4.4, t); b = lerp(3.7, 3.2, t);
    const fl = (1 - Math.min(1, u / 0.05)) ** 2; a += 0.35 * fl; b += 0.25 * fl; }
  else { const t = (u - G) / (1 - G); a = lerp(2.9, 2.7, t); b = lerp(2.1, 2.0, t);
    const k = sm(FLARE, 1, u); a += 2.6 * k * k; b += 2.0 * k * k; }
  if (u > G - 0.05 && u < G + 0.025) { const t = sm(G - 0.04, G + 0.018, u); a = lerp(a, 2.95, t); b = lerp(b, 2.15, t); }
  const r0 = u < 0.03 ? Math.sqrt(1 - (1 - u / 0.03) ** 2) : 1;
  return [a * r0, b * r0];
}
export const uGrip = [0, 0.002, 0.005, 0.009, 0.014, 0.02, ...Array.from({ length: 70 }, (_, i) => 0.026 + i / 69 * (G + 0.018 - 0.026))];
export const uShank = Array.from({ length: 60 }, (_, i) => G - 0.025 + i / 59 * (1.025 - G));
export const gripM = makeSweep(uGrip.length, 28, grip), shankM = makeSweep(uShank.length, 28, steel);
bodyG.add(gripM, shankM);
export const handleRing = us => (i, r) => { const u = us[i]; frameAt(u, r); const [a, b] = handR(u); r.a = a * RF; r.b = b * RF; r.n = 2.2; };

// ---------------- head: one solid forged block along local x (face end -x, pick +x) ----------------
export const headG = new THREE.Group(); bodyG.add(headG);
export const swingG = new THREE.Group(); headG.add(swingG);
export const FACE_X = -16, PICK_X = 38.4, PICK0 = 4;
export function headSec(x) {
  let top = 6, bot = -6, b = 5.0, n = 5;
  if (x > PICK0) { const t = clamp((x - PICK0) / (PICK_X - 0.4 - PICK0), 0, 1);
    top = 6 - 13.3 * t ** 1.8; bot = -6 - 1.6 * t ** 1.5; b = 0.3 + 4.7 * Math.cos(t * P / 2) ** 0.8; n = lerp(5, 2.6, t * t); }
  let a = (top - bot) / 2; const c = (top + bot) / 2;
  const d = x - FACE_X; if (d < 1.2) { const r = (1 - (1 - d / 1.2) ** 4) ** 0.25; a *= r; b *= r; }
  if (x > PICK_X - 0.4) { a = b = 0.3 * (1 - (x - PICK_X + 0.4) / 0.4); }
  return [a, b, c, n];
}
export const xsHead = [...Array.from({ length: 14 }, (_, i) => FACE_X + 1.4 * (i / 13) ** 2),
  ...Array.from({ length: 120 }, (_, i) => FACE_X + 1.4 + (i + 1) / 120 * (PICK_X - 0.4 - FACE_X - 1.4)), PICK_X];
export const headM = makeSweep(xsHead.length, 40, steel); swingG.add(headM);
fillSweep(headM, (i, r) => { const x = xsHead[i], [a, b, c, n] = headSec(x);
  r.c.set(x, c, 0); r.e1.set(0, 1, 0); r.e2.set(0, 0, 1); r.a = a; r.b = b; r.n = n; });
export const pickTip = V3(PICK_X, headSec(PICK_X - 0.5)[2], 0), faceEnd = V3(FACE_X, 0, 0);

// ---------------- face (on headG: stays on us when the head swings) ----------------
export const faceG = new THREE.Group(); headG.add(faceG);
export const eyes = [], caps = new Map();
export function capGeo(a) { const k = Math.round(Math.min(1.35, a) * 100);
  if (!caps.has(k)) caps.set(k, new THREE.SphereGeometry(1.012, 32, 8, 0, 2 * P, 0, k / 100).rotateX(P / 2)); return caps.get(k); }
export const lidGeo = new THREE.SphereGeometry(1.14, 32, 12, 0, 2 * P, 0, P / 2);
export function eye(side, x, y, z, rx, ry, px, prx) {
  const g = new THREE.Group(); g.position.set(x, y, z);
  const sc = new THREE.Group(); sc.scale.set(rx, ry, ry * 0.9); g.add(sc);
  sc.add(new THREE.Mesh(new THREE.SphereGeometry(1, 32, 24), white));
  const rot = new THREE.Group(); sc.add(rot);
  const a0 = Math.asin(prx / rx), pupil = new THREE.Mesh(capGeo(a0), black); rot.add(pupil);
  const lid = new THREE.Mesh(lidGeo, lidMat); sc.add(lid);
  shadowy(g); g.userData = { side, rot, pupil, lid, rx, ry, a0, px, p0: g.position.clone() }; faceG.add(g); eyes.push(g);
}
eye('L', -5.6, 10.8, 2.4, 6.4, 7.6, 0.45, 2.9);
eye('R', 6.2, 11.1, 2.4, 6.2, 7.4, -0.45, 2.8);
export const browRoot = new THREE.Group(); faceG.add(browRoot); const brows = [];
export function brow(side, ...pts) {
  const v = pts.map(p => V3(p[0], p[1], 0)), c = new THREE.CubicBezierCurve3(...v);
  const cx = (pts[0][0] + pts[3][0]) / 2, cy = (pts[1][1] + pts[2][1]) / 2;
  const g = new THREE.Group(); g.position.set(cx, cy, 6.2);
  const m = new THREE.Mesh(new THREE.TubeGeometry(c, 30, 1.1, 10), black); m.position.set(-cx, -cy, 0); m.castShadow = true; g.add(m);
  g.userData = { side, y0: cy }; browRoot.add(g); brows.push(g);
}
brow('L', [-11.8, 20.6], [-8.6, 23.6], [-3.4, 23.8], [-0.6, 21.6]);
brow('R', [1.6, 21.8], [4.2, 24.2], [9.2, 24.0], [12.2, 21.0]);

// ---------------- the outcrop: a slab and a knob, one dipping strata colour field ----------------
export function hash(x, y, z) { const s = Math.sin(x * 127.1 + y * 311.7 + z * 74.7) * 43758.5453; return s - Math.floor(s); }
export function vnoise(x, y, z) {
  const xi = Math.floor(x), yi = Math.floor(y), zi = Math.floor(z), xf = x - xi, yf = y - yi, zf = z - zi;
  const f = t => t * t * (3 - 2 * t), u = f(xf), v = f(yf), w = f(zf);
  const h = (a, b, c) => hash(xi + a, yi + b, zi + c);
  return lerp(lerp(lerp(h(0, 0, 0), h(1, 0, 0), u), lerp(h(0, 1, 0), h(1, 1, 0), u), v),
              lerp(lerp(h(0, 0, 1), h(1, 0, 1), u), lerp(h(0, 1, 1), h(1, 1, 1), u), v), w);
}
export const STRATA = [new THREE.Color('#cdb084'), new THREE.Color('#b97a52'), new THREE.Color('#d8c49c'), new THREE.Color('#8f877b')];
export function strataColor(x, y, z, out = new THREE.Color()) {        // beds dip ~10 degrees to the right
  const s = (y + 0.17 * x) * 0.19 + 0.35 * vnoise(x * 0.05, y * 0.05, z * 0.05), k = ((s % 4) + 4) % 4, i = Math.floor(k);
  out.copy(STRATA[i]).lerp(STRATA[(i + 1) % 4], sm(0.88, 1, k - i));
  return out.multiplyScalar(0.94 + 0.1 * vnoise(x * 0.5, y * 0.5, z * 0.5));
}
export function lump(sx, sy, sz, cx, cy, cz, top, seed) {
  const g = mergeVertices(new THREE.IcosahedronGeometry(1, 40).deleteAttribute('normal').deleteAttribute('uv')), pa = g.attributes.position, col = new Float32Array(pa.count * 3), c = new THREE.Color();
  for (let i = 0; i < pa.count; i++) {
    const n = _v.fromBufferAttribute(pa, i).normalize();
    const r = 1 + 0.22 * (vnoise(n.x * 2.2 + seed, n.y * 2.2, n.z * 2.2) - 0.5) + 0.07 * (vnoise(n.x * 7 + seed, n.y * 7, n.z * 7) - 0.5);
    let x = cx + n.x * sx * r, y = cy + n.y * sy * r, z = cz + n.z * sz * r;
    if (y > top) y = top + (y - top) * 0.06;
    pa.setXYZ(i, x, y, z); strataColor(x, y, z, c); col.set([c.r, c.g, c.b], i * 3);
  }
  g.setAttribute('color', new THREE.BufferAttribute(col, 3)); g.computeVertexNormals();
  const m = new THREE.Mesh(g, new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.92, metalness: 0, name: 'rock' }));
  m.castShadow = m.receiveShadow = true; return m;
}
export const rock = new THREE.Group(); world.add(rock);
export const KNOB = V3(47, 6, 5);
rock.add(lump(62, 22, 34, 6, -12.5, -2, 0, 1.7));
export const knobG = new THREE.Group(); knobG.position.copy(KNOB); rock.add(knobG);
{ const k = lump(15, 13, 14, KNOB.x, KNOB.y, KNOB.z, 17, 5.3); k.position.copy(KNOB).negate(); knobG.add(k); }
export const ROCKTOP = (x, z) => ((x - 6) / 56) ** 2 + ((z + 2) / 31) ** 2 < 1 ? 0 : -400;   // the slab's top

// ---------------- canvas helpers ----------------
export const canvasTex = (w, h, draw) => { const c = Object.assign(document.createElement('canvas'), { width: w, height: h }), x = c.getContext('2d');
  draw(x, w, h); const t = new THREE.CanvasTexture(c); t.colorSpace = THREE.SRGBColorSpace; t.anisotropy = 4; t.userData = { c, x }; return t; };
export const memo = (tex, k, draw) => { if (tex.userData.k === k) return; tex.userData.k = k; draw(tex.userData.x, tex.userData.c.width, tex.userData.c.height); tex.needsUpdate = true; };
export const rng = seed => () => { seed = (seed * 16807) % 2147483647; return (seed - 1) / 2147483646; };

// ---------------- props ----------------
// the hand lens (Thinking): in front of his right eye
export const lensG = new THREE.Group(); faceG.add(lensG);
{ const glass = new THREE.MeshStandardMaterial({ color: '#d8f0ff', metalness: 0, roughness: 0.04, transparent: true, opacity: 0.16, envMapIntensity: 1.2 });
  const disc = new THREE.Mesh(new THREE.CylinderGeometry(11, 11, 1.2, 48).rotateX(P / 2), glass);
  const rim = new THREE.Mesh(new THREE.TorusGeometry(11.2, 1.0, 12, 64), chrome);
  const pin = new THREE.Mesh(new THREE.CylinderGeometry(1.1, 1.1, 5, 16), chrome); pin.position.set(12.2, 0, -0.6);
  const hinge = new THREE.Group(); hinge.position.copy(pin.position); hinge.rotation.y = -2.35;
  const cover = new THREE.Mesh(new THREE.CylinderGeometry(11.8, 11.8, 1.4, 48).rotateX(P / 2),
    new THREE.MeshStandardMaterial({ color: '#6f7480', metalness: 0.9, roughness: 0.3 })); cover.position.set(-12.2, 0, 0); hinge.add(cover);
  lensG.add(disc, rim, pin, hinge); shadowy(lensG); }

// the compass (Searching): a pocket transit held at his chest, lid open, the needle keeps north
export const compG = new THREE.Group(); bodyG.add(compG); compG.position.set(2, 21, 17); compG.rotation.x = 1.0;
export const needle = new THREE.Group();
{ const caseM = new THREE.MeshStandardMaterial({ color: '#4f5b52', metalness: 0.6, roughness: 0.4 });
  compG.add(new THREE.Mesh(new THREE.CylinderGeometry(7.2, 7.4, 2.6, 40), caseM));
  const dial = new THREE.Mesh(new THREE.CircleGeometry(6.3, 48).rotateX(-P / 2), new THREE.MeshStandardMaterial({ roughness: 0.6,
    map: canvasTex(256, 256, (x, w) => { x.fillStyle = '#f4f1e6'; x.fillRect(0, 0, w, w); x.strokeStyle = '#222'; x.translate(128, 128);
      for (let i = 0; i < 72; i++) { const a = i * P / 36, r0 = i % 9 === 0 ? 92 : 104; x.lineWidth = i % 9 === 0 ? 4 : 2; x.beginPath(); x.moveTo(r0 * Math.sin(a), -r0 * Math.cos(a)); x.lineTo(118 * Math.sin(a), -118 * Math.cos(a)); x.stroke(); }
      x.fillStyle = '#c0392b'; x.font = 'bold 40px sans-serif'; x.textAlign = 'center'; x.fillText('N', 0, -52); }) }));
  dial.position.y = 1.32; compG.add(dial);
  const red = new THREE.Mesh(new THREE.ConeGeometry(0.9, 5.6, 4).rotateX(-P / 2), new THREE.MeshStandardMaterial({ color: '#c0392b', roughness: 0.4 }));
  const wht = new THREE.Mesh(new THREE.ConeGeometry(0.9, 5.6, 4).rotateX(P / 2), new THREE.MeshStandardMaterial({ color: '#eeeeee', roughness: 0.4 }));
  red.position.z = -2.8; wht.position.z = 2.8; needle.add(red, wht, new THREE.Mesh(new THREE.CylinderGeometry(0.7, 0.7, 0.8, 12), chrome));
  needle.position.y = 1.9; compG.add(needle);
  const lid = new THREE.Group(); lid.position.set(0, 1.3, -7.2); lid.rotation.x = -2.5; compG.add(lid);   // the mirror lid, open
  const lidPlate = new THREE.Mesh(new THREE.BoxGeometry(11, 0.6, 9), caseM); lidPlate.position.z = 4.5; lid.add(lidPlate);
  const mirror = new THREE.Mesh(new THREE.PlaneGeometry(8.5, 7).rotateX(-P / 2), new THREE.MeshStandardMaterial({ color: '#dfe6ee', metalness: 1, roughness: 0.05 }));
  mirror.position.set(0, 0.35, 4.5); lid.add(mirror); shadowy(compG); }

// the field notebook: a waterproof yellow book; book = floating in front of him (CheckingSomething), pad = on the slab (Writing)
export function strataSketch(x, w, h) {   // a little cross-section with dipping beds and a fault
  x.save(); x.strokeStyle = '#334'; x.lineWidth = 2; x.strokeRect(w * 0.12, h * 0.55, w * 0.76, h * 0.32);
  for (let i = 0; i < 5; i++) { x.beginPath(); x.moveTo(w * 0.12, h * (0.6 + i * 0.06)); x.lineTo(w * 0.5, h * (0.57 + i * 0.06)); x.stroke();
    x.beginPath(); x.moveTo(w * 0.5, h * (0.64 + i * 0.06)); x.lineTo(w * 0.88, h * (0.61 + i * 0.06)); x.stroke(); }
  x.strokeStyle = '#c0392b'; x.lineWidth = 3; x.beginPath(); x.moveTo(w * 0.46, h * 0.87); x.lineTo(w * 0.54, h * 0.55); x.stroke(); x.restore();
}
export function linedPage(x, w, h) { x.fillStyle = '#f3efdc'; x.fillRect(0, 0, w, h); x.strokeStyle = '#9fb7d6'; x.lineWidth = 2;
  for (let y = 26; y < h; y += 18) { x.beginPath(); x.moveTo(10, y); x.lineTo(w - 10, y); x.stroke(); } }
export function scribbles(x, w, h, n, seed, upTo = 1) {   // hand-writing-like squiggles on the lines
  const r = rng(seed); x.strokeStyle = '#2b2f3a'; x.lineWidth = 2.2; const lines = Math.floor((h - 30) / 18);
  for (let l = 0; l < Math.min(n, lines); l++) { const y = 22 + l * 18, len = (w - 40) * (0.6 + 0.4 * r()) * (l === Math.floor(n) - 0 ? 1 : 1);
    const frac = l < Math.floor(n * upTo) ? 1 : l === Math.floor(n * upTo) ? (n * upTo) % 1 : 0; if (frac <= 0) continue;
    x.beginPath(); x.moveTo(16, y); for (let s = 0; s < len * frac; s += 3) x.lineTo(16 + s, y - 3 - 4 * Math.abs(Math.sin(s * 0.21 + l * 1.7 + r() * 0.6))); x.stroke(); }
}
export function makeBook() {
  const g = new THREE.Group();
  const cover = new THREE.Mesh(new THREE.BoxGeometry(28, 0.9, 19.5), new THREE.MeshStandardMaterial({ color: '#d9a62e', roughness: 0.7 })); g.add(cover);
  const L = canvasTex(256, 180, (x, w, h) => { linedPage(x, w, h); scribbles(x, w, h * 0.5, 3, 11); strataSketch(x, w, h); });
  const Rt = canvasTex(256, 180, (x, w, h) => linedPage(x, w, h));
  const page = (tex, xo) => { const m = new THREE.Mesh(new THREE.PlaneGeometry(13.4, 18.6).rotateX(-P / 2), new THREE.MeshStandardMaterial({ map: tex, roughness: 0.9, side: THREE.DoubleSide }));
    m.position.set(xo, 0.5, 0); return m; };
  g.add(page(L, -6.8), page(Rt, 6.8));
  const flip = new THREE.Group(); flip.position.y = 0.55; g.add(flip);
  const F = canvasTex(256, 180, (x, w, h) => { linedPage(x, w, h); scribbles(x, w, h, 7, 23); });
  const fm = page(F, 6.8); fm.position.y = 0; flip.add(fm);
  shadowy(g); return { g, flip, right: Rt };
}
export const book = makeBook(); world.add(book.g); book.g.position.set(-2, 34, 24); book.g.rotation.set(1.0, 0.15, 0);
export const pad = makeBook(); world.add(pad.g); pad.flip.visible = false;
export const PAD = V3(25, 1.0, 9); pad.g.position.copy(PAD); pad.g.rotation.y = -0.25;

// the sample bag (Save)
export const BAG = V3(-31, 0, 12), bagG = new THREE.Group(); world.add(bagG); bagG.position.copy(BAG);
export const bagNeck = new THREE.Group(); bagNeck.position.y = 13.5;
{ const cloth = new THREE.MeshStandardMaterial({ color: '#cbb58c', roughness: 0.95 });
  const prof = [[0, 0], [5, 0.2], [7.2, 2.5], [7.8, 7], [7.0, 11], [4.6, 13.5]].map(([r, y]) => new THREE.Vector2(r, y));
  bagG.add(new THREE.Mesh(new THREE.LatheGeometry(prof, 32), cloth));
  const ruffle = new THREE.Mesh(new THREE.CylinderGeometry(5.2, 4.6, 3.2, 24, 1, true), cloth); ruffle.position.y = 1.6; ruffle.material.side = THREE.DoubleSide;
  const tie = new THREE.Mesh(new THREE.TorusGeometry(4.6, 0.45, 8, 32).rotateX(P / 2), new THREE.MeshStandardMaterial({ color: '#7a4b2a', roughness: 0.8 }));
  bagNeck.add(ruffle, tie); bagG.add(bagNeck);
  const tag = new THREE.Mesh(new THREE.PlaneGeometry(5, 3.2), new THREE.MeshStandardMaterial({ side: THREE.DoubleSide, roughness: 0.9,
    map: canvasTex(128, 82, (x, w, h) => { x.fillStyle = '#fffdf2'; x.fillRect(0, 0, w, h); x.fillStyle = '#223'; x.font = 'bold 26px sans-serif'; x.fillText('CH-01', 10, 50); }) }));
  tag.position.set(3, 10, 7.4); tag.rotation.set(0, 0.3, -0.15); bagG.add(tag); shadowy(bagG); }

// the ammonite print (Print): pressed into the slab top
export const AMM = V3(47, 8.5, 19.6);   // on the knob's front face, toward the viewer (a top-face print is edge-on to the camera)   // on the knob's flat top: the hammer face reaches it in a natural pose (S.knobFace); the slab is too low
export const amm = new THREE.Mesh(new THREE.PlaneGeometry(13, 13), new THREE.MeshStandardMaterial({ transparent: true, depthWrite: false, roughness: 1,
  polygonOffset: true, polygonOffsetFactor: -4, map: canvasTex(256, 256, (x, w) => {
    x.translate(w / 2, w / 2); x.strokeStyle = 'rgba(60,36,18,0.95)'; x.lineCap = 'round';
    const a = 6, b = 0.19, r = t => a * Math.exp(b * t);
    x.lineWidth = 9; x.beginPath(); for (let t = 0; t < 16; t += 0.05) x.lineTo(r(t) * Math.cos(t), r(t) * Math.sin(t)); x.stroke();
    x.lineWidth = 5; for (let t = 2; t < 15.6; t += 0.32) { const r1 = r(t), r0 = r(t - 2 * P);
      x.beginPath(); x.moveTo(r0 * Math.cos(t), r0 * Math.sin(t)); x.lineTo(r1 * Math.cos(t), r1 * Math.sin(t)); x.stroke(); } }) }));
amm.position.copy(AMM); amm.rotation.set(-0.15, 0.25, 0.5); amm.receiveShadow = true; world.add(amm);

// the paper plane (SendMail)
export const planeG = new THREE.Group(); world.add(planeG);
{ const g = new THREE.BufferGeometry(), v = [0, 0, 6, -5.5, 0.4, -4, 0, 0, -4, 0, 0, 6, 0, 0, -4, 5.5, 0.4, -4, 0, 0, 6, 0, 0, -4, 0, -1.8, -4];
  g.setAttribute('position', new THREE.Float32BufferAttribute(v, 3)); g.computeVertexNormals();
  planeG.add(shadowy(new THREE.Mesh(g, new THREE.MeshStandardMaterial({ color: '#fbfbf4', roughness: 0.8, side: THREE.DoubleSide, flatShading: true })))); }
export const PLANE0 = V3(-27, 22, 16), PLANEPATH = new THREE.CubicBezierCurve3(PLANE0, V3(10, 62, 40), V3(80, 95, 0), V3(170, 115, -90));

// the stereonet (GetArtsy): an equal-angle (Wulff) net; he plots three planes and their poles with the pick tip
export const netG = new THREE.Group(); world.add(netG);
export const PLANES = [[40, 50], [135, 72], [250, 32]];   // [dip direction, dip] in degrees
export const netTex = canvasTex(512, 512, () => {});
export function drawNet(x, w, prog) {
  const R0 = w * 0.46; x.clearRect(0, 0, w, w); x.save(); x.translate(w / 2, w / 2);
  x.fillStyle = '#fbfaf5'; x.beginPath(); x.arc(0, 0, R0, 0, 2 * P); x.fill(); x.save(); x.clip();
  x.strokeStyle = '#9a9588'; x.lineWidth = 3;
  for (let d = 10; d < 90; d += 10) { const f = d * P / 180;   // great circles (meridians) and small circles of the net
    for (const s of [1, -1]) { x.beginPath(); x.arc(s * R0 * Math.tan(f), 0, R0 / Math.cos(f), 0, 2 * P); x.stroke(); }
    for (const s of [1, -1]) { x.beginPath(); x.arc(0, s * R0 / Math.cos(f), R0 * Math.tan(f), 0, 2 * P); x.stroke(); } }
  x.beginPath(); x.moveTo(-R0, 0); x.lineTo(R0, 0); x.moveTo(0, -R0); x.lineTo(0, R0); x.stroke();
  PLANES.forEach(([dd, dip], i) => { const k = clamp(prog * PLANES.length - i, 0, 1); if (k <= 0) return;
    const f = dip * P / 180, d = R0 * Math.tan(f), r = R0 / Math.cos(f), a1 = Math.atan2(-d, -R0), a2 = Math.atan2(-d, R0);
    x.save(); x.rotate(dd * P / 180); x.strokeStyle = '#d0281a'; x.lineWidth = 15;
    x.beginPath(); x.arc(0, d, r, a1, a1 + (a2 - a1) * k); x.stroke();
    if (k >= 1) { x.fillStyle = '#1f4e9c'; x.beginPath(); x.arc(0, R0 * Math.tan(f / 2), 17, 0, 2 * P); x.fill(); }   // the pole
    x.restore(); });
  x.restore(); x.strokeStyle = '#222'; x.lineWidth = 6; x.beginPath(); x.arc(0, 0, R0, 0, 2 * P); x.stroke();
  x.fillStyle = '#222'; x.font = 'bold 34px sans-serif'; x.textAlign = 'center'; x.fillText('N', 0, -R0 - 4); x.restore();
}
{ const disc = new THREE.Mesh(new THREE.CircleGeometry(15, 64), new THREE.MeshBasicMaterial({ map: netTex, transparent: true, side: THREE.DoubleSide }));
  netG.add(disc, new THREE.Mesh(new THREE.TorusGeometry(15, 0.7, 8, 64), chrome)); shadowy(netG); }

// the handheld XRF analyser (GetTechy): aims at the knob, a red beam, element bars on its screen
export const XRF = V3(25, 36, 18), XRFAIM = V3(45, 14, 6);
export const xrfG = new THREE.Group(); world.add(xrfG); xrfG.position.copy(XRF);
export const xrfTex = canvasTex(200, 110, () => {});
export const beam = new THREE.Mesh(new THREE.CylinderGeometry(0.35, 0.35, 1, 8), new THREE.MeshBasicMaterial({ color: '#ff3030', transparent: true, opacity: 0.8 }));
world.add(beam);
{ const body = new THREE.Group(); xrfG.add(body);
  const yellow = new THREE.MeshStandardMaterial({ color: '#e8c21a', roughness: 0.45 }), dark = new THREE.MeshStandardMaterial({ color: '#33363c', roughness: 0.5 });
  body.add(new THREE.Mesh(new THREE.BoxGeometry(12, 5.5, 5.5), yellow));
  const nose = new THREE.Mesh(new THREE.CylinderGeometry(1.8, 2.6, 4, 16).rotateZ(P / 2), dark); nose.position.x = 7.6; body.add(nose);
  const handle = new THREE.Mesh(new THREE.BoxGeometry(3.2, 8, 4.2), dark); handle.position.set(-3.5, -5.5, 0); handle.rotation.z = -0.25; body.add(handle);
  // the screen is on the side facing the viewer (on top it was edge-on and invisible at sprite size)
  const bezel = new THREE.Mesh(new THREE.BoxGeometry(10, 5, 0.4), dark); bezel.position.set(-0.6, 0, 2.85); body.add(bezel);
  const screen = new THREE.Mesh(new THREE.PlaneGeometry(9, 4.2), new THREE.MeshBasicMaterial({ map: xrfTex }));
  screen.position.set(-0.6, 0, 3.1); body.add(screen);
  _v.subVectors(XRFAIM, XRF).normalize(); xrfG.quaternion.setFromUnitVectors(V3(1, 0, 0), _v); shadowy(body); }
export function drawXrf(x, w, h, k) {   // three fat bars that grow as he measures: readable even at sprite size
  x.fillStyle = '#0b1a10'; x.fillRect(0, 0, w, h); x.font = 'bold 22px monospace';
  [['Si', 0.85, '#4df07a'], ['Fe', 0.6, '#ffb347'], ['Ca', 0.4, '#5fd0ff']].forEach(([el, v, c], i) => {
    x.fillStyle = '#d8ffe2'; x.fillText(el, 6, 30 + i * 34); x.fillStyle = c; x.fillRect(46, 10 + i * 34, (w - 56) * v * clamp(k * 1.4 - i * 0.15, 0, 1), 26); });
}

// the crystal (GetWizardy): quartz rises from behind the knob, glowing
export const crysG = new THREE.Group(); world.add(crysG);
export const crysMat = new THREE.MeshStandardMaterial({ color: '#8e5ad8', emissive: '#c79cff', emissiveIntensity: 0, transparent: true, opacity: 0.94, roughness: 0.1, metalness: 0.1, flatShading: true });   // amethyst
{ const prism = new THREE.Mesh(new THREE.CylinderGeometry(3.6, 3.6, 12, 6), crysMat);
  const top = new THREE.Mesh(new THREE.ConeGeometry(3.6, 6, 6), crysMat); top.position.y = 9;
  const bot = new THREE.Mesh(new THREE.ConeGeometry(3.6, 5, 6).rotateX(P), crysMat); bot.position.y = -8.5;
  crysG.add(prism, top, bot); shadowy(crysG); }
export const crysPos = p => _v.set(54, lerp(4, 50, p.crysY), -3);

// Zzz (IdleSnooze)
export const zTex = canvasTex(64, 64, (x) => { x.fillStyle = '#3a3f55'; x.font = 'bold 54px sans-serif'; x.textAlign = 'center'; x.fillText('Z', 32, 52); });
export const zs = [0, 1, 2].map(() => { const s = new THREE.Sprite(new THREE.SpriteMaterial({ map: zTex, transparent: true, depthWrite: false })); world.add(s); return s; });

// ---------------- effects pools (ripples, glints, chips, shards, sparkles, dust) ----------------
export const starTex = canvasTex(64, 64, (x) => {
  const g = x.createRadialGradient(32, 32, 0, 32, 32, 32); g.addColorStop(0, '#fff'); g.addColorStop(0.25, 'rgba(220,240,255,.9)'); g.addColorStop(1, 'rgba(220,240,255,0)');
  x.fillStyle = g; x.beginPath(); for (let i = 0; i < 8; i++) { const a = i * P / 4, r = i % 2 ? 9 : 32; x.lineTo(32 + r * Math.cos(a), 32 + r * Math.sin(a)); } x.fill(); });
export const puffTex = canvasTex(64, 64, (x) => { const g = x.createRadialGradient(32, 32, 0, 32, 32, 32); g.addColorStop(0, 'rgba(190,170,140,.8)'); g.addColorStop(1, 'rgba(190,170,140,0)'); x.fillStyle = g; x.fillRect(0, 0, 64, 64); });
export const pool = (n, make) => { const a = Array.from({ length: n }, make); a.forEach(o => { o.visible = false; world.add(o); }); a.used = 0; return a; };
export const rings = pool(4, () => { const m = new THREE.Mesh(new THREE.RingGeometry(0.9, 1.3, 48), new THREE.MeshBasicMaterial({ color: '#cfe8ff', transparent: true, depthTest: false })); m.renderOrder = 10; return m; });
export const stars = pool(16, () => { const s = new THREE.Sprite(new THREE.SpriteMaterial({ map: starTex, transparent: true, depthTest: false })); s.renderOrder = 11; return s; });
export const puffs = pool(8, () => new THREE.Sprite(new THREE.SpriteMaterial({ map: puffTex, transparent: true, depthWrite: false })));
export function rockBit(seed, size) {
  const g = new THREE.DodecahedronGeometry(1, 0), pa = g.attributes.position, r = rng(seed);
  for (let i = 0; i < pa.count; i++) pa.setXYZ(i, pa.getX(i) * (0.8 + 0.5 * r()), pa.getY(i) * (0.5 + 0.4 * r()), pa.getZ(i));
  g.computeVertexNormals();
  const m = new THREE.Mesh(g, new THREE.MeshStandardMaterial({ color: strataColor(KNOB.x, KNOB.y + 8 * r(), KNOB.z), roughness: 0.9, flatShading: true }));
  m.scale.setScalar(size); m.castShadow = true; return m;
}
export let bitSeed = 3;
export const chipsM = pool(3, () => rockBit(bitSeed++, 3.2)), shardsM = pool(10, () => rockBit(bitSeed++ * 7, 3.4 + 2.2 * hash(bitSeed, 1, 1)));

// deterministic flight: gravity, bounces on the slab, an optional jolt; sampled every 10 ms
export const GRAV = 260;
export function simulate(p0, v0, w0, { jolt = null, catchAt = null } = {}) {
  const N = 600, pos = new Float32Array(N * 3), rot = new Float32Array(N * 3), p = p0.clone(), v = v0.clone(), r = V3(0, 0, 0), w = w0.clone();
  let rest = false, gone = catchAt ?? 1e9;
  for (let i = 0; i < N; i++) {
    pos.set([p.x, p.y, p.z], i * 3); rot.set([r.x, r.y, r.z], i * 3);
    for (let s = 0; s < 4; s++) { const dt = 0.0025, t = i * 0.01 + s * dt;
      if (jolt !== null && Math.abs(t - jolt) < dt / 2 + 1e-9) { v.set(-55, 85, 30); w.set(8, 6, 10); rest = false; }
      if (rest) continue;
      v.y -= GRAV * dt; p.addScaledVector(v, dt); r.addScaledVector(w, dt);
      const gy = ROCKTOP(p.x, p.z) + 1.5;
      if (gy > -100 && p.y < gy && v.y < 0) { p.y = gy; v.y *= -0.32; v.x *= 0.55; v.z *= 0.55; w.multiplyScalar(0.5);
        if (Math.abs(v.y) < 12) { rest = true; r.x = Math.round(r.x / P) * P; } }
    }
  }
  return { pos, rot, gone, at(age, m) { const i = clamp(Math.floor(age * 100), 0, N - 1);
    m.position.fromArray(pos, i * 3); m.rotation.set(rot[i * 3], rot[i * 3 + 1], rot[i * 3 + 2]); return age < gone && m.position.y > -150; } };
}
export const ballistic = (from, to, T) => V3((to.x - from.x) / T, (to.y - from.y) / T + 0.5 * GRAV * T, (to.z - from.z) / T);

// ---------------- sounds (generated by mksounds.py; same order) ----------------
export const SOUNDS = ['tink', 'clack', 'pop', 'whoosh', 'scribble', 'beep', 'chime', 'thud', 'crash', 'snore', 'rustle', 'boing', 'tap'];
export const EVSOUND = { knock: 'tink', chip: 'clack', shatter: 'crash', thud: 'thud', sparkle: 'chime', jolt: 'tap' };

// ---------------- posing ----------------
export const REST = { tx: 0, ty: 0, tz: 0, ry: 0, rx: 0, rz: 0.02, bx: 0, bz: 0, sz: 0, sq: 0, hx: 0, hy: 0, hz: 0.03, hs: 0,
  lx: 0, ly: 0, brow: 0, browL: 0, browR: 0, tilt: 0, es: 1, eL: 1, eR: 1, ps: 1, bl: 0, blL: 0, blR: 0, track: 0, gs: 1,
  lens: 0, knob: 1, comp: 0, compN: 0, book: 0, bookF: 0, pad: 0, padW: 0, bag: 0, bagC: 0, amm: 0, plane: 0, planeT: 0,
  net: 0, netD: 0, xrf: 0, beam: 0, xrfD: 0, crys: 0, crysY: 0, crysR: 0, glow: 0, zz: 0, zzT: 0 };
export const _q1 = new THREE.Quaternion(), _q2 = new THREE.Quaternion(), _e2 = new THREE.Euler(), _t = V3(0, 0, 0);
export const PIV = V3(6, -34, 0);
export function kin(p) {                    // transforms only (no meshes): world scale, body, spine, head
  const gs = Math.max(0.001, p.gs); world.scale.setScalar(gs); world.position.copy(PIV).multiplyScalar(1 - gs); world.visible = p.gs > 0.01;
  bodyG.position.set(p.tx, p.ty, p.tz); bodyG.rotation.y = p.ry;
  spine(p); headG.position.copy(spC[NH]);
  _q1.setFromRotationMatrix(_m.makeRotationFromEuler(eulerAt(p, 1))); _q2.setFromEuler(_e2.set(p.hx, p.hy, p.hz));
  headG.quaternion.copy(_q1).multiply(_q2);
  swingG.rotation.y = p.hs; const s = clamp(p.sq, -0.4, 0.4) * 0.25; swingG.scale.set(1 + s, 1 - s, 1 + s);
}
export const _M = new THREE.Matrix4();
export function endW(which, out = V3(0, 0, 0)) {   // pick tip / hammer face in world coordinates, without a full scene update
  for (const o of [world, bodyG, headG, swingG]) o.updateMatrix();
  _M.copy(world.matrix).multiply(bodyG.matrix).multiply(headG.matrix).multiply(swingG.matrix);
  return out.copy(which === 'tip' ? pickTip : faceEnd).applyMatrix4(_M);
}
export const pop = k => Math.max(0.001, k);
export let trackPos = null;
export function setBody(p, t = 0) {
  kin(p); fillSweep(gripM, handleRing(uGrip)); fillSweep(shankM, handleRing(uShank));
  _v.set(1, 0, 0).applyQuaternion(headG.quaternion); faceG.rotation.z = -0.6 * Math.atan2(_v.y, _v.x);   // face counter-rolls
  world.updateMatrixWorld(true);
  const tgt = p.track > 0 && trackPos ? faceG.worldToLocal(_t.copy(trackPos)) : null;
  for (const e of eyes) {
    const { side, rot, pupil, lid, rx, ry, a0, px, p0 } = e.userData, L = side === 'L';
    const es = p.es * (L ? p.eL : p.eR); e.scale.setScalar(es);
    e.position.copy(p0).setY(p0.y + (es - 1) * ry * 0.6);
    pupil.geometry = capGeo(Math.asin(Math.min(0.97, Math.sin(a0) * p.ps)));
    let yaw = clamp((px + p.lx) / rx, -1.3, 1.3), pitch = clamp(p.ly / ry, -1.3, 1.3);
    if (tgt) { const d = _v.subVectors(tgt, e.position);
      yaw = lerp(yaw, clamp(Math.atan2(d.x, d.z), -0.95, 0.95), p.track); pitch = lerp(pitch, clamp(Math.atan2(d.y, Math.hypot(d.x, d.z)), -0.75, 0.9), p.track); }
    rot.rotation.set(-pitch, yaw, 0);
    const b = clamp(p.bl + (L ? p.blL : p.blR), 0, 1); lid.visible = b > 0.02; lid.rotation.x = -P / 2 + b * P * 0.98;
  }
  const es = (p.es * (p.eL + p.eR)) / 2; browRoot.scale.setScalar(1 + (es - 1) * 0.7); browRoot.position.y = (es - 1) * 6;
  for (const b of brows) { const L = b.userData.side === 'L';
    b.position.y = b.userData.y0 + p.brow + (L ? p.browL : p.browR); b.rotation.z = (L ? -1 : 1) * p.tilt; }
  // props
  lensG.visible = p.lens > 0.01; lensG.scale.setScalar(pop(p.lens)); lensG.position.set(eyes[1].position.x, eyes[1].position.y, 17);
  knobG.scale.setScalar(pop(p.knob)); knobG.visible = p.knob > 0.01;
  compG.visible = p.comp > 0.01; compG.scale.setScalar(1.6 * pop(p.comp)); needle.rotation.y = p.compN - p.ry;
  book.g.visible = p.book > 0.01; book.g.scale.setScalar(1.3 * pop(p.book)); book.flip.rotation.z = P * clamp(p.bookF, 0, 1);
  pad.g.visible = p.pad > 0.01; pad.g.scale.setScalar(pop(p.pad));
  memo(pad.right, Math.round(p.padW * 60), (x, w, h) => { linedPage(x, w, h); scribbles(x, w, h, 8, 41, p.padW); });
  bagG.visible = p.bag > 0.01; bagG.scale.setScalar(1.5 * pop(p.bag)); { const c = 1 - 0.45 * clamp(p.bagC, 0, 1.2); bagNeck.scale.set(c, 1 + 0.25 * p.bagC, c); }
  amm.visible = p.amm > 0.01; amm.material.opacity = clamp(p.amm, 0, 1);
  planeG.visible = p.plane > 0.01; planeG.scale.setScalar(1.7 * pop(p.plane));
  { const k = clamp(p.planeT, 0, 1); PLANEPATH.getPoint(k, planeG.position);
    if (k === 0) planeG.position.y += 1.2 * Math.sin(t / 160);                 // hovering before the flight
    planeG.lookAt(_v.copy(planeG.position).add(PLANEPATH.getTangent(Math.min(0.999, k)))); }
  netG.visible = p.net > 0.01; netG.scale.setScalar(1.5 * pop(p.net)); netG.position.copy(NETPOS); netG.rotation.set(-0.15, -0.25, 0);
  memo(netTex, Math.round(p.netD * 80), (x, w) => drawNet(x, w, p.netD));
  xrfG.visible = p.xrf > 0.01; xrfG.scale.setScalar(1.6 * pop(p.xrf));
  memo(xrfTex, Math.round(p.xrfD * 40), (x, w, h) => drawXrf(x, w, h, p.xrfD));
  beam.visible = p.beam > 0.01 && xrfG.visible; if (beam.visible) {
    const a = _t.set(13.6 * p.xrf, 0, 0).applyQuaternion(xrfG.quaternion).add(XRF), d = XRFAIM.distanceTo(a);
    beam.position.lerpVectors(a, XRFAIM, 0.5); beam.scale.set(1, d, 1); beam.quaternion.setFromUnitVectors(V3(0, 1, 0), _v.subVectors(XRFAIM, a).normalize());
    beam.material.opacity = 0.8 * p.beam; }
  crysG.visible = p.crys > 0.01; crysG.scale.setScalar(1.5 * pop(p.crys)); crysG.position.copy(crysPos(p)); crysG.rotation.set(0.15, p.crysR, 0.1);
  crysMat.emissiveIntensity = 0.15 + 0.85 * p.glow;
  { headG.getWorldPosition(_t); world.worldToLocal(_t);
    zs.forEach((s, k) => { const ph = ((p.zzT / 3 + k / 3) % 1 + 1) % 1; s.visible = p.zz > 0.01;
      s.position.set(_t.x - 10 - 8 * ph - 2 * Math.sin(ph * 6), _t.y + 22 + 24 * ph, _t.z + 4); s.scale.setScalar(6 + 8 * ph); s.material.opacity = p.zz * Math.sin(ph * P); }); }
}

// ---------------- solved contact poses (computed at load, so they follow the model) ----------------
export function solve(base, vary, end, target, reg = {}) {
  const keys = Object.keys(vary), p = { ...REST, ...base }; let best = null;
  const cost = () => { kin(p); return endW(end, _t).distanceToSquared(target) + keys.reduce((s, k) => s + (reg[k] ?? 0) * p[k] * p[k], 0); };
  const grid = (rng, i = 0) => { if (i === keys.length) { const e = cost(); if (!best || e < best.e) best = { e, v: keys.map(k => p[k]) }; return; }
    const [lo, hi, st] = rng[keys[i]]; for (let v = lo; v <= hi + 1e-9; v += st) { p[keys[i]] = v; grid(rng, i + 1); } };
  grid(vary);
  for (let pass = 0; pass < 2; pass++) {       // refine around the best
    const r = {}; keys.forEach((k, i) => { const st = vary[k][2] / (4 ** (pass + 1)); r[k] = [best.v[i] - 2 * st * 2, best.v[i] + 2 * st * 2, st]; });
    grid(r);
  }
  const out = { ...base }; keys.forEach((k, i) => out[k] = +best.v[i].toFixed(3));
  out._err = +Math.sqrt(best.e).toFixed(2); return out;
}
export const S = {};
S.strike = solve({ sq: -0.06 }, { rz: [-0.8, 0.05, 0.05], bz: [-0.7, 0.05, 0.05], hz: [-0.6, 0.4, 0.05] }, 'tip', V3(44, 18.5, 0), { hz: 20, bz: 8 });
S.knobFace = solve({ hs: P, sq: -0.06 }, { rz: [-1.0, 0.1, 0.05], bz: [-0.8, 0.1, 0.05], hz: [-1.1, 0.6, 0.05] }, 'face', V3(41, 17.5, 0), { hz: 10, bz: 8 });
S.write = solve({ sq: -0.04 }, { rx: [0, 0.6, 0.06], rz: [-1.2, 0.1, 0.1], bz: [-0.8, 0.3, 0.1], hz: [-1.6, 0.3, 0.15] }, 'tip', V3(PAD.x + 2, PAD.y + 1.2, PAD.z), { hz: 2, bz: 2, rx: 6 });
S.bat = solve({}, { rx: [0, 0.6, 0.06], rz: [0, 0.7, 0.06], bz: [0, 0.6, 0.06], hz: [-0.2, 1.6, 0.12] }, 'face', PLANE0, { bz: 2 });
export const NETPOSE = { rx: 0.22, rz: -0.08, bz: -0.05, hz: 0.25 };
export const NETPOS = (() => { kin({ ...REST, ...NETPOSE }); return endW('tip', V3(0, 0, 0)).add(V3(9, -6, 1.5)); })();   // the net sits right of the tip: he draws on its left half
console.log('[chip] solved', JSON.stringify(S));
export const pick = (o, ...k) => Object.fromEntries(k.filter(n => o[n] !== undefined).map(n => [n, o[n]]));
export const add = (o, d) => Object.fromEntries(Object.entries(d).map(([k, v]) => [k, (o[k] ?? REST[k]) + v]));

// ---------------- expressions ----------------
export const EXPR = {
  neutral: {},
  happy: { brow: 2.6, tilt: -0.15, ps: 1.18, hz: 0.14 },
  surprised: { brow: 5, es: 1.2, ps: 0.72, sq: -0.08 },
  focused: { brow: -1.4, tilt: 0.38, bl: 0.3, ps: 1.1 },
  suspicious: { blL: 0.5, blR: 0.25, browL: -1.6, browR: 2, tilt: 0.12, lx: 2.6, hz: -0.06 },
  sleepy: { bl: 0.62, brow: -0.6, tilt: -0.22, hz: -0.12, ly: -1.2 },
  thinking: { lx: -2.6, ly: 3.2, browL: 2.6, browR: -0.6, hz: 0.16, rz: 0.1 },
};

// ---------------- animations: [ms, params, easing into this key] ----------------
// events [ms, name, arg]; loop {at, to, p} (Agent branching); exit = ms where the "put it away" section starts
export const EASE = { l: t => t, io: t => t * t * (3 - 2 * t), i: t => t * t, o: t => 1 - (1 - t) ** 2,
  b: t => { const c1 = 1.70158, c3 = c1 + 1; return 1 + c3 * (t - 1) ** 3 + c1 * (t - 1) ** 2; } };
export const blink = t => [[t, { bl: 0 }, 'l'], [t + 60, { bl: 1 }, 'i'], [t + 150, { bl: 0 }, 'o']];
export const HAPPY = { brow: 2.6, tilt: -0.15, ps: 1.2, hz: 0.14 }, CALM = { brow: 0, tilt: 0, ps: 1, es: 1, hz: 0.03, lx: 0, ly: 0 };
export const BODY0 = { rx: 0, rz: 0.02, bx: 0, bz: 0, sz: 0, sq: 0, hx: 0, hy: 0, hz: 0.03, hs: 0, tx: 0, ty: 0, tz: 0 };
export function look(lx, ly, hy, hx) {
  return { keys: [[300, { lx, ly, hy, hx, brow: ly > 0 ? 1.5 : 0.4 }, 'o'], ...blink(900), [1500, { lx, ly, hy, hx }, 'l'],
    [1800, { lx: 0, ly: 0, hy: 0, hx: 0, brow: 0 }, 'io']], exit: 1500 };
}
export function gesture(pose, eyes) {
  return { keys: [[380, { ...pose, ...eyes, brow: 2.2 }, 'o'], [1750, pose, 'l'], ...blink(1100),
    [2250, { ...BODY0, lx: 0, ly: 0, brow: 0 }, 'io']], exit: 1750 };
}
export const strikeAt = (t, solved, windup, ev) => [            // wind-up, strike (solved contact), recoil
  [t - 140, windup, 'io'], [t, { ...pick(solved, 'rx', 'rz', 'bz', 'hz', 'hs'), sq: -0.06 }, 'i'],
  [t + 90, { ...add(solved, { rz: 0.05, bz: 0.06, hz: 0.12 }), sq: 0.03 }, 'o']];
export const WIND = { rz: 0.16, bz: 0.1, hz: 0.45, sq: 0.08, brow: -1, tilt: 0.3 };

export const ANIMS = {
  RestPose: { keys: [[0, {}, 'l']] },
  Show: { keys: [[0, { gs: 0 }, 'l'], [380, { gs: 1.08 }, 'o'], [520, { gs: 0.97 }, 'io'], [650, { gs: 1 }, 'io'], ...blink(800), [1000, {}, 'l']], events: [[0, 'pop']] },
  Hide: { keys: [[160, { gs: 1.06, sq: -0.05 }, 'o'], [450, { gs: 0, sq: 0.1 }, 'i']], events: [[160, 'whoosh']] },

  // knocks on the inside of the screen glass with the hammer face, three times, then "hey!"
  GetAttention: { keys: [
    [220, { rx: -0.2, bx: -0.12, sq: 0.14, hx: -0.15, brow: -1, tilt: 0.2, ps: 1.1 }, 'o'],
    [330, { ty: 12, tz: 34, sq: -0.12 }, 'o'],
    [430, { ty: 6, tz: 70, rx: 0.4, bx: 0.5, sq: -0.1, hx: -0.75, hs: 1.45, brow: 2, tilt: 0, es: 1.1 }, 'i'],
    [490, { rx: 0.33, bx: 0.42, sq: -0.02, tz: 67 }, 'o'], [590, { rx: 0.4, bx: 0.5, sq: -0.1, tz: 70 }, 'i'],
    [650, { rx: 0.33, bx: 0.42, sq: -0.02, tz: 67 }, 'o'], [750, { rx: 0.4, bx: 0.5, sq: -0.1, tz: 70, ty: 6, hs: 1.45, hx: -0.75 }, 'i'],
    [900, { ty: 14, tz: 30, rx: 0, bx: 0, hs: 0.3, hx: -0.2, sq: -0.08 }, 'o'],
    [1020, { ty: 0, tz: 0, rx: -0.1, bx: -0.08, sq: 0.1, hx: -0.1, hs: 0, brow: 4.6, es: 1.28, ps: 1.25 }, 'i'],
    [1260, { rx: 0.03, bx: 0, sq: -0.03, hx: 0 }, 'io'], [1460, { rx: 0, sq: 0 }, 'io'],
    [2300, { brow: 4.6, es: 1.28, ps: 1.25 }, 'l'], [2800, { brow: 0, tilt: 0, es: 1, ps: 1 }, 'io']],
    events: [[430, 'knock'], [590, 'knock'], [750, 'knock']] },

  Greeting: { keys: [
    [220, { sq: 0.12, brow: -0.5 }, 'o'], [430, { ty: 14, sq: -0.12, brow: 3, es: 1.12 }, 'o'], [600, { ty: 0, sq: 0.1 }, 'i'],
    [780, { sq: -0.03 }, 'o'], [900, { sq: 0 }, 'io'],
    [1250, { rx: 0.42, hx: -0.25, bl: 0.85, brow: 2, es: 1 }, 'io'], [1700, { rx: 0.42, hx: -0.25, bl: 0.85 }, 'l'],
    [2050, { rx: -0.05, hx: 0.05, bl: 0, ...HAPPY }, 'o'], [2300, { rx: 0, hx: 0 }, 'io'], [2600, { ps: 1.2 }, 'l'], [3000, CALM, 'io']],
    events: [[430, 'boing']] },
  GoodBye: { keys: [
    [300, { hz: 0.38, rz: 0.06, brow: 2.5, ps: 1.15, tilt: -0.15 }, 'io'], [600, { hz: -0.15 }, 'io'], [900, { hz: 0.38 }, 'io'],
    [1200, { hz: -0.15 }, 'io'], [1500, { hz: 0.2 }, 'io'],
    [1900, { rx: 0.4, hx: -0.2, bl: 0.85, hz: 0.03, rz: 0.02 }, 'io'], [2400, { rx: 0.4, bl: 0.85 }, 'l'],
    [2800, { rx: 0, hx: 0, bl: 0 }, 'io'], [3400, CALM, 'io']] },
  Wave: { keys: [
    [250, { rz: 0.08, brow: 2.2, ps: 1.15, tilt: -0.12, sq: -0.03 }, 'io'], [500, { hz: 0.4 }, 'io'], [750, { hz: -0.1 }, 'io'],
    [1000, { hz: 0.4 }, 'io'], [1250, { hz: -0.1 }, 'io'], [1500, { hz: 0.3 }, 'io'], [1800, { hz: 0.03, rz: 0.02, sq: 0 }, 'io'],
    [2400, CALM, 'io']] },
  Explain: { keys: [
    [300, { rx: 0.1, hz: 0.12, brow: 2, browL: 0.8, tilt: -0.08 }, 'io'], [650, { hx: 0.12 }, 'io'], [900, { hx: -0.04 }, 'io'],
    [1100, { hx: 0 }, 'io'], [1500, { rx: 0, browL: 0, ...CALM }, 'io']] },
  Alert: { keys: [
    [120, { sq: -0.15, brow: 4.5, es: 1.25, ps: 0.8 }, 'o'], [280, { sq: 0.06 }, 'io'], [420, { sq: 0 }, 'io'],
    [950, { brow: 4.5, es: 1.25, ps: 0.8 }, 'l'], [1300, CALM, 'io']], events: [[0, 'pop']] },
  Congratulate: { keys: [
    [250, { sq: 0.15, brow: -0.5 }, 'o'], [520, { ty: 16, sq: -0.15, ry: 0, brow: 3, bl: 0.55, ps: 1.2 }, 'o'],
    [950, { ty: 18, ry: 2 * P }, 'io'], [1220, { ty: 0, sq: 0.14 }, 'i'], [1400, { sq: -0.05 }, 'o'], [1550, { sq: 0 }, 'io'],
    [2700, { bl: 0.55, brow: 3, ps: 1.2 }, 'l'], [3400, { bl: 0, ...CALM }, 'io']],
    events: [[520, 'boing'], [950, 'sparkle', 'head'], [1300, 'sparkle', 'head']] },

  // the hand lens pops up in front of his right eye; he reads the screen through it
  Thinking: { keys: [
    [300, { rz: 0.1, hz: 0.18, lx: -2.6, ly: 3.2, browL: 2.6, browR: -0.6 }, 'io'], [650, { lens: 0 }, 'l'],
    [920, { lens: 1, rz: -0.02, rx: 0.12, hz: -0.05, hy: 0.22, eR: 1.6, lx: 0, ly: 0, browL: 1.2, browR: 2.2 }, 'b'],
    [1500, { lx: -2.2, ly: -0.5, hy: 0.3 }, 'io'], [2200, { lx: 2.2, ly: -0.3, hy: 0.14 }, 'io'],
    [2700, { lx: 0.5, ly: 0.6, browR: 3 }, 'io'], [3100, { lx: 0.5 }, 'l'],
    [3450, { lens: 0, eR: 1, rx: 0, hy: 0, rz: 0.02, hz: 0.03, lx: 0, ly: 0, browL: 0, browR: 0 }, 'i'], [3900, { browR: 0 }, 'io']],
    events: [[650, 'pop']], loop: { at: 3100, to: 1100, p: 0.65 }, exit: 3100 },

  // takes a bearing: the compass at his chest, he turns left and right, the needle keeps north
  Searching: { keys: [
    [300, { ly: -2, rx: 0.08, brow: 1 }, 'io'], [350, { comp: 0 }, 'l'], [700, { comp: 1, compN: 1.6 }, 'b'],
    [1000, { compN: -1.0, ly: -3, hz: -0.08 }, 'o'], [1300, { compN: 0.6 }, 'io'], [1600, { compN: -0.3 }, 'io'], [1900, { compN: 0.1 }, 'io'],
    [2100, { compN: 0 }, 'io'],
    [2700, { ry: -0.6, lx: -2.5, ly: -1, brow: 2.4, browL: 1 }, 'io'], [3100, { ry: -0.6 }, 'l'],
    [3800, { ry: 0.6, lx: 2.5, browL: 0, browR: 1 }, 'io'], [4200, { ry: 0.6 }, 'l'],
    [4700, { ry: 0, lx: 0, ly: -2.6, browR: 0 }, 'io'],
    [5000, { comp: 0, ly: 0, rx: 0, hz: 0.03, brow: 0 }, 'i'], [5500, { brow: 0 }, 'io']],
    events: [[350, 'pop']], loop: { at: 4700, to: 2100, p: 0.5 }, exit: 4700 },

  // reads the field notebook, flips a page, "hm"
  CheckingSomething: { keys: [
    [300, { rx: 0.12, ly: -2.2, brow: 1.2 }, 'io'], [350, { book: 0 }, 'l'], [700, { book: 1 }, 'b'],
    [1000, { lx: -2.4, ly: -1.8 }, 'io'], [1400, { lx: 2.4, ly: -1.9 }, 'l'], [1550, { lx: -2.4, ly: -2.6 }, 'io'], [1950, { lx: 2.4, ly: -2.7 }, 'l'],
    [2250, { lx: 2, ly: -2, bookF: 0 }, 'io'], [2650, { bookF: 1, lx: -1.5, ly: -2 }, 'io'],
    [2850, { hx: 0.12 }, 'io'], [3050, { hx: -0.02 }, 'io'], [3250, { hx: 0.1 }, 'io'], [3450, { hx: 0, lx: 0, ly: -2.2, browL: 2, tilt: -0.1 }, 'io'],
    [3900, { browL: 2 }, 'l'], [4250, { book: 0, rx: 0, ly: 0, browL: 0, tilt: 0 }, 'i'], [4700, { brow: 0 }, 'io']],
    events: [[350, 'pop'], [2250, 'rustle']], loop: { at: 2200, to: 1000, p: 0.45 }, exit: 3900 },

  // writes field notes with the pick tip, on the notebook lying on the slab
  Writing: (() => { const w = S.write, near = { ...pick(w, 'rx', 'rz', 'bz'), hz: w.hz + 0.25, sq: 0 }, k = [
    [300, { lx: 1.5, ly: -3, brow: 0.5 }, 'io'], [350, { pad: 0 }, 'l'], [650, { pad: 1 }, 'b'],
    [1000, { ...near, brow: -0.8, tilt: 0.25, ly: -3.5 }, 'io'], [1200, { padW: 0 }, 'l'], [3600, { padW: 1 }, 'l']];
    for (let t = 1200, i = 0; t <= 3600; t += 150, i++) k.push([t, { ...pick(w, 'rx', 'bz', 'sq'), hz: w.hz + (i % 2 ? 0.06 : -0.01), rz: w.rz + (i % 2 ? 0.02 : -0.02) }, 'io']);
    k.push([3900, near, 'io'], [4250, { ...BODY0, ly: -2.5, lx: 1.5, brow: 2, tilt: -0.1, ps: 1.15 }, 'io'], [4900, { ly: -2.5 }, 'l'],
      [5200, { pad: 0, ly: 0, lx: 0 }, 'i'], [5800, CALM, 'io']);
    return { keys: k, events: [[350, 'pop'], [1200, 'scribble'], [1900, 'scribble'], [2600, 'scribble'], [3300, 'scribble']], exit: 3700 }; })(),

  // chips a sample off the knob straight into a sample bag, ties it
  Save: { keys: [
    [300, { lx: -3, ly: -2.5 }, 'io'], [350, { bag: 0 }, 'l'], [650, { bag: 1 }, 'b'], [900, { lx: 3, ly: -2.5 }, 'io'],
    ...strikeAt(1420, S.strike, WIND),
    [1850, { ...BODY0, brow: 1.5, tilt: 0, track: 1 }, 'io'], [2200, { track: 1 }, 'l'],
    [2400, { track: 0, lx: -3, ly: -2.5 }, 'io'], [2500, { bagC: 0 }, 'l'], [2800, { bagC: 1 }, 'b'],
    [3300, { ...HAPPY, lx: 0, ly: 0 }, 'io'], [4200, { bag: 1 }, 'l'], [4600, { bag: 0 }, 'i'], [5200, { ...CALM, bagC: 0 }, 'io']],
    events: [[350, 'pop'], [1420, 'chip', { to: V3(BAG.x, BAG.y + 21, BAG.z), T: 0.75 }], [2500, 'rustle']], track: 'chip' },

  // stamps an ammonite print into the slab with the hammer face
  Print: { keys: [   // stamps an ammonite print into the knob's top with the hammer face
    [300, { lx: 3, ly: -3, rz: -0.05 }, 'io'],
    [760, { hs: P, rz: 0.2, bz: 0.12, hz: 0.5, sq: 0.1, brow: -1, tilt: 0.3 }, 'io'],
    [900, { ...pick(S.knobFace, 'rz', 'bz', 'hz', 'hs'), sq: -0.06 }, 'i'], [900, { amm: 0 }, 'l'], [940, { amm: 1 }, 'o'],
    [1040, { ...add(S.knobFace, { rz: 0.05, bz: 0.05, hz: 0.1 }), sq: 0.04 }, 'o'], [1350, { ...pick(S.knobFace, 'rz', 'bz', 'hz', 'hs'), sq: 0 }, 'io'],
    [1700, { ...BODY0, brow: 2, tilt: 0, lx: 3, ly: -3.5, es: 1.1 }, 'io'], [2700, { lx: 3 }, 'l'],
    [3000, { ...BODY0, ...HAPPY, lx: 0, ly: 0, es: 1 }, 'io'], [3800, { amm: 1 }, 'l'], [4300, { amm: 0 }, 'io'], [4700, CALM, 'io']],
    events: [[900, 'thud']] },

  // folds a paper plane and bats it away with the hammer face
  SendMail: { keys: [
    [300, { lx: -3, ly: -1 }, 'io'], [350, { plane: 0 }, 'l'], [650, { plane: 1 }, 'b'],
    [1100, { rz: -0.25, bz: -0.15, hz: -0.4, sq: 0.06, brow: -1, tilt: 0.3, lx: -3, ly: -1.5 }, 'io'],
    [1300, { ...pick(S.bat, 'rx', 'rz', 'bz', 'hz'), sq: -0.05 }, 'i'], [1300, { planeT: 0, track: 0 }, 'l'],
    [1500, { ...add(S.bat, { rz: 0.1, bz: 0.1, hz: 0.3 }), track: 1 }, 'o'], [2900, { planeT: 1 }, 'l'],
    [2000, { ...BODY0, brow: 2.5, tilt: 0, es: 1.1 }, 'io'], [2700, { track: 1 }, 'l'], [2900, { track: 0 }, 'io'],
    [2900, { plane: 1 }, 'l'], [2950, { plane: 0 }, 'l'], [3300, { ...HAPPY, lx: 0, ly: 0 }, 'io'], [4200, { ps: 1.2 }, 'l'], [4700, CALM, 'io']],
    events: [[350, 'pop'], [1300, 'whoosh']], track: 'plane' },

  // smashes the knob to bits; it grows back
  EmptyTrash: { keys: [
    [300, { lx: 3, ly: -2, brow: -0.6, tilt: 0.3 }, 'io'],
    [800, { hs: P, rz: 0.2, bz: 0.12, hz: 0.5, sq: 0.1 }, 'io'], [960, { ...pick(S.knobFace, 'rz', 'bz', 'hz', 'hs'), sq: -0.08 }, 'i'],
    [960, { knob: 1 }, 'l'], [970, { knob: 0 }, 'l'],
    [1100, { ...add(S.knobFace, { rz: 0.06, bz: 0.06, hz: 0.15 }), sq: 0.03 }, 'o'],
    [1500, { ...BODY0, brow: 3, tilt: 0, es: 1.2, track: 1 }, 'io'], [2600, { track: 1 }, 'l'],
    [2800, { track: 0, lx: 3, ly: -1.5, ...HAPPY, es: 1 }, 'io'],
    [3600, { knob: 0 }, 'l'], [4000, { knob: 1 }, 'b'], [4100, { brow: 3.5, es: 1.15, hz: 0.03 }, 'io'], [4800, { ...CALM, tilt: 0 }, 'io'], [5600, {}, 'l']],
    events: [[960, 'shatter'], [3600, 'pop']], track: 'shard' },

  // plots three planes and their poles on a stereonet with the pick tip
  GetArtsy: (() => { const k = [
    [300, { lx: 2.5, ly: 0.5, brow: 1.5 }, 'io'], [350, { net: 0 }, 'l'], [700, { net: 1 }, 'b'],
    [1000, { ...NETPOSE, brow: -0.5, tilt: 0.2, lx: 2.5, ly: -0.5 }, 'io'], [1100, { netD: 0 }, 'l'], [3300, { netD: 1 }, 'l']];
    for (let t = 1100, i = 0; t <= 3300; t += 180, i++) k.push([t, { hz: NETPOSE.hz + (i % 2 ? 0.05 : -0.03), rz: NETPOSE.rz + (i % 3 - 1) * 0.03 }, 'io']);
    k.push([3700, { ...BODY0, hz: 0.1, lx: 2.5, ly: 0, ...HAPPY, ps: 1.25 }, 'io'], [4400, { ps: 1.25 }, 'l'], [4700, { net: 0 }, 'i'], [5200, CALM, 'io']);
    return { keys: k, events: [[350, 'pop'], [1100, 'scribble'], [2200, 'scribble'], [3700, 'chime']] }; })(),

  // a handheld XRF on the knob: beam, beeps, element bars; "ooh"
  GetTechy: { keys: [
    [300, { lx: 2.5, ly: -0.5, brow: 1 }, 'io'], [350, { xrf: 0 }, 'l'], [650, { xrf: 1 }, 'b'],
    [900, { lx: 3, ly: -2, brow: -0.5, tilt: 0.2 }, 'io'], [1000, { beam: 0 }, 'l'], [1050, { beam: 1, xrfD: 0 }, 'l'], [2600, { beam: 1, xrfD: 1 }, 'l'], [2650, { beam: 0 }, 'l'],
    [1600, { lx: 2, ly: 0.5 }, 'io'], [2700, { lx: 2, ly: 0.5, brow: 3.5, es: 1.15, tilt: -0.1 }, 'io'], [3600, { es: 1.15 }, 'l'],
    [3900, { xrf: 0 }, 'i'], [4800, CALM, 'io']],
    events: [[350, 'pop'], [1050, 'beep'], [1600, 'beep'], [2600, 'beep']] },

  // a quartz crystal rises from behind the knob, glowing; awe
  GetWizardy: { keys: [
    [300, { lx: 3, ly: -1.5, brow: 2 }, 'io'], [400, { crys: 0, crysY: 0, crysR: 0 }, 'l'], [1400, { crys: 1, crysY: 1 }, 'o'], [3600, { crysR: 4 * P }, 'l'],
    [1400, { glow: 0 }, 'l'], [1700, { glow: 1 }, 'io'], [2300, { glow: 0.4 }, 'io'], [2700, { glow: 1 }, 'io'],
    [600, { track: 1 }, 'io'], [1500, { es: 1.3, ps: 1.45, brow: 4, hz: 0.12 }, 'io'], [3000, { track: 1, es: 1.3, ps: 1.45 }, 'l'],
    [3400, { crys: 0, glow: 0, track: 0 }, 'i'], [4000, CALM, 'io']],
    events: [[400, 'chime'], [1700, 'sparkle', 'crystal'], [2700, 'sparkle', 'crystal']], track: 'crystal' },

  Hearing_1: { keys: [
    [400, { hz: 0.22, hy: 0.3, rz: 0.06, lx: -2.5, ly: 2, browL: 2.2, browR: 0.3 }, 'io'],
    [1200, { hx: 0.1 }, 'io'], [1500, { hx: -0.03 }, 'io'], ...blink(2000), [2400, { hx: 0.08 }, 'io'], [2700, { hx: 0 }, 'io'],
    [3600, { lx: -2, ly: 1.5 }, 'io'], [4200, { browL: 2.2 }, 'l'],
    [4800, { hz: 0.03, hy: 0, rz: 0.02, lx: 0, ly: 0, browL: 0, browR: 0 }, 'io'], [5400, { hx: 0 }, 'io']],
    loop: { at: 4200, to: 1000, p: 0.6 }, exit: 4200 },

  // works on it: quick taps on the knob with the hammer face
  Processing: (() => { const kf = S.knobFace, up = { ...add(kf, { rz: 0.08, bz: 0.06, hz: 0.3 }), hs: P }, k = [
    [400, { ...up, brow: -0.8, tilt: 0.35, lx: 3, ly: -2 }, 'io']], ev = [];
    for (let t = 600; t <= 2700; t += 300) { k.push([t, { ...pick(kf, 'rz', 'bz', 'hz') }, 'i'], [t + 150, pick(up, 'rz', 'bz', 'hz'), 'o']); ev.push([t, 'tap']); }
    k.push([3300, { ...BODY0, lx: 0, ly: 0, brow: 0, tilt: 0 }, 'io'], [4000, {}, 'l']);
    return { keys: k, events: ev, loop: { at: 2850, to: 600, p: 0.7 }, exit: 2850 }; })(),

  GestureRight: gesture({ rz: -0.14, tx: 3, hz: -0.08 }, { lx: 3 }),
  GestureLeft: gesture({ hs: P, rz: 0.14, tx: -3, hz: 0.08 }, { lx: -3 }),
  GestureUp: gesture({ hz: 1.25, rz: -0.05, sq: -0.08 }, { ly: 3, lx: 1.5 }),
  GestureDown: gesture({ hz: -1.0, rz: -0.1, rx: 0.1 }, { ly: -3, lx: 2 }),
  LookLeft: look(-3, 0, -0.35, 0), LookRight: look(3, 0, 0.35, 0), LookUp: look(0, 3, 0, -0.15), LookDown: look(0, -3, 0, 0.15),
  LookUpLeft: look(-2.4, 2.4, -0.25, -0.1), LookUpRight: look(2.4, 2.4, 0.25, -0.1),
  LookDownLeft: look(-2.4, -2.4, -0.25, 0.1), LookDownRight: look(2.4, -2.4, 0.25, 0.1),

  Idle1_1: { keys: [
    [400, { lx: -3, hy: -0.2 }, 'io'], ...blink(900), [1600, { lx: -3 }, 'l'], [2000, { lx: 3, hy: 0.2 }, 'io'], [3000, { lx: 3 }, 'l'],
    [3400, { lx: 0, ly: 3, hy: 0, hx: -0.1, brow: 1.5 }, 'io'], ...blink(4000), [4600, { ly: 3 }, 'l'], [5000, { ly: 0, hx: 0, brow: 0 }, 'io'],
    ...blink(5800), [7000, {}, 'l']] },
  IdleSideToSide: { keys: [
    [700, { rz: 0.14, sz: 0.05, hz: -0.08, lx: -2.5 }, 'io'], [1400, { rz: 0.14 }, 'l'], ...blink(2000),
    [2300, { rz: -0.12, sz: -0.05, hz: 0.12, lx: 2.5 }, 'io'], [3000, { rz: -0.12 }, 'l'],
    [3900, { rz: 0.1, sz: 0.04, hz: -0.05, lx: -2 }, 'io'], [4800, { rz: 0.02, sz: 0, hz: 0.03, lx: 0 }, 'io'], [5600, {}, 'l']] },
  IdleEyeBrowRaise: { keys: [[200, { brow: 3 }, 'o'], [450, { brow: 0 }, 'io'], [650, { brow: 3 }, 'o'], [900, { brow: 0 }, 'io'], [1500, { brow: 0 }, 'l']] },
  IdleHeadScratch: { keys: [   // puzzled: head tilt, one brow up, a little shake
    [300, { hz: 0.18, hy: -0.15, lx: -2, ly: 2.5, browL: 2.5, browR: -0.8 }, 'io'],
    [600, { hy: 0.1 }, 'io'], [850, { hy: -0.15 }, 'io'], [1100, { hy: 0.05 }, 'io'], [1600, { browL: 2.5 }, 'l'],
    [2200, { hz: 0.03, hy: 0, lx: 0, ly: 0, browL: 0, browR: 0 }, 'io']] },
  IdleFingerTap: { keys: [     // bored: taps his butt on the rock
    [200, { bl: 0.35, lx: 2.5, ly: 1, tilt: 0.1, brow: -0.3 }, 'io'],
    [350, { ty: 2.5, sq: -0.03 }, 'o'], [450, { ty: 0, sq: 0.04 }, 'i'], [650, { ty: 2.5, sq: -0.03 }, 'o'], [750, { ty: 0, sq: 0.04 }, 'i'],
    [950, { ty: 2.5, sq: -0.03 }, 'o'], [1050, { ty: 0, sq: 0.04 }, 'i'], [1200, { sq: 0 }, 'io'], [1800, { bl: 0, lx: 0, ly: 0, tilt: 0, brow: 0 }, 'io']],
    events: [[450, 'tap'], [750, 'tap'], [1050, 'tap']] },
  IdleSnooze: (() => { const k = [
    [800, { bl: 0.45, brow: -0.5, tilt: -0.2 }, 'io'], [1300, { bl: 0.2 }, 'io'], [2000, { bl: 0.6, hz: -0.15 }, 'io'],
    [3200, { rz: -0.32, bz: -0.1, hz: -0.4, hx: 0.15, bl: 1, brow: -1, tilt: -0.3 }, 'io'],
    [9700, { rz: -0.32, bz: -0.1, hz: -0.4, hx: 0.15, bl: 1, brow: -1, tilt: -0.3 }, 'l'],   // hold the nap
    [3200, { zz: 0, zzT: 0 }, 'l'], [3600, { zz: 1 }, 'io'], [9600, { zz: 1, zzT: 6.6 }, 'l'], [9700, { zz: 0 }, 'l']];
    for (let t = 3650, i = 0; t <= 9200; t += 900, i++) k.push([t, { sq: i % 2 ? 0.04 : -0.01 }, 'io']);
    k.push([9800, { ...BODY0, bl: 0, brow: 4.5, es: 1.3, ps: 0.75, sq: -0.12, ty: 6, tilt: 0 }, 'o'], [10100, { ty: 0, sq: 0.08 }, 'i'], [10300, { sq: 0 }, 'io'],
      [10700, { lx: -3 }, 'io'], [11200, { lx: 3 }, 'io'], [11700, CALM, 'io'], [12000, {}, 'l']);
    return { keys: k, events: [[4100, 'snore'], [5900, 'snore'], [7700, 'snore'], [9800, 'boing']] }; })(),

  // taps the knob with the pick, a chip flies, he watches it land, a pleased hop that jolts it off the slab
  IdleChip: { keys: [
    [350, { lx: 3, ly: -3, hz: -0.12, rz: -0.05, browL: 0.8, browR: 0.8 }, 'io'],
    [760, { ...WIND, browL: 0, browR: 0, ly: -2.5 }, 'io'],
    [880, { ...pick(S.strike, 'rz', 'bz', 'hz'), sq: -0.06 }, 'i'], [960, { ...add(S.strike, { rz: 0.04, bz: 0.05, hz: 0.08 }), sq: 0.03 }, 'o'],
    [1300, { rz: 0.02, bz: 0, hz: 0.1, sq: 0, brow: 2.5, tilt: 0, es: 1.15, track: 1 }, 'io'], [2600, { track: 1, es: 1.15, brow: 2.5 }, 'l'],
    [2900, { track: 0, lx: 0.5, ly: -1.5, brow: 3, tilt: -0.2, ps: 1.2, es: 1.05, hz: 0.12 }, 'io'],
    [3100, { ty: 0, sq: 0.12 }, 'o'], [3300, { ty: 7, sq: -0.1 }, 'o'], [3500, { ty: 0, sq: 0.1 }, 'i'], [3750, { sq: 0 }, 'io'],
    [3700, { track: 0 }, 'l'], [3800, { track: 0.6 }, 'io'], [4300, { track: 0, ...CALM, rz: 0.02, bz: 0 }, 'io']],
    events: [[880, 'chip'], [3500, 'jolt']], track: 'chip' },
};
// compile: per-channel key lists, duration, events with positions / trajectories baked at load
export const MAXEASE = 700;
export const sampleAnim = (a, t, base = REST) => {
  const p = { ...base };
  for (const [k, c] of Object.entries(a.ch)) {
    if (t >= c.at(-1)[0]) { p[k] = c.at(-1)[1]; continue; }
    for (let j = 0; j < c.length - 1; j++) if (t < c[j + 1][0]) { const [t0, v0] = c[j], [t1, v1, e] = c[j + 1];
      // keys mean "arrive at this pose by t1": an eased move takes at most MAXEASE ms and holds before that; linear spans the whole gap
      const s0 = e === 'l' ? t0 : Math.max(t0, t1 - MAXEASE);
      p[k] = t1 === t0 ? v1 : t < s0 ? v0 : v0 + (v1 - v0) * EASE[e]((t - s0) / (t1 - s0)); break; }
  }
  return p;
};
for (const [name, a] of Object.entries(ANIMS)) {
  a.name = name; a.ch = {};
  for (const [t, kp, ease = 'io'] of a.keys) for (const [k, v] of Object.entries(kp)) { if (!(k in REST)) throw new Error(`${name}: unknown param ${k}`);
    (a.ch[k] ??= [[0, REST[k], 'l']]).push([t, v, ease]); }
  for (const c of Object.values(a.ch)) c.sort((x, y) => x[0] - y[0]);
  a.dur = Math.max(0, ...a.keys.map(k => k[0])); a.events = (a.events ?? []).map(([t, name, arg]) => ({ t, name, arg }));
  const jolt = a.events.find(e => e.name === 'jolt');
  for (const ev of a.events) {
    const p = sampleAnim(a, ev.t); kin(p);
    if (ev.name === 'knock') ev.pos = endW('face').add(V3(0, 0, 1.5));
    if (ev.name === 'thud') ev.pos = endW('face').add(V3(0, -1.5, 0));   // dust where the face lands (the knob top)
    if (ev.name === 'chip') { const from = endW('tip');
      ev.sim = ev.arg?.to ? simulate(from, ballistic(from, ev.arg.to, ev.arg.T), V3(9, 5, 13), { catchAt: ev.arg.T })
                          : simulate(from, V3(-20, 125, 13), V3(9, 5, 13), { jolt: jolt ? (jolt.t - ev.t) / 1000 : null }); }
    if (ev.name === 'shatter') { const r = rng(99);
      ev.sims = shardsM.map(() => simulate(V3(KNOB.x + (r() - 0.5) * 10, KNOB.y + 6 + r() * 6, KNOB.z + (r() - 0.5) * 8),
        V3(-40 + r() * 130, 50 + r() * 110, -25 + r() * 75), V3(r() * 20 - 10, r() * 20 - 10, r() * 20 - 10))); }
    if (ev.name === 'sparkle') ev.pos = ev.arg === 'crystal' ? crysPos(p).clone() : (headG.updateMatrixWorld(true), world.updateMatrixWorld(true), headG.getWorldPosition(V3(0, 0, 0)).add(V3(0, 14, 0)));
  }
}

// ---------------- the effects at time t of an animation (pure function of t) ----------------
export let fxCam = null;
export const setFxCam = c => { fxCam = c; };   // ripples face the camera
export function fxAt(a, t) {
  for (const pl of [rings, stars, puffs, chipsM, shardsM]) { pl.forEach(o => o.visible = false); pl.used = 0; }
  trackPos = null; if (!a) return;
  for (const ev of a.events) { if (ev.t > t) continue; const age = (t - ev.t) / 1000;
    if (ev.name === 'knock' && age < 0.5) { const r = rings[rings.used++ % rings.length], s = stars[stars.used++ % stars.length], k = age / 0.5;
      r.visible = s.visible = true; r.position.copy(ev.pos); r.lookAt(fxCam.position); r.scale.setScalar(1 + 15 * k); r.material.opacity = 0.9 * (1 - k);
      s.position.copy(ev.pos); s.scale.setScalar(9 * Math.sin(Math.min(1, age / 0.18) * P) + 0.001); s.material.opacity = 1 - Math.min(1, age / 0.18); }
    if (ev.name === 'chip') { const m = chipsM[chipsM.used++ % chipsM.length]; m.visible = ev.sim.at(age, m); if (a.track === 'chip' && m.visible) trackPos = m.position; }
    if (ev.name === 'shatter') ev.sims.forEach((sim, i) => { const m = shardsM[i]; m.visible = age < 3 && sim.at(age, m); if (i === 0 && a.track === 'shard') trackPos = m.position; });
    if (ev.name === 'sparkle' && age < 0.9) for (let i = 0; i < 6; i++) { const s = stars[stars.used++ % stars.length], ang = i * P / 3 + age * 2;
      s.visible = true; s.position.copy(ev.pos).add(V3(Math.cos(ang) * (8 + 14 * age), Math.sin(ang) * (8 + 14 * age), 4));
      s.scale.setScalar(6 * Math.sin(Math.min(1, age / 0.9) * P) + 0.001); s.material.opacity = 1; }
    if (ev.name === 'thud' && age < 0.8) for (let i = 0; i < 5; i++) { const s = puffs[puffs.used++ % puffs.length], ang = i * 2 * P / 5;
      s.visible = true; s.position.copy(ev.pos).add(V3(Math.cos(ang) * (4 + 12 * age), 2 + 5 * age, Math.sin(ang) * (4 + 12 * age) * 0.5));
      s.scale.setScalar(4 + 8 * age); s.material.opacity = 0.7 * (1 - age / 0.8); }
  }
  if (a.track === 'plane') trackPos = planeG.position;
  if (a.track === 'crystal') trackPos = crysG.position;
}
export function renderState(a, t, p) {    // the one path the page, the strips, the sheet and the exporter all use
  if (a?.track === 'plane') { const k = clamp(p.planeT, 0, 1); PLANEPATH.getPoint(k, planeG.position); }
  if (a?.track === 'crystal') crysG.position.copy(crysPos(p));
  fxAt(a, t); setBody(p, t);
}

