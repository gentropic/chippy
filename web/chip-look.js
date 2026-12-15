// Chip's real look in three.js (WebGL2), for the web player: forged steel, satin vinyl, enamel eyes and gritty sandstone,
// as in his Cycles renders (../chip/blender/materials.py). The rig, the meshes and the animations are ../chip/chip.js;
// this file swaps their preview materials for these, and makes the lights and the camera.
// Reflections: Blender's studio HDRI with his key and rim area lights painted in (env/studio-lit.hdr, from
// ../chip/live/bake.py --web; studio.exr is CC0, Greg Zaal / Poly Haven), prefiltered by three.js (PMREM, GGX).
// The procedural parts are the Direct3D renderer's (../variogram/live/vglive.c, HLSL_CHIP), in object space so they ride
// along when he moves. LOOK is fitted to his Cycles rest frame by look.html?char=chip&tune=N.
import * as THREE from 'three';
import { RGBELoader } from 'three/addons/loaders/RGBELoader.js';

export const LOOK = { exposure: 0.547, env: 1.27, steelenv: 0.501, envrot: -0.582, key: 1.978, shadow: 0.151, contrast: 0.998, sat: 1.627, roughscale: 0.35, brush: 0.04, brushfreq: 0.8, mottle: 0.093, mottscale: 0.25, rockalb: 0.526, rocksat: 0.586, grain: 0.13, grainfreq: 1.6, grit: 0.4, gritscale: 0.8, pits: 0.15, rockspec: 1, whitealb: 2.575 };   // fitted by look.html?char=chip&tune=10 (error 0.72)
export const LIMITS = { exposure: [0.3, 4], env: [0.2, 4], steelenv: [0.5, 8], envrot: [-3.2, 3.2], key: [0, 8], shadow: [0, 1], contrast: [0.6, 2], sat: [0.5, 2.5],
  rockalb: [0.1, 1.5], rocksat: [0.2, 1.5], mottle: [0, 0.8], grain: [0, 1], rockspec: [0, 1], whitealb: [0.5, 3] };

const NOISE = /* glsl */`
varying vec3 vObj;
uniform vec4 cpA, cpB, cpC;
float hash3(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float vnoise(vec3 x) { vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
  return mix(mix(mix(hash3(i), hash3(i + vec3(1,0,0)), f.x), mix(hash3(i + vec3(0,1,0)), hash3(i + vec3(1,1,0)), f.x), f.y),
             mix(mix(hash3(i + vec3(0,0,1)), hash3(i + vec3(1,0,1)), f.x), mix(hash3(i + vec3(0,1,1)), hash3(i + vec3(1,1,1)), f.x), f.y), f.z); }
float fbm(vec3 x) { return vnoise(x) * 0.5 + vnoise(x * 2.03) * 0.25 + vnoise(x * 4.1) * 0.15 + vnoise(x * 8.3) * 0.1; }
float voronoiF1(vec3 p) { vec3 c = floor(p), f = fract(p); float d = 8.0;
  for (int x = -1; x <= 1; x++) for (int y = -1; y <= 1; y++) for (int z = -1; z <= 1; z++) {
    vec3 o = vec3(x, y, z), r = o + vec3(hash3(c + o), hash3(c + o + 17.3), hash3(c + o + 41.7)) - f; d = min(d, dot(r, r)); }
  return sqrt(d); }
uniform mat3 normalMatrix;
// an object-space height gradient, bent into the view-space normal (what vglive does in world space)
vec3 bend(vec3 n, vec3 g, float k) { vec3 gv = normalMatrix * g; return normalize(n - (gv - n * dot(gv, n)) * k); }
`;

