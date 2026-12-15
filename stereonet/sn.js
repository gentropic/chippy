// Mistereo (she): a pocket field stereonet. The model, the poses and the animations, shared by her authoring page
// (index.html: preview, sheets, export) and the web player (../web/). Page units: 12 = 1 cm; x right, y up, z toward the viewer.
// No face: she acts by moving. The board leans, rolls, hops and turns; her net turns under a fixed acetate screen
// (variant B, Arthur's pick), so "pointing" is turning the net's N toward something; her marks are grease pencil on
// the acetate and draw themselves (ink* parameters), and EmptyTrash wipes them.
import * as THREE from 'three';
import { P, clamp, lerp, V3, hash, rng, canvasTex, compileAnims, sampleAnim } from '../agentkit/agentkit.js';
import { drawNet, greatCircle, pole, pencil, dot, smallCircle, planesThrough, ellipsoidAxes, drawRose, lineVec, project } from './net.js';

// ---------------- sizes ----------------
export const BOARD = 120, THICK = 3.6, NETR = 48, SHEET = 110, SCREEN = 108, CLIP = 18;

// ---------------- the pose parameters ----------------
// lean: back from vertical (rad); roll: about the bottom edge's centre, sideways; yaw: turning; tx/ty/tz: position;
// sq: squash (+) / stretch (-); gs: overall scale (Show/Hide); net: the net's turn (rad, + = counterclockwise);
// ink*: how much of each plot is drawn (0..1); axRot: the ellipsoid axes' turn (deg); wipe: the acetate wiped (0..1);
// zz/zzT: snoozing Zzz.
export const REST = { lean: 0.2, roll: 0, yaw: 0, tx: 0, ty: 0, tz: 0, sq: 0, gs: 1, net: 0,
  inkA: 1, inkB: 0, inkC: 0, inkP: 0, inkK: 0, inkT: 0, inkF: 0, inkR: 0, inkX: 0, axRot: 0, wipe: 0, zz: 0, zzT: 0 };

// ---------------- what she plots ----------------
export const PLOT = {
  A: [40, 50], B: [130, 30], C: [260, 65],                       // three planes (dip direction, dip)
  cluster: { trend: 140, plunge: 62, n: 26, spread: 14 },        // poles for Searching, contoured by cones
  fold: [210, 25],                                               // GetTechy: the beta diagram's fold axis
  rose: [2, 3, 5, 9, 14, 11, 6, 3, 2, 1, 2, 4, 7, 5, 3, 2, 1, 1], // GetArtsy: strike counts per 10 degrees
};
const CLUSTER = (() => { const r = rng(29), { trend, plunge, n, spread } = PLOT.cluster, out = [];
  for (let i = 0; i < n; i++) { const g = () => (r() + r() + r() - 1.5) * spread * 0.9; out.push(project(lineVec(trend + g() / Math.cos(plunge * P / 180), plunge + g()))); }
  return out; })();

// ---------------- textures ----------------
const TEX = 1024;
const boardTex = canvasTex(TEX, TEX, (x, w, h) => {
  const r = rng(7); x.fillStyle = '#4f321d'; x.fillRect(0, 0, w, h);
  for (let i = 0; i < 2600; i++) { const px = r() * w, py = r() * h, s = 6 + r() * 40; x.fillStyle = `rgba(${r() < 0.5 ? '38,22,10' : '112,76,46'},${0.05 + r() * 0.08})`;
    x.beginPath(); x.ellipse(px, py, s, s * (0.3 + r() * 0.7), r() * P, 0, 2 * P); x.fill(); }
  for (let i = 0; i < 9000; i++) { x.fillStyle = `rgba(35,22,12,${0.15 + r() * 0.35})`; x.fillRect(r() * w, r() * h, 1 + r() * 2, 1 + r() * 1.5); }
});
boardTex.colorSpace = THREE.SRGBColorSpace;
const edgeTex = canvasTex(256, 64, (x, w, h) => { const r = rng(3); x.fillStyle = '#3e2615'; x.fillRect(0, 0, w, h);
  for (let i = 0; i < 1500; i++) { x.fillStyle = `rgba(${r() < 0.5 ? '40,24,12' : '120,84,52'},${0.2 + r() * 0.3})`; x.fillRect(r() * w, r() * h, 1 + r() * 3, 1); } });
