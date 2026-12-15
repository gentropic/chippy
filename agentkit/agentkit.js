// agentkit: the shared engine for our own Agent-style desktop characters (Mr Variogram first; Chip predates it).
// Sweeps, the 90s toon look (Phong + fresnel rim + inverted-hull outlines), keyed animations (ms keys, per-channel
// easing, "arrive by" semantics), canvas textures, deterministic helpers, review sheets, and the export to the
// chippy.exe atlas + manifest (the format acs2sheet.py writes for the real Agent characters).
import * as THREE from 'three';

export const P = Math.PI, clamp = (v, a, b) => Math.min(b, Math.max(a, v)), lerp = (a, b, t) => a + (b - a) * t;
export const sm = (e0, e1, x) => { const t = clamp((x - e0) / (e1 - e0), 0, 1); return t * t * (3 - 2 * t); };
export const V3 = (x, y, z) => new THREE.Vector3(x, y, z);
export function hash(x, y, z) { const s = Math.sin(x * 127.1 + y * 311.7 + z * 74.7) * 43758.5453; return s - Math.floor(s); }
export const rng = seed => () => { seed = (seed * 16807) % 2147483647; return (seed - 1) / 2147483646; };

// ---------------- sweeps: rings of superellipse sections along a spine ----------------
// ring(i, R) fills R.c (centre), R.e1, R.e2 (section axes, e1 x e2 = direction of travel), R.a, R.b (radii), R.n (exponent)
const R = { c: new THREE.Vector3(), e1: new THREE.Vector3(), e2: new THREE.Vector3(), a: 1, b: 1, n: 2 };
export function makeSweep(nRings, nSeg, mat) {
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.BufferAttribute(new Float32Array(nRings * (nSeg + 1) * 3), 3));
  const uv = new Float32Array(nRings * (nSeg + 1) * 2);   // u along the sweep, v around it (for bump / fabric maps)
  for (let i = 0, k = 0; i < nRings; i++) for (let j = 0; j <= nSeg; j++) { uv[k++] = i / (nRings - 1); uv[k++] = j / nSeg; }
  g.setAttribute('uv', new THREE.BufferAttribute(uv, 2));
  const idx = [];
  for (let i = 0; i < nRings - 1; i++) for (let j = 0; j < nSeg; j++) { const a = i * (nSeg + 1) + j, b = a + nSeg + 1; idx.push(a, a + 1, b, b, a + 1, b + 1); }
  g.setIndex(idx);
  const m = new THREE.Mesh(g, mat); m.castShadow = m.receiveShadow = true; m.frustumCulled = false;
  m.userData.sweep = { nRings, nSeg }; return m;
}
export function fillSweep(m, ring) {
  const { nRings, nSeg } = m.userData.sweep, pos = m.geometry.attributes.position.array; let k = 0;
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
// a tube along a list of points (parallel-transport frames), radius r(u); for curves that change every frame
export function tubeAlong(m, pts, radius) {
  const n = pts.length, T = new THREE.Vector3(), N = new THREE.Vector3(0, 0, 1), B = new THREE.Vector3();
  fillSweep(m, (i, r) => {
    T.subVectors(pts[Math.min(n - 1, i + 1)], pts[Math.max(0, i - 1)]).normalize();
    B.crossVectors(T, N).normalize(); N.crossVectors(B, T).normalize();   // keep N ~ +z, re-orthogonalised along the curve
    r.c.copy(pts[i]); r.e1.copy(N); r.e2.copy(B);   // N x B = T
    r.a = r.b = radius(i / (n - 1)); r.n = 2;
  });
}

// ---------------- the 90s toon look ----------------
// Phong (the 90s shading model) with a fresnel rim added to the outgoing light; saturated colours, hard speculars.
export function toon(color, { shininess = 70, specular = '#ffffff', rim = 0.55, rimColor = '#bfe3ff', rimPower = 2.6, emissive = '#000000', side = THREE.FrontSide } = {}) {
  const m = new THREE.MeshPhongMaterial({ color, shininess, specular, emissive, side });
  m.userData.rim = { value: rim }; m.userData.rimColor = { value: new THREE.Color(rimColor) }; m.userData.rimPower = { value: rimPower };
  m.onBeforeCompile = sh => {
    sh.uniforms.rimK = m.userData.rim; sh.uniforms.rimC = m.userData.rimColor; sh.uniforms.rimP = m.userData.rimPower;
    sh.fragmentShader = sh.fragmentShader.replace('#include <common>', '#include <common>\nuniform float rimK; uniform vec3 rimC; uniform float rimP;')
      .replace('#include <opaque_fragment>', `{ float f = pow(1.0 - clamp(dot(normalize(vViewPosition), normal), 0.0, 1.0), rimP);   // fresnel: grazing = 1
        outgoingLight += rimC * rimK * f; }\n#include <opaque_fragment>`);
  };
  return m;
}
// inverted-hull outline: a back-face clone pushed out along its normals (shares the geometry, so it follows sweeps)
const outlineMats = new Map();
export function outline(mesh, width = 0.7, color = '#16121c') {
  const key = width + color; let mat = outlineMats.get(key);
  if (!mat) {
    mat = new THREE.MeshBasicMaterial({ color, side: THREE.BackSide });
    mat.onBeforeCompile = sh => { sh.vertexShader = sh.vertexShader.replace('#include <begin_vertex>', `#include <begin_vertex>\ntransformed += normalize(normal) * ${width.toFixed(3)};`); };
    mat.customProgramCacheKey = () => 'outline:' + width.toFixed(3);   // three caches programs by onBeforeCompile's source: key each width
    outlineMats.set(key, mat);
  }
  const o = new THREE.Mesh(mesh.geometry, mat); o.frustumCulled = false; o.userData.isOutline = true;
  mesh.add(o); return o;
}
export const outlineAll = (root, width, color) => { const ms = []; root.traverse(o => { if (o.isMesh && !o.userData.isOutline && !o.userData.noOutline) ms.push(o); }); ms.forEach(m => outline(m, width, color)); };

// ---------------- canvas textures ----------------
export const canvasTex = (w, h, draw) => { const c = Object.assign(document.createElement('canvas'), { width: w, height: h }), x = c.getContext('2d');
  draw(x, w, h); const t = new THREE.CanvasTexture(c); t.colorSpace = THREE.SRGBColorSpace; t.anisotropy = 4; t.userData = { c, x }; return t; };
export const memo = (tex, k, draw) => { if (tex.userData.k === k) return; tex.userData.k = k; draw(tex.userData.x, tex.userData.c.width, tex.userData.c.height); tex.needsUpdate = true; };

// ---------------- keyed animations ----------------
// keys [ms, {params}, easing into this key]; keys mean "arrive at this pose by t": an eased move takes at most MAXEASE ms
// and holds before that; linear keys span the whole gap. events [ms, name, arg]; loop {at, to, p}; exit = ms.
export const EASE = { l: t => t, io: t => t * t * (3 - 2 * t), i: t => t * t, o: t => 1 - (1 - t) ** 2,
  b: t => { const c1 = 1.70158, c3 = c1 + 1; return 1 + c3 * (t - 1) ** 3 + c1 * (t - 1) ** 2; },
  e: t => t === 0 || t === 1 ? t : 2 ** (-10 * t) * Math.sin((t * 10 - 0.75) * (2 * P) / 3) + 1 };   // elastic out
export const MAXEASE = 700;
export const blink = t => [[t, { bl: 0 }, 'l'], [t + 60, { bl: 1 }, 'i'], [t + 150, { bl: 0 }, 'o']];
export function compileAnims(ANIMS, REST, bakeEvent = () => {}) {
  for (const [name, a] of Object.entries(ANIMS)) {
    a.name = name; a.ch = {};
    for (const [t, kp, ease = 'io'] of a.keys) for (const [k, v] of Object.entries(kp)) {
      if (!(k in REST)) throw new Error(`${name}: unknown param ${k}`);
      (a.ch[k] ??= [[0, REST[k], 'l']]).push([t, v, ease]); }
    for (const c of Object.values(a.ch)) c.sort((x, y) => x[0] - y[0]);
    a.dur = Math.max(0, ...a.keys.map(k => k[0]));
    a.events = (a.events ?? []).map(([t, name, arg]) => ({ t, name, arg }));
    for (const ev of a.events) bakeEvent(a, ev);
  }
  return ANIMS;
}
export function sampleAnim(a, t, base) {
  const p = { ...base };
  for (const [k, c] of Object.entries(a.ch)) {
    if (t >= c.at(-1)[0]) { p[k] = c.at(-1)[1]; continue; }
    for (let j = 0; j < c.length - 1; j++) if (t < c[j + 1][0]) { const [t0, v0] = c[j], [t1, v1, e] = c[j + 1];
      const s0 = e === 'l' ? t0 : Math.max(t0, t1 - MAXEASE);
      p[k] = t1 === t0 ? v1 : t < s0 ? v0 : v0 + (v1 - v0) * EASE[e]((t - s0) / (t1 - s0)); break; }
  }
  return p;
}

// ---------------- persistence (agentkit/serve.py) ----------------
export const saver = app => (name, body, dir = 'out') => fetch(`/save?app=${app}&dir=${dir}&name=${name}`, { method: 'POST', body }).then(r => r.ok).catch(() => false);

// ---------------- review: one row of frames per animation ----------------
export async function contactSheet({ renderer, scene, camera, anims, names, renderAt, nf = 7, w = 200, h = 170, layout }) {
  const cv = document.getElementById('cs') || document.body.appendChild(Object.assign(document.createElement('canvas'), { id: 'cs' }));
  cv.width = w * nf + 120; cv.height = h * names.length; Object.assign(cv.style, { position: 'fixed', left: 0, top: '36px', zIndex: 9, background: '#fff' });
  cv.onclick = () => cv.remove(); const x = cv.getContext('2d'); x.fillStyle = '#fff'; x.fillRect(0, 0, cv.width, cv.height);
  const pr = renderer.getPixelRatio(); renderer.setPixelRatio(1); renderer.setSize(w, h, false); camera.aspect = w / h; camera.updateProjectionMatrix();
  names.forEach((n, row) => { const a = anims[n]; x.fillStyle = '#000'; x.font = '12px system-ui'; x.fillText(n, 4, row * h + 14);
    for (let i = 0; i < nf; i++) { const t = Math.round(a.dur * i / (nf - 1)); renderAt(a, t); renderer.setClearColor('#ffffff', 1); renderer.render(scene, camera);
      x.drawImage(renderer.domElement, 120 + i * w, row * h); x.fillStyle = '#c00'; x.fillText(t, 122 + i * w, row * h + 12); } });
  renderer.setPixelRatio(pr); layout(); return names.length;
}

// ---------------- export for chippy.exe: atlas (32-bit BMP, straight alpha) + manifest (.txt) ----------------
export async function exportAgent({ renderer, scene, camera, anims, names = Object.keys(anims), renderAt, states, sounds, evsound = {},
  FW, FH, SS = 3, step = 100, balloon = 'BALLOON 2 28 0 0 0 255 255 225 0 0 0 -13 400 MS Sans Serif', save, base, progress = () => {}, format = 'bmp' }) {
  // format 'pak': the sprites go straight into <base>.pak (an index + one PNG per unique frame, spak.py's layout), no BMP atlas
  const keep = renderer.getPixelRatio(); renderer.setPixelRatio(1); renderer.setSize(FW * SS, FH * SS, false);
  const mid = Object.assign(document.createElement('canvas'), { width: FW * 2, height: FH * 2 }).getContext('2d');
  const small = Object.assign(document.createElement('canvas'), { width: FW, height: FH }).getContext('2d', { willReadFrequently: true });
  mid.imageSmoothingQuality = small.imageSmoothingQuality = 'high';
  const uniq = [], byHash = new Map(), manifest = [], clipped = {};
  for (const n of names) {
    const a = anims[n], nf = Math.floor(a.dur / step) + 1, frames = [];
    for (let i = 0; i < nf; i++) {
      renderAt(a, i * step);
      renderer.setClearColor(0x000000, 0); renderer.clear(); renderer.render(scene, camera);
      mid.clearRect(0, 0, FW * 2, FH * 2); mid.drawImage(renderer.domElement, 0, 0, FW * 2, FH * 2);
      small.clearRect(0, 0, FW, FH); small.drawImage(mid.canvas, 0, 0, FW, FH);
      const img = small.getImageData(0, 0, FW, FH), d = img.data;
      let edge = false;
      for (let x = 0; x < FW && !edge; x++) edge = d[x * 4 + 3] > 40 || d[((FH - 1) * FW + x) * 4 + 3] > 40;
      for (let y = 0; y < FH && !edge; y++) edge = d[y * FW * 4 + 3] > 40 || d[(y * FW + FW - 1) * 4 + 3] > 40;
      if (edge) clipped[n] = (clipped[n] ?? 0) + 1;
      const h = [...new Uint8Array(await crypto.subtle.digest('SHA-1', d))].map(b => b.toString(16).padStart(2, '0')).join('');
      let k = byHash.get(h); if (k === undefined) { k = uniq.length; uniq.push(img); byHash.set(h, k); }
      frames.push({ k, snd: -1, exit: -2, br: [] });
    }
    for (const ev of a.events) { const s = sounds.indexOf(evsound[ev.name] ?? ev.name), f = frames[Math.min(nf - 1, Math.round(ev.t / step))]; if (s >= 0 && f.snd < 0) f.snd = s; }
    if (a.loop) frames[Math.round(a.loop.at / step)].br.push([Math.round(a.loop.to / step), Math.round(a.loop.p * 100)]);
    if (a.exit) { const x = Math.round(a.exit / step); for (let i = 0; i < x; i++) frames[i].exit = x; }
    manifest.push([n, frames]); progress(`${n} (${uniq.length} unique frames)`);
  }
  const cols = Math.floor(4096 / FW), rows = Math.ceil(uniq.length / cols), AW = cols * FW, AH = rows * FH;
  const pos = k => `${(k % cols) * FW} ${Math.floor(k / cols) * FH}`;
  const txt = [`CHAR ${FW} ${FH} ${sounds.length} ${manifest.length}`, balloon,
    ...Object.entries(states).map(([s, l]) => `STATE ${s} ${l.length} ${l.join(' ')}`),
    ...manifest.flatMap(([n, fr]) => [`ANIM ${n} 2 - ${fr.length}`,
      ...fr.map(f => `F ${step / 10} ${pos(f.k)} ${f.snd} ${f.exit} ${f.br.length} ${f.br.flat().join(' ')}`.trimEnd())])].join('\n') + '\n';
  if (format === 'pak') {
    const cv = new OffscreenCanvas(FW, FH), cx = cv.getContext('2d'), pngs = [];
    for (let i = 0; i < uniq.length; i++) { cx.putImageData(uniq[i], 0, 0); pngs.push(new Uint8Array(await (await cv.convertToBlob({ type: 'image/png' })).arrayBuffer()));
      if (i % 50 === 0) progress(`png ${i}/${uniq.length}`); }
    const n = pngs.length, head = 24 + (n + 1) * 4, hv = new DataView(new ArrayBuffer(head));
    [0x53, 0x50, 0x41, 0x4b].forEach((c, i) => hv.setUint8(i, c));
    [1, FW, FH, cols, n].forEach((v, i) => hv.setUint32(4 + i * 4, v, true));
    let off = head; pngs.forEach((b, i) => { hv.setUint32(24 + i * 4, off, true); off += b.length; }); hv.setUint32(24 + n * 4, off, true);
    const ok = save ? (await save(`${base}.pak`, new Blob([hv.buffer, ...pngs]))) && (await save(`${base}.txt`, txt)) : true;
    renderer.setPixelRatio(keep);
    return { ok, anims: manifest.length, frames: manifest.reduce((s, [, f]) => s + f.length, 0), unique: uniq.length, mb: +(off / 1e6).toFixed(1), clipped };
  }
  const bmp = new Uint8Array(54 + AW * AH * 4), dv = new DataView(bmp.buffer);
  bmp[0] = 66; bmp[1] = 77; dv.setUint32(2, bmp.length, true); dv.setUint32(10, 54, true); dv.setUint32(14, 40, true);
  dv.setInt32(18, AW, true); dv.setInt32(22, AH, true); dv.setUint16(26, 1, true); dv.setUint16(28, 32, true); dv.setUint32(34, AW * AH * 4, true);
  dv.setInt32(38, 2835, true); dv.setInt32(42, 2835, true);
  uniq.forEach((img, k) => { const cx = (k % cols) * FW, cy = Math.floor(k / cols) * FH, d = img.data;
    for (let y = 0; y < FH; y++) { let o = 54 + ((AH - 1 - (cy + y)) * AW + cx) * 4, s = y * FW * 4;
      for (let x = 0; x < FW; x++, o += 4, s += 4) { bmp[o] = d[s + 2]; bmp[o + 1] = d[s + 1]; bmp[o + 2] = d[s]; bmp[o + 3] = d[s + 3]; } } });
  const ok = save ? (await save(`${base}.bmp`, new Blob([bmp]))) && (await save(`${base}.txt`, txt)) : true;
  renderer.setPixelRatio(keep);
  return { ok, anims: manifest.length, frames: manifest.reduce((s, [, f]) => s + f.length, 0), unique: uniq.length, atlas: [AW, AH], mb: +(bmp.length / 1e6).toFixed(1), clipped };
}