// kind: 'between' (the steel), 'polished' (chrome), 'satin' (the lid), 'rock'
function patch(m, kind, look) {
  m.userData.kind = kind;
  m.customProgramCacheKey = () => 'chip-' + kind;
  m.onBeforeCompile = sh => {
    sh.uniforms.cpA = { value: new THREE.Vector4() }; sh.uniforms.cpB = { value: new THREE.Vector4() }; sh.uniforms.cpC = { value: new THREE.Vector4() };
    m.userData.shader = sh; setUniforms(m, look);
    sh.vertexShader = 'varying vec3 vObj;\n' + sh.vertexShader.replace('#include <begin_vertex>', '#include <begin_vertex>\nvObj = position;');
    let f = sh.fragmentShader.replace('#include <common>', '#include <common>\n' + NOISE);
    if (kind === 'rock') {
      // cpA: mottscale, mottle, rockalb, rocksat; cpB: grain, grainfreq, grit, gritscale; cpC: pits
      f = f.replace('#include <color_fragment>', `#include <color_fragment>
        { vec3 sc = pow(clamp(vColor.rgb, 0.0, 1.0), vec3(2.2));   // Blender reads the strata colours as sRGB
          vec3 q0 = vObj * cpA.x + 3.1, B = vec3(fbm(q0), fbm(q0 + 5.2), fbm(q0 + 9.7));
          vec3 base = sc * (1.0 - cpA.y + cpA.y * B * 2.0) * cpA.z;
          float bl = dot(base, vec3(0.2126, 0.7152, 0.0722)); base = bl + (base - bl) * cpA.w;
          base *= mix(1.0, 0.55 + 0.9 * vnoise(vObj * cpB.y + 7.7), cpB.x);
          diffuseColor.rgb = base; }`)
        .replace('#include <normal_fragment_maps>', `#include <normal_fragment_maps>
        { float e = 0.12; vec3 p = vObj;
          #define RH(q) (fbm((q) * cpB.w) * 0.5 + voronoiF1((q) * 0.6) * cpC.x)
          vec3 g = vec3(RH(p + vec3(e,0,0)) - RH(p - vec3(e,0,0)), RH(p + vec3(0,e,0)) - RH(p - vec3(0,e,0)), RH(p + vec3(0,0,e)) - RH(p - vec3(0,0,e))) / (2.0 * e);
          float nv = clamp(dot(normal, normalize(vViewPosition)), 0.0, 1.0);
          normal = bend(normal, g, cpB.z * clamp(nv * 3.0, 0.0, 1.0)); }`);   // no grit at grazing angles: no sparkles on the outline
    } else {
      const [lo, hi] = { polished: [0.07, 0.17], satin: [0.22, 0.36], between: [0.13, 0.24] }[kind];
      // cpA: roughscale, brush, brushfreq
      f = f.replace('#include <roughnessmap_fragment>', `#include <roughnessmap_fragment>
        roughnessFactor = mix(${lo.toFixed(2)}, ${hi.toFixed(2)}, clamp(fbm(vObj * cpA.x), 0.0, 1.0));   // Blender's roughness noise: the smudges`);
      if (kind !== 'polished') f = f.replace('#include <normal_fragment_maps>', `#include <normal_fragment_maps>
        { float e = 0.05; vec3 p = vObj;
          #define BH(q) fbm(vec3((q).x * 0.12, (q).y * cpA.z, (q).z * cpA.z))
          vec3 g = vec3(BH(p + vec3(e,0,0)) - BH(p - vec3(e,0,0)), BH(p + vec3(0,e,0)) - BH(p - vec3(0,e,0)), BH(p + vec3(0,0,e)) - BH(p - vec3(0,0,e))) / (2.0 * e);
          normal = bend(normal, g, cpA.y); }`);   // brushing streaks along the head
    }
    sh.fragmentShader = f;
  };
  return m;
}
function setUniforms(m, L) {
  const s = m.userData.shader; if (!s) return;
  if (m.userData.kind === 'rock') {
    s.uniforms.cpA.value.set(L.mottscale, L.mottle, L.rockalb, L.rocksat); s.uniforms.cpB.value.set(L.grain, L.grainfreq, L.grit, L.gritscale);
    s.uniforms.cpC.value.set(L.pits, 0, 0, 0);
  } else s.uniforms.cpA.value.set(L.roughscale, L.brush, L.brushfreq, 0);
}

const lin = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
const srgb = h => new THREE.Color(h);   // a hex colour, decoded to linear