edgeTex.colorSpace = THREE.SRGBColorSpace;
const discTex = canvasTex(2048, 2048, (x, w) => drawNet(x, w, { paper: '#f6f3ea', margin: 0.02, minor: 'rgba(58,57,70,0.26)' }));   // light 2-degree lines: at sprite size they're a tint, the 10s carry it
discTex.colorSpace = THREE.SRGBColorSpace; discTex.anisotropy = 8;

// the acetate's ink: redrawn when the ink parameters change (the key is the rounded state)
const INKS = 1536, inkMargin = 1 - NETR / (SCREEN / 2);
const inkTex = canvasTex(INKS, INKS, () => {}); inkTex.colorSpace = THREE.SRGBColorSpace;
export const inkKey = p => ['inkA', 'inkB', 'inkC', 'inkP', 'inkK', 'inkT', 'inkF', 'inkR', 'inkX', 'axRot', 'wipe'].map(k => Math.round(p[k] * 100)).join(',');
export function drawInk(x, w, p) {
  const m = inkMargin, c = w / 2, R = c * (1 - m);
  x.clearRect(0, 0, w, w);
  // the index: a red line and N, fixed on the screen
  x.strokeStyle = 'rgba(200,40,40,0.95)'; x.lineWidth = w * 0.004; x.lineCap = 'round';
  x.beginPath(); x.moveTo(c, c - R * 1.1); x.lineTo(c, c - R * 0.93); x.stroke();
  x.fillStyle = 'rgba(200,40,40,0.95)'; x.font = `700 ${w * 0.05}px Georgia, serif`; x.textAlign = 'center'; x.fillText('N', c, c - R * 1.13);
  const gp = (dd, dp, k, seed, color) => { if (k <= 0.001) return; x.save(); pencil(x, w, greatCircle(dd, dp), { margin: m, seed, width: 0.0045, alpha: 0.9, upTo: k });
    if (color) { x.globalCompositeOperation = 'source-atop'; } x.restore(); };
  gp(...PLOT.A, p.inkA, 3); gp(...PLOT.B, p.inkB, 4); gp(...PLOT.C, p.inkC, 5);
  // Searching: poles pop in one by one, then contour cones about their mean
  const np = Math.round(CLUSTER.length * clamp(p.inkP, 0, 1));
  for (let i = 0; i < np; i++) dot(x, w, CLUSTER[i], { margin: m, r: 0.008 });
  if (p.inkK > 0) [7, 14, 21].forEach((h, i) => { const k = clamp(p.inkK * 3 - i, 0, 1);
    if (k > 0) pencil(x, w, smallCircle(PLOT.cluster.trend, PLOT.cluster.plunge, h), { margin: m, seed: 20 + i, width: 0.003, alpha: 0.75, upTo: k }); });
  // GetTechy: the beta diagram (planes through the fold axis), then the axis in red
  if (p.inkT > 0) planesThrough(...PLOT.fold, 4).forEach(([dd, dp], i) => { const k = clamp(p.inkT * 4 - i, 0, 1);
    if (k > 0) pencil(x, w, greatCircle(dd, dp), { margin: m, seed: 30 + i, width: 0.0035, alpha: 0.85, upTo: k }); });
  if (p.inkF > 0) { const f = project(lineVec(...PLOT.fold));
    dot(x, w, f, { margin: m, r: 0.016 * clamp(p.inkF, 0, 1.3), color: 'rgba(205,40,40,0.95)' }); }
  // GetArtsy: a rose diagram of strikes, growing
  if (p.inkR > 0) drawRose(x, w, PLOT.rose, { k: clamp(p.inkR, 0, 1), margin: m });
  // GetWizardy: an ellipsoid's three axes, red, green, blue, with their principal planes faint
  if (p.inkX > 0) { const ax = ellipsoidAxes(p.axRot), cols = ['205,40,40', '40,150,60', '40,90,210'], k = clamp(p.inkX, 0, 1);
    ax.forEach(([t, q], i) => { x.save(); const pts = greatCircle((t + 180) % 360, 90 - q);
      x.globalAlpha = 0.45 * k; pencil(x, w, pts, { margin: m, seed: 40 + i, width: 0.003, alpha: 1 }); x.restore();
      dot(x, w, project(lineVec(t, q)), { margin: m, r: 0.017 * k, color: `rgba(${cols[i]},0.95)` }); });
    // recolour the planes: draw them again in colour over the graphite
    ax.forEach(([t, q], i) => { x.save(); x.globalAlpha = 0.55 * k; const s = x.strokeStyle;
      x.strokeStyle = `rgba(${cols[i]},1)`; const pts = greatCircle((t + 180) % 360, 90 - q), Rr = R;
      x.lineWidth = w * 0.0028; x.beginPath(); pts.forEach(([u, v], j) => { const px = c + u * Rr, py = c - v * Rr; j ? x.lineTo(px, py) : x.moveTo(px, py); }); x.stroke(); x.strokeStyle = s; x.restore(); }); }
  // EmptyTrash: a cloth wipes left to right, taking the ink with it (the index stays)
  if (p.wipe > 0) { const wx = w * clamp(p.wipe, 0, 1);
    x.save(); x.globalCompositeOperation = 'destination-out'; const g = x.createLinearGradient(wx - w * 0.06, 0, wx, 0);
    g.addColorStop(0, 'rgba(0,0,0,1)'); g.addColorStop(1, 'rgba(0,0,0,0)'); x.fillStyle = 'rgba(0,0,0,1)'; x.fillRect(0, c - R * 0.92, Math.max(0, wx - w * 0.06), w);
    x.fillStyle = g; x.fillRect(wx - w * 0.06, c - R * 0.92, w * 0.06, w); x.restore(); }
}

