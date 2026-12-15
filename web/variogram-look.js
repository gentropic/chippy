// Mr Variogram's real look in three.js (WebGL2): the soft clay of his Blender renders, for the web player. The rig, the
// animations and the meshes are ../variogram/vg.js; this file only makes the materials, the lights and the camera.
// LOOK is fitted to his Cycles rest frame by look.html?char=variogram&tune=1 (mean colour and shading spread per part).
import * as THREE from 'three';
import { makeView, CAM, COL, ANIMS, stateAt } from '../variogram/vg.js';

export const LOOK = { exposure: 1.24, key: 2.225, fill: 1.611, rim: 5.364, amb: 1.276, rough: 1, sheen: 0.17, spec: 0.168, shadow: 0.999, sat: 1.451, contrast: 1.312 };   // fitted by look.html?tune=8 (error 0.21)
export const LIMITS = { exposure: [0.2, 4], key: [0, 12], fill: [0, 8], rim: [0, 10], amb: [0, 4], rough: [0.2, 1], sheen: [0, 1], spec: [0, 1], shadow: [0, 1], sat: [0.6, 2], contrast: [0.6, 2] };

export function variogramStage(look = LOOK) {
  const scene = new THREE.Scene();
  const mats = [];
  const clay = c => {   // materials.clay() in his render script: roughness 0.55, a little subsurface (here: sheen), soft specular
    const m = new THREE.MeshPhysicalMaterial({ color: c, roughness: look.rough, sheen: look.sheen, sheenRoughness: 0.8, sheenColor: '#ffffff',
      specularIntensity: look.spec });
    mats.push(m); return m;
  };
  const { world, draw } = makeView(clay);
  scene.add(world);
  world.traverse(o => { if (o.isMesh) { o.castShadow = true; o.receiveShadow = true; } });
  // his Blender lights (render_frames.py): key, fill, rim around the camera target; a dim lilac world
  const T = CAM.target.clone();
  const key = new THREE.DirectionalLight('#fff2e0', look.key); key.position.copy(T).add(new THREE.Vector3(-70, 90, 110)); key.target.position.copy(T);
  key.castShadow = true; Object.assign(key.shadow.camera, { left: -90, right: 90, top: 90, bottom: -90, near: 1, far: 600 });
  key.shadow.mapSize.set(1024, 1024); key.shadow.radius = 8; key.shadow.blurSamples = 16; key.shadow.intensity = look.shadow;
  const fill = new THREE.DirectionalLight('#d9e6ff', look.fill); fill.position.copy(T).add(new THREE.Vector3(110, 20, 80)); fill.target.position.copy(T);
  const rim = new THREE.DirectionalLight('#ffe6f2', look.rim); rim.position.copy(T).add(new THREE.Vector3(20, 80, -90)); rim.target.position.copy(T);
  const amb = new THREE.HemisphereLight('#c8bfd2', '#7d7488', look.amb);
  scene.add(key, key.target, fill, fill.target, rim, rim.target, amb);
  const camera = new THREE.PerspectiveCamera(CAM.fov, CAM.FW / CAM.FH, 1, 3000);
  camera.position.copy(CAM.pos); camera.lookAt(CAM.target);
  const setLook = l => {
    Object.assign(look, l);
    for (const m of mats) { m.roughness = look.rough; m.sheen = look.sheen; m.specularIntensity = look.spec; }
    key.intensity = look.key; fill.intensity = look.fill; rim.intensity = look.rim; amb.intensity = look.amb; key.shadow.intensity = look.shadow;
  };
  const rest = () => draw(stateAt(ANIMS.RestPose, 0));
  return { scene, camera, world, draw, setLook, look, rest, size: [CAM.FW, CAM.FH] };
}

export function configureRenderer(renderer, look = LOOK) {   /* the tone curve is grade.js's pass (AgX + the look) */
  renderer.toneMapping = THREE.NoToneMapping;
  renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
  renderer.shadowMap.enabled = true; renderer.shadowMap.type = THREE.VSMShadowMap;
  renderer.setClearColor(0x000000, 0);
}
export { COL };
