// Mistereo's real look in three.js (WebGL2), for the web player: pressed hardboard, the printed net on card, clear acetate
// with grease-pencil ink, a brass tack, as in her Cycles renders (../stereonet/blender/render_frames.py). The rig, the
// meshes and the animations are ../stereonet/sn.js; this file swaps their preview materials for these, and makes the lights.
// Her studio: Blender's studio HDRI (CC0, Greg Zaal / Poly Haven) turned 180 degrees with her key and rim area lights painted
// in (env/stereonet-studio.hdr, from ../stereonet/live/bake.py --web), prefiltered by three.js; the strip light the acetate
// mirrors into the camera is a RectAreaLight where Blender has it. LOOK is fitted by look.html?char=stereonet&tune=N.
import * as THREE from 'three';
import { RGBELoader } from 'three/addons/loaders/RGBELoader.js';
import { RectAreaLightUniformsLib } from 'three/addons/lights/RectAreaLightUniformsLib.js';

export const LOOK = { exposure: 0.824, env: 1.011, key: 1.992, shadow: 0.55, contrast: 1.058, sat: 0.633, boardalb: 0.976, netalb: 0.6, acetate: 1, strip: 128.746 };   // fitted by look.html?char=stereonet&tune=8 (error 0.29)
export const LIMITS = { exposure: [0.3, 4], env: [0.2, 4], key: [0, 8], shadow: [0, 1], contrast: [0.6, 2], sat: [0.5, 2.5], boardalb: [0.3, 3], netalb: [0.6, 1.6],
  acetate: [0, 3], strip: [0, 200] };

const NOISE = /* glsl */`
varying vec3 vObj;
uniform float boardAlb;
float hash3(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float vnoise(vec3 x) { vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
  return mix(mix(mix(hash3(i), hash3(i + vec3(1,0,0)), f.x), mix(hash3(i + vec3(0,1,0)), hash3(i + vec3(1,1,0)), f.x), f.y),
             mix(mix(hash3(i + vec3(0,0,1)), hash3(i + vec3(1,0,1)), f.x), mix(hash3(i + vec3(0,1,1)), hash3(i + vec3(1,1,1)), f.x), f.y), f.z); }
float fbm(vec3 x) { return vnoise(x) * 0.5 + vnoise(x * 2.03) * 0.25 + vnoise(x * 4.1) * 0.15 + vnoise(x * 8.3) * 0.1; }
`;
// the hardboard (snlive.c's): an even warm brown, a gentle fibre mottle, faint flecks, a soft sheen
function hardboard(m) {
  m.customProgramCacheKey = () => 'sn-hardboard';
  m.onBeforeCompile = sh => {
    sh.uniforms.boardAlb = m.userData.alb ??= { value: 1 };
    sh.vertexShader = 'varying vec3 vObj;\n' + sh.vertexShader.replace('#include <begin_vertex>', '#include <begin_vertex>\nvObj = position;');
    sh.fragmentShader = sh.fragmentShader.replace('#include <common>', '#include <common>\n' + NOISE)
      .replace('#include <color_fragment>', `#include <color_fragment>
        { float n = fbm(vObj * 0.35);
          vec3 base = mix(vec3(0.027, 0.0135, 0.0062), vec3(0.045, 0.0235, 0.0108), smoothstep(0.2, 0.8, n));
          base *= mix(1.0, 0.8, smoothstep(0.64, 0.76, vnoise(vObj * 9.0)));
          diffuseColor.rgb = base * boardAlb; }`)
      .replace('#include <roughnessmap_fragment>', `#include <roughnessmap_fragment>
        roughnessFactor = mix(0.32, 0.44, fbm(vObj * 0.35));`);
  };
  return m;
}