// ---------------- the model ----------------
export const world = new THREE.Group();          // what Show/Hide scales; the page adds it to its scene
const root = new THREE.Group(); world.add(root);  // stands on her bottom edge
const board = new THREE.Group(); root.add(board); // the board's centre; z toward the viewer
function clipped(w, h, c) { const s = new THREE.Shape(), x = w / 2, y = h / 2;
  s.moveTo(-x + c, -y); s.lineTo(x - c, -y); s.lineTo(x, -y + c); s.lineTo(x, y - c); s.lineTo(x - c, y); s.lineTo(-x + c, y); s.lineTo(-x, y - c); s.lineTo(-x, -y + c); s.closePath(); return s; }
export const mats = {
  board: new THREE.MeshStandardMaterial({ map: boardTex, roughness: 0.62, name: 'board' }),
  edge: new THREE.MeshStandardMaterial({ map: edgeTex, roughness: 0.9, name: 'edge' }),
  card: new THREE.MeshStandardMaterial({ color: '#e9e4d6', roughness: 0.8, name: 'card' }),
  net: new THREE.MeshStandardMaterial({ map: discTex, roughness: 0.85, name: 'net' }),
  acetate: new THREE.MeshPhysicalMaterial({ color: '#ffffff', transparent: true, opacity: 0.12, roughness: 0.05, clearcoat: 1, clearcoatRoughness: 0.03,
    envMapIntensity: 1.6, depthWrite: false, name: 'acetate' }),
  ink: new THREE.MeshBasicMaterial({ map: inkTex, transparent: true, depthWrite: false, name: 'ink' }),
  brass: new THREE.MeshStandardMaterial({ color: '#c99a3a', metalness: 1, roughness: 0.28, name: 'brass' }),
};
{ const g = new THREE.ExtrudeGeometry(clipped(BOARD, BOARD, CLIP), { depth: THICK - 0.8, bevelEnabled: true, bevelThickness: 0.4, bevelSize: 0.4, bevelSegments: 2 });
  g.translate(0, 0, -(THICK - 0.8) / 2);
  boardTex.wrapS = boardTex.wrapT = THREE.RepeatWrapping; boardTex.repeat.set(1 / BOARD, 1 / BOARD); boardTex.offset.set(0.5, 0.5);
  edgeTex.wrapS = edgeTex.wrapT = THREE.RepeatWrapping; edgeTex.repeat.set(1 / 40, 1 / 3);
  const m = new THREE.Mesh(g, [mats.board, mats.edge]); m.name = 'board'; board.add(m); }