export async function chipStage(look = { ...LOOK }) {
  const C = await import('../chip/chip.js');
  const scene = new THREE.Scene();
  scene.add(C.world);
  const steel = k => patch(new THREE.MeshPhysicalMaterial({ color: lin(0.72, 0.73, 0.75), metalness: 1, roughness: 0.2 }), k, look);
  const M = {
    steel: steel('between'), chrome: steel('polished'), lid: steel('satin'),
    grip: new THREE.MeshPhysicalMaterial({ color: srgb('#2a3f94'), roughness: 0.48, clearcoat: 0.25, clearcoatRoughness: 0.35 }),
    white: new THREE.MeshPhysicalMaterial({ color: srgb('#f4f2ec'), roughness: 0.25, clearcoat: 0.4, clearcoatRoughness: 0.08 }),
    black: new THREE.MeshPhysicalMaterial({ color: srgb('#0c0c10'), roughness: 0.2, clearcoat: 0.4, clearcoatRoughness: 0.08 }),
    rock: patch(new THREE.MeshPhysicalMaterial({ vertexColors: true, roughness: 0.95, specularIntensity: look.rockspec }), 'rock', look),
  };
  const swap = new Map([[C.steel, M.steel], [C.chrome, M.chrome], [C.lidMat, M.lid], [C.grip, M.grip], [C.white, M.white], [C.black, M.black]]);
  C.world.traverse(o => {
    if (!o.isMesh) return;
    if (swap.has(o.material)) o.material = swap.get(o.material);
    else if (o.material?.name === 'rock') o.material = M.rock;
    o.castShadow = true; o.receiveShadow = true;
  });
  // the studio: reflections and (mostly) the light; a key light only for the shadow it casts
  const hdr = await new RGBELoader().loadAsync(new URL('./env/studio-lit.hdr', import.meta.url).href);
  hdr.mapping = THREE.EquirectangularReflectionMapping;
  scene.environment = hdr;
  scene.environmentIntensity = look.env;
  const steels = [M.steel, M.chrome, M.lid];   // the steel reflects more than the rest (vglive needed 3x too: Cycles' area lights)
  steels.forEach(m => { m.envMap = hdr; });
  const T = new THREE.Vector3(4, 36, 0);
  const key = new THREE.DirectionalLight('#fff5e6', look.key);   // Blender's key, (-4, -5, 5) m from the target: page (-4, 5, 5)
  key.position.copy(T).add(new THREE.Vector3(-4, 5, 5).multiplyScalar(30)); key.target.position.copy(T);
  key.castShadow = true; Object.assign(key.shadow.camera, { left: -110, right: 110, top: 110, bottom: -110, near: 1, far: 600 });
  key.shadow.mapSize.set(2048, 2048); key.shadow.radius = 10; key.shadow.blurSamples = 16; key.shadow.intensity = look.shadow; key.shadow.bias = -0.0005;
  scene.add(key, key.target);
  const FW = 160, FH = 150, pos = new THREE.Vector3(0, 48, 300);
  const camera = new THREE.PerspectiveCamera(2 * Math.atan(FH / 2 / pos.distanceTo(T)) * 180 / Math.PI, FW / FH, 1, 3000);
  camera.position.copy(pos); camera.lookAt(T);
  C.setFxCam(camera);
  const setLook = l => {
    Object.assign(look, l);
    scene.environmentIntensity = look.env; key.intensity = look.key;
    scene.environmentRotation.set(0, look.envrot, 0);
    steels.forEach(m => { m.envMapIntensity = look.steelenv; m.envMapRotation.set(0, look.envrot, 0); }); key.shadow.intensity = look.shadow;
    M.rock.specularIntensity = look.rockspec; M.white.color.copy(srgb('#f4f2ec')).multiplyScalar(look.whitealb);
    Object.values(M).forEach(m => setUniforms(m, look));
  };
  setLook(look);
  const draw = R => C.renderState(R.a, R.t, R.p);
  const stateAt = (a, t, p = C.sampleAnim(a, t, C.REST)) => ({ a, t, p });
  const rest = () => draw(stateAt(C.ANIMS.RestPose, 0));
  // which material each pixel shows (for look.html): every mesh drawn flat in its part's ID colour
  const PART = new Map([[M.steel, 1], [M.chrome, 1], [M.lid, 1], [M.grip, 2], [M.white, 3], [M.black, 4], [M.rock, 5]]);
  const NAMES = { 1: 'steel', 2: 'grip', 3: 'white', 4: 'black', 5: 'rock' };
  function masks(renderer, W, H) {
    const flat = new Map(), keep = [];
    C.world.traverse(o => { if (!o.isMesh && !o.isSprite) return; keep.push([o, o.material]);
      const id = PART.get(o.material) || 0;
      if (!flat.has(id)) flat.set(id, new THREE.MeshBasicMaterial({ color: new THREE.Color(id / 255, 0, 0) }));
      o.material = flat.get(id); });
    const env = scene.environment; scene.environment = null;
    const rt = new THREE.WebGLRenderTarget(W, H); renderer.setRenderTarget(rt); renderer.setClearColor(0x000000, 0); renderer.clear();
    renderer.render(scene, camera); const px = new Uint8Array(W * H * 4); renderer.readRenderTargetPixels(rt, 0, 0, W, H, px);
    renderer.setRenderTarget(null); rt.dispose(); scene.environment = env; keep.forEach(([o, m]) => o.material = m);
    const out = {};
    for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {   // render targets are bottom-up
      const i = ((H - 1 - y) * W + x) * 4, name = NAMES[px[i]];
      if (name && px[i + 3] === 255) (out[name] ??= []).push(y * W + x);
    }
    return out;
  }
  return { scene, camera, world: C.world, draw, stateAt, setLook, look, rest, masks, size: [FW, FH], C };
}

export function configureRenderer(renderer) {   // the tone curve is grade.js's pass (AgX + the look)
  renderer.toneMapping = THREE.NoToneMapping;
  renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
  renderer.shadowMap.enabled = true; renderer.shadowMap.type = THREE.VSMShadowMap;
  renderer.setClearColor(0x000000, 0);
}