export async function stereonetStage(look = { ...LOOK }) {
  const S = await import('../stereonet/sn.js');
  RectAreaLightUniformsLib.init();
  const scene = new THREE.Scene();
  scene.add(S.world);
  const M = S.mats;
  // swap the preview materials' properties for the real ones (same objects: the meshes keep them)
  Object.assign(M.board, { color: new THREE.Color(1, 1, 1), map: null, roughness: 0.4, metalness: 0 }); M.board.specularIntensity = 0.45;
  if (!(M.board instanceof THREE.MeshPhysicalMaterial)) { /* MeshStandard: fine, no specularIntensity */ }
  hardboard(M.board); M.board.needsUpdate = true;
  Object.assign(M.edge, { map: null, color: new THREE.Color().setRGB(0.075, 0.042, 0.02, THREE.LinearSRGBColorSpace), roughness: 0.9 }); M.edge.needsUpdate = true;
  Object.assign(M.net, { roughness: 0.72 });
  Object.assign(M.card, { color: new THREE.Color().setRGB(0.82, 0.8, 0.74, THREE.LinearSRGBColorSpace), roughness: 0.8 });
  Object.assign(M.brass, { color: new THREE.Color().setRGB(0.78, 0.53, 0.2, THREE.LinearSRGBColorSpace), metalness: 1, roughness: 0.25 });
  // clear acetate: thin glass, a touch smudged
  const acetate = new THREE.MeshPhysicalMaterial({ color: '#ffffff', transmission: 1, thickness: 0.3, ior: 1.49, roughness: 0, metalness: 0,   // roughness 0: three.js blurs what's seen through by it
    transparent: true, depthWrite: false, specularIntensity: 1 });
  // waxy grease pencil: the ink texture, lit
  const ink = new THREE.MeshStandardMaterial({ map: M.ink.map, transparent: true, depthWrite: false, roughness: 0.38, metalness: 0 });
  S.world.traverse(o => { if (!o.isMesh) return;
    if (o.material === M.acetate) o.material = acetate;
    else if (o.material === M.ink) o.material = ink;
    o.castShadow = o.material !== acetate && o.material !== ink; o.receiveShadow = true; });
  // her studio
  const hdr = await new RGBELoader().loadAsync(new URL('./env/stereonet-studio.hdr', import.meta.url).href);
  hdr.mapping = THREE.EquirectangularReflectionMapping;
  scene.environment = hdr;
  const T = new THREE.Vector3(0, 55, -5);
  const key = new THREE.DirectionalLight('#fff3e2', look.key);   // Blender's key, page direction (-0.22, 0.3, 0.18)
  key.position.copy(T).add(new THREE.Vector3(-0.22, 0.3, 0.18).normalize().multiplyScalar(300)); key.target.position.copy(T);
  key.castShadow = true; Object.assign(key.shadow.camera, { left: -150, right: 150, top: 150, bottom: -150, near: 1, far: 700 });
  key.shadow.mapSize.set(2048, 2048); key.shadow.radius = 6; key.shadow.blurSamples = 16; key.shadow.bias = -0.0005;
  scene.add(key, key.target);
  const desk = new THREE.Mesh(new THREE.PlaneGeometry(900, 900), new THREE.ShadowMaterial({ opacity: look.shadow })); desk.rotation.x = -Math.PI / 2; desk.receiveShadow = true; scene.add(desk);
  // the strip light (blender/render_frames.strip_light, from her rest pose and angle B), seen in the acetate
  const strip = new THREE.RectAreaLight('#ffffff', look.strip, 360, 14.4);
  { const le = 0.2, B = 120, c = new THREE.Vector3(0, B / 2 * Math.cos(le), -B / 2 * Math.sin(le)), n = new THREE.Vector3(0, Math.sin(le), Math.cos(le));
    const up = new THREE.Vector3(0, Math.cos(le), -Math.sin(le)), right = new THREE.Vector3(1, 0, 0), v = S.CAM.pos.clone().sub(c).normalize();
    const r = n.clone().multiplyScalar(2 * v.dot(n)).sub(v), loc = c.clone().addScaledVector(r, 420).addScaledVector(up, 72).addScaledVector(right, -48);
    strip.position.copy(loc); strip.lookAt(c); strip.rotateZ(0.6); }
  scene.add(strip);
  const camera = new THREE.PerspectiveCamera(S.CAM.fov, S.CAM.FW / S.CAM.FH, 1, 3000);
  camera.position.copy(S.CAM.pos); camera.lookAt(S.CAM.target);
  const setLook = l => {
    Object.assign(look, l);
    scene.environmentIntensity = look.env; key.intensity = look.key; desk.material.opacity = look.shadow; strip.intensity = look.strip;
    if (M.board.userData.alb) M.board.userData.alb.value = look.boardalb; else M.board.userData.alb = { value: look.boardalb };
    M.net.color.setScalar(look.netalb); acetate.envMapIntensity = look.acetate; acetate.specularIntensity = Math.min(1, look.acetate);
  };
  setLook(look);
  const draw = p => S.draw(p);
  const stateAt = (a, t, p) => S.stateAt(a, t, p);
  const rest = () => draw(stateAt(S.ANIMS.RestPose, 0));
  // which material each pixel shows (for look.html)
  const PART = new Map([[M.board, 1], [M.net, 2], [M.brass, 3]]), NAMES = { 1: 'board', 2: 'net', 3: 'brass' };
  function masks(renderer, W, H) {
    const flat = new Map(), keep = [];
    S.world.traverse(o => { if (!o.isMesh && !o.isSprite) return; keep.push([o, o.material]);
      const mm = Array.isArray(o.material) ? o.material[0] : o.material, id = PART.get(mm) || 0;
      if (!flat.has(id)) flat.set(id, new THREE.MeshBasicMaterial({ color: new THREE.Color(id / 255, 0, 0) }));
      o.material = (o.material === acetate || o.material === ink) ? new THREE.MeshBasicMaterial({ visible: false }) : flat.get(id); });
    const env = scene.environment; scene.environment = null; desk.visible = false;
    const rt = new THREE.WebGLRenderTarget(W, H); renderer.setRenderTarget(rt); renderer.setClearColor(0x000000, 0); renderer.clear();
    renderer.render(scene, camera); const px = new Uint8Array(W * H * 4); renderer.readRenderTargetPixels(rt, 0, 0, W, H, px);
    renderer.setRenderTarget(null); rt.dispose(); scene.environment = env; desk.visible = true; keep.forEach(([o, m]) => o.material = m);
    const out = {};
    for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) { const i = ((H - 1 - y) * W + x) * 4, name = NAMES[px[i]]; if (name && px[i + 3] === 255) (out[name] ??= []).push(y * W + x); }
    return out;
  }
  return { scene, camera, world: S.world, draw, stateAt, setLook, look, rest, masks, size: [S.CAM.FW, S.CAM.FH], S, strip, key, desk };
}

export function configureRenderer(renderer) {   // the tone curve is grade.js's pass (AgX + the look)
  renderer.toneMapping = THREE.NoToneMapping;
  renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
  renderer.shadowMap.enabled = true; renderer.shadowMap.type = THREE.VSMShadowMap;
  renderer.setClearColor(0x000000, 0);
}