const discG = new THREE.Group(); discG.position.z = THICK / 2 + 0.3; board.add(discG);
{ const card = new THREE.Mesh(new THREE.CylinderGeometry(NETR * 1.04, NETR * 1.04, 0.5, 96).rotateX(P / 2), mats.card); card.name = 'card';
  const face = new THREE.Mesh(new THREE.CircleGeometry(NETR * 1.04, 96), mats.net); face.position.z = 0.26; face.name = 'net';
  discG.add(card, face); }
const screen = new THREE.Mesh(new THREE.ShapeGeometry(clipped(SCREEN, SCREEN, CLIP * SCREEN / BOARD)), mats.acetate);
screen.position.z = THICK / 2 + 1.0; screen.name = 'acetate'; board.add(screen);
const ink = new THREE.Mesh(new THREE.PlaneGeometry(SCREEN, SCREEN), mats.ink); ink.position.z = THICK / 2 + 1.05; ink.name = 'ink'; board.add(ink);
const tack = new THREE.Group(); tack.position.z = THICK / 2 + 1.1; board.add(tack);
{ const head = new THREE.Mesh(new THREE.CylinderGeometry(5.6, 6.0, 1.1, 48).rotateX(P / 2), mats.brass); head.position.z = 0.6;
  const dome = new THREE.Mesh(new THREE.SphereGeometry(5.6, 32, 8, 0, 2 * P, 0, 0.35).rotateX(P / 2), mats.brass); dome.position.z = -3.8;
  head.name = dome.name = 'tack'; tack.add(head, dome); }
world.traverse(o => { if (o.isMesh) { o.castShadow = true; o.receiveShadow = true; } });
ink.castShadow = false; screen.castShadow = false;

// Zzz (IdleSnooze): three sprites rising from her top edge
const zTex = canvasTex(64, 64, x => { x.fillStyle = '#3a3f55'; x.font = 'bold 54px sans-serif'; x.textAlign = 'center'; x.fillText('Z', 32, 52); });
const zs = [0, 1, 2].map(() => { const s = new THREE.Sprite(new THREE.SpriteMaterial({ map: zTex, transparent: true, depthWrite: false })); s.visible = false; world.add(s); return s; });

// ---------------- posing ----------------
let inkDrawn = null;
export const redrawInk = () => { inkDrawn = null; };   // after someone else drew on the acetate (the web tool)
export const inkMesh = () => ink;
export function setPose(p) {
  world.visible = p.gs > 0.01; world.scale.setScalar(Math.max(0.001, p.gs));
  // she stands on her bottom edge, leaning back; roll pivots on that edge's centre, so a roll lifts one bottom corner
  root.position.set(p.tx, p.ty, p.tz); root.rotation.set(0, p.yaw, p.roll, 'YZX');
  const s = 1 + p.sq * 0.12;
  board.position.set(0, BOARD / 2 * Math.cos(p.lean) / s, -BOARD / 2 * Math.sin(p.lean)); board.rotation.set(-p.lean, 0, 0);
  board.scale.set(s, 1 / s, 1);
  discG.rotation.z = p.net;
  const k = inkKey(p);
  if (k !== inkDrawn) { inkDrawn = k; drawInk(inkTex.userData.x, INKS, p); inkTex.needsUpdate = true; }
  zs.forEach((z, i) => { const ph = ((p.zzT / 3 + i / 3) % 1 + 1) % 1; z.visible = p.zz > 0.01;
    z.position.set(30 + 14 * ph, BOARD * 0.9 + 30 * ph, 0); z.scale.setScalar(8 + 9 * ph); z.material.opacity = p.zz * Math.sin(ph * P); });
}
export const stateAt = (a, t, p = sampleAnim(a, t, REST)) => p;
export const draw = setPose;

// ---------------- animations: keys [ms, {params}, easing]; events [ms, name]; loop {at, to, p}; exit ms ----------------
const R0 = { lean: 0.2, roll: 0, yaw: 0, tx: 0, ty: 0, tz: 0, sq: 0, net: 0 };
const hop = (t, h = 14) => [[t, { sq: 0.25 }, 'o'], [t + 130, { sq: -0.2, ty: h }, 'o'], [t + 300, { sq: 0.15, ty: 0 }, 'i'], [t + 420, { sq: 0 }, 'o']];
const point = (net, lean, roll, yaw) => ({ keys: [[450, { net, lean, roll, yaw }, 'b'], [1400, { net, lean, roll, yaw }, 'l'], [2000, R0, 'io']], exit: 1400 });
const look = (net, lean, yaw) => ({ keys: [[350, { net: net * 0.35, lean, yaw }, 'o'], [1300, { net: net * 0.35, lean, yaw }, 'l'], [1700, R0, 'io']], exit: 1300 });
const rock = (t0, t1, amp = 0.07, per = 700) => { const k = []; for (let t = t0, i = 0; t <= t1; t += per / 2, i++) k.push([t, { roll: i % 2 ? amp : -amp }, 'io']); return k; };
const spin = (t0, turns, dur) => [[t0, {}, 'l'], [t0 + dur, { net: turns * 2 * P }, 'io']];

export const ANIMS = {
  RestPose: { keys: [[0, {}, 'l']] },
  // up from lying on her back: she swings to standing and settles with a bounce
  Show: { keys: [[0, { gs: 0, lean: 1.5, inkA: 0 }, 'l'], [200, { gs: 1 }, 'o'], [750, { lean: 0.2 }, 'b'], [900, { sq: 0.12 }, 'o'], [1050, { sq: 0 }, 'io'],
    [1700, { inkA: 1 }, 'l'], [1800, {}, 'l']], events: [[0, 'pop'], [700, 'tap'], [1050, 'squeak']] },
  Hide: { keys: [[150, { sq: 0.12 }, 'o'], [600, { lean: 1.5, sq: 0 }, 'i'], [850, { gs: 0 }, 'i']], events: [[550, 'tap'], [650, 'whoosh']] },
  Greeting: { keys: [...hop(200), ...rock(800, 1800, 0.12, 500), [2400, R0, 'io']], events: [[300, 'boing']] },
  GoodBye: { keys: [...rock(200, 1100, 0.12, 450), [1700, { yaw: 2 * P, ty: 4 }, 'io'], [2100, { ty: 0 }, 'i'], [2500, { lean: 0.9 }, 'io'], [3100, { lean: 0.2 }, 'io']],
    events: [[1100, 'whoosh']] },
  Wave: { keys: [...rock(200, 1800, 0.14, 500), [2300, R0, 'io']], events: [[200, 'swish']] },
  // a bow and a hop: Look here!
  GetAttention: { keys: [[250, { lean: -0.12 }, 'o'], [500, { lean: 0.2 }, 'io'], ...hop(600, 18), ...hop(1100, 18), [1700, { net: 0.25 }, 'o'], [2000, { net: -0.25 }, 'io'], [2300, R0, 'io']],
    exit: 1700, events: [[700, 'boing'], [1200, 'boing']] },
  Alert: { keys: [[120, { sq: -0.3, ty: 10, lean: 0.05 }, 'o'], [400, { sq: 0.1, ty: 0 }, 'i'], [600, { sq: 0 }, 'io'], [1100, { lean: 0.05 }, 'l'], [1500, R0, 'io']], events: [[0, 'tap']] },
  // explaining: she leans in and inks the second plane as she talks
  Explain: { keys: [[300, { lean: 0.05, roll: 0.05 }, 'o'], [400, { inkB: 0 }, 'l'], [1500, { inkB: 1 }, 'l'], [1800, { roll: -0.04 }, 'io'], [2300, { ...R0 }, 'io'], [2400, { inkB: 1 }, 'l']],
    events: [[400, 'squeak']] },
  Congratulate: { keys: [...hop(150, 20), [400, {}, 'l'], [1300, { net: 2 * P, yaw: 2 * P, ty: 0 }, 'io'], ...hop(1400, 12), [2200, R0, 'l']],
    events: [[250, 'boing'], [500, 'chime'], [1500, 'boing']] },
  // thinking: the net turns slowly one way, pauses, turns back; she leans back a little
  Thinking: { keys: [[400, { lean: 0.32 }, 'io'], [1300, { net: 0.9 }, 'io'], [1700, { net: 0.9 }, 'l'], [2700, { net: -0.5 }, 'io'], [3100, { net: -0.5 }, 'l'],
    [3900, { net: 0.3 }, 'io'], [4400, R0, 'io']], loop: { at: 3900, to: 900, p: 0.6 }, exit: 3900, events: [[500, 'tick'], [1800, 'tick']] },
  Processing: { keys: [[300, { lean: 0.28 }, 'o'], ...spin(300, 1, 1400), [1800, { net: 4 * P }, 'io'], [2200, { ...R0, net: 4 * P }, 'io'], [2201, { net: 0 }, 'l']],
    loop: { at: 1800, to: 300, p: 0.7 }, exit: 1800, events: [[300, 'whir']] },
  // searching: the net hunts left and right as poles pop in; then the contours
  Searching: { keys: [[300, { lean: 0.08, tz: 6 }, 'o'], [500, { inkP: 0 }, 'l'], [2600, { inkP: 1 }, 'l'], [900, { net: 0.6 }, 'io'], [1600, { net: -0.6 }, 'io'], [2300, { net: 0.3 }, 'io'],
    [2700, { inkK: 0 }, 'l'], [3500, { inkK: 1 }, 'l'], [3900, { ...R0, net: 0 }, 'io'], [4600, { inkP: 1, inkK: 1 }, 'l'], [4700, { inkP: 0, inkK: 0 }, 'l']],
    exit: 3500, events: [[500, 'tick'], [1000, 'tick'], [1500, 'tick'], [2000, 'tick'], [2700, 'squeak'], [3600, 'chime']] },
  CheckingSomething: { keys: [[350, { lean: -0.05, tz: 10, roll: 0.05 }, 'o'], [1000, { net: 0.35 }, 'io'], [1700, { net: -0.35 }, 'io'], [2300, { net: 0.15 }, 'io'],
    [2600, { roll: -0.05 }, 'io'], [3200, R0, 'io']], exit: 2600, loop: { at: 2300, to: 700, p: 0.5 } },
  // writing: the three planes ink themselves, one after another
  Writing: { keys: [[300, { lean: 0.12 }, 'o'], [350, { inkB: 0, inkC: 0 }, 'l'], [1300, { inkB: 1 }, 'l'], [2300, { inkC: 1 }, 'l'], ...rock(400, 2300, 0.03, 350),
    [2800, { ...R0 }, 'io'], [3400, { inkB: 1, inkC: 1 }, 'l'], [3500, { inkB: 0, inkC: 0 }, 'l']], exit: 2300, events: [[350, 'squeak'], [1350, 'squeak']] },
  // save: a firm stamp
  Save: { keys: [[300, { ty: 16, sq: -0.15, lean: 0.1 }, 'o'], [450, { ty: 0, sq: 0.3 }, 'i'], [700, { sq: 0 }, 'e'], [1100, R0, 'io']], events: [[450, 'tap']] },
  // print: she leans forward and back like a press, and the plot appears in one go
  Print: { keys: [[350, { lean: -0.2 }, 'io'], [700, { lean: 0.35 }, 'io'], [710, { inkB: 1, inkC: 1 }, 'l'], [1050, { lean: -0.2 }, 'io'], [1400, { lean: 0.2 }, 'io'],
    [2200, { inkB: 1, inkC: 1 }, 'l'], [2300, { inkB: 0, inkC: 0 }, 'l']], events: [[700, 'click'], [1400, 'click']] },
  // send mail: a spin and a slide off to the right, then back
  SendMail: { keys: [[300, { sq: 0.1 }, 'o'], [900, { tx: 160, yaw: -0.6, roll: -0.15, sq: 0 }, 'i'], [1000, { tx: -160, yaw: 0.6, roll: 0.15 }, 'l'], [1700, { ...R0 }, 'o']],
    events: [[400, 'whoosh']] },
  // empty trash: the ink is wiped off, then she puts her signature plane back
  EmptyTrash: { keys: [[0, { inkB: 1, inkC: 1, inkP: 1 }, 'l'], [300, { roll: -0.06 }, 'o'], [400, { wipe: 0 }, 'l'], [1600, { wipe: 1.1 }, 'io'], ...rock(500, 1500, 0.06, 300),
    [1601, { inkB: 0, inkC: 0, inkP: 0, inkA: 0, wipe: 0 }, 'l'], [1900, R0, 'io'], [2700, { inkA: 1 }, 'l']], events: [[400, 'swish'], [1000, 'swish'], [1900, 'squeak']] },
  // GetArtsy: a rose diagram blooms on the acetate while she sways
  GetArtsy: { keys: [[400, { inkR: 0, inkA: 0 }, 'l'], [2000, { inkR: 1 }, 'b'], ...rock(400, 2600, 0.08, 800), [2400, { net: 0.5 }, 'io'], [3400, { ...R0 }, 'io'],
    [4200, { inkR: 1, inkA: 0 }, 'l'], [4600, { inkR: 0, inkA: 1 }, 'io']], exit: 3400, events: [[500, 'squeak'], [2000, 'chime']] },
  // GetTechy: the beta diagram, planes through a fold axis; the axis pops in red and she hops
  GetTechy: { keys: [[300, { lean: 0.1, inkA: 0 }, 'o'], [350, { inkT: 0 }, 'l'], [2300, { inkT: 1 }, 'l'], [2400, { inkF: 0 }, 'l'], [2700, { inkF: 1.3 }, 'b'], [2900, { inkF: 1 }, 'io'],
    ...hop(2700, 12), [3500, R0, 'io'], [4300, { inkT: 1, inkF: 1, inkA: 0 }, 'l'], [4700, { inkT: 0, inkF: 0, inkA: 1 }, 'io']],
    exit: 3500, events: [[400, 'squeak'], [2700, 'boing'], [2750, 'chime']] },
  // GetWizardy: the anisotropy ellipsoid's axes appear in red, green and blue and wheel about, while she floats and turns
  GetWizardy: { keys: [[300, { inkA: 0, inkX: 0 }, 'l'], [900, { inkX: 1 }, 'o'], [600, { ty: 14, lean: 0.1 }, 'io'], [3300, { axRot: 360, yaw: 2 * P, net: -2 * P }, 'io'],
    ...rock(900, 3000, 0.08, 600), [3800, { ...R0 }, 'io'], [4500, { inkX: 1, axRot: 360 }, 'l'], [4900, { inkX: 0, inkA: 1, axRot: 0 }, 'io']],
    exit: 3800, events: [[300, 'chime'], [900, 'whir'], [3300, 'chime']] },
  Hearing_1: { keys: [[400, { roll: 0.16, lean: 0.12 }, 'io'], [1200, { net: 0.15 }, 'io'], [1700, { net: -0.1 }, 'io'], [2300, { roll: 0.14 }, 'io'], [2800, R0, 'io']],
    loop: { at: 2300, to: 1200, p: 0.6 }, exit: 2300 },
  // gestures: she turns her net so its N points that way, and leans after it
  GestureRight: point(-P / 2, 0.15, -0.14, -0.25), GestureLeft: point(P / 2, 0.15, 0.14, 0.25),
  GestureUp: point(0, 0.42, 0, 0), GestureDown: point(P, -0.1, 0, 0),
  LookRight: look(-P / 2, 0.18, -0.35), LookLeft: look(P / 2, 0.18, 0.35), LookUp: look(0, 0.38, 0), LookDown: look(P, 0.0, 0),
  LookUpRight: look(-P / 4, 0.32, -0.3), LookUpLeft: look(P / 4, 0.32, 0.3), LookDownRight: look(-3 * P / 4, 0.05, -0.3), LookDownLeft: look(3 * P / 4, 0.05, 0.3),
  // idles
  Idle1_1: { keys: [[700, { sq: 0.05 }, 'io'], [1500, { sq: -0.02 }, 'io'], [2200, { sq: 0 }, 'io']] },
  IdleSideToSide: { keys: [...rock(300, 2600, 0.07, 900), [3100, R0, 'io']] },
  IdleEyeBrowRaise: { keys: [...hop(300, 8), [900, R0, 'l']] },
  IdleHeadScratch: { keys: [[300, { net: 0.12 }, 'io'], [500, { net: -0.08 }, 'io'], [700, { net: 0.1 }, 'io'], [900, { net: -0.05 }, 'io'], [1200, { net: 0 }, 'io']], events: [[300, 'tick']] },
  // tapping a corner: up on her right corner, tap tap tap
  IdleFingerTap: { keys: [[300, { roll: 0.1 }, 'io'], [450, { roll: 0.06 }, 'i'], [600, { roll: 0.1 }, 'o'], [750, { roll: 0.06 }, 'i'], [900, { roll: 0.1 }, 'o'], [1050, { roll: 0.06 }, 'i'],
    [1500, R0, 'io']], events: [[450, 'tap'], [750, 'tap'], [1050, 'tap']] },
  // her own idle: a lazy full turn of the net
  IdleSpin: { keys: [[200, {}, 'l'], [2600, { net: 2 * P }, 'io'], [2601, { net: 0 }, 'l']], events: [[300, 'whir']] },
  // snooze: she leans way back and Zzz rise
  IdleSnooze: { keys: [[900, { lean: 0.95, sq: 0.05 }, 'io'], [1200, { zz: 1 }, 'io'], [1200, { zzT: 0 }, 'l'], [7200, { zzT: 6 }, 'l'], [3200, { sq: 0 }, 'io'], [5200, { sq: 0.05 }, 'io'],
    [7200, { sq: 0 }, 'io'], [7600, { zz: 0 }, 'io'], [8300, R0, 'io']], loop: { at: 7200, to: 1200, p: 0.7 }, exit: 7200, events: [[1300, 'snore']] },
};
compileAnims(ANIMS, REST);
export const IDLES = ['Idle1_1', 'IdleSideToSide', 'IdleEyeBrowRaise', 'IdleHeadScratch', 'IdleFingerTap', 'IdleSpin'];

// ---------------- sounds (mksounds.py order) ----------------
export const SOUNDS = ['pop', 'whoosh', 'tap', 'squeak', 'swish', 'chime', 'boing', 'click', 'snore', 'tick', 'whir'];
export const EVSOUND = {};

// ---------------- camera (the export camera): angle B, three-quarter from front-right, a little above (Arthur, 2026-12-15) ----------------
export const CAM = { pos: V3(190, 150, 290), target: V3(0, 66, 0), FW: 180, FH: 180, VIEW: 235 };
CAM.fov = 2 * Math.atan(CAM.VIEW / 2 / CAM.pos.distanceTo(CAM.target)) * 180 / P;

// ---------------- export for Blender: a frame's state, rounded (its JSON names the rendered PNG) ----------------
const r3 = v => Math.round(v * 1000) / 1000, r2 = v => Math.round(v * 100) / 100;
export const inkHash = p => { let h = 2166136261; for (const c of inkKey(p)) { h ^= c.charCodeAt(0); h = Math.imul(h, 16777619); } return (h >>> 0).toString(16).padStart(8, '0'); };
export function frameState(p) {
  const fx = [];
  if (p.zz > 0.01) [0, 1, 2].forEach(i => { const ph = ((p.zzT / 3 + i / 3) % 1 + 1) % 1, a = p.zz * Math.sin(ph * P);
    if (a > 0.02) fx.push({ kind: 'z', c: [r2(30 + 14 * ph), r2(BOARD * 0.9 + 30 * ph), 0], size: r2(8 + 9 * ph), a: r2(a) }); });
  return { gs: r3(p.gs), lean: r3(p.lean), roll: r3(p.roll), yaw: r3(p.yaw), t: [r2(p.tx), r2(p.ty), r2(p.tz)], sq: r3(p.sq), net: r3(p.net), ink: inkHash(p), fx };
}
export const DIMS = { BOARD, THICK, NETR, SHEET, SCREEN, CLIP, discZ: THICK / 2 + 0.3, screenZ: THICK / 2 + 1.0, inkZ: THICK / 2 + 1.05, tackZ: THICK / 2 + 1.1 };
export { discTex, INKS, inkTex };   // the web player draws tool-mode ink into inkTex too
