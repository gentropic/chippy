// The final grade shared by the web characters: AgX (the compact fit Blender's view transform is matched with in the Direct3D
// renderer too) plus the look's saturation and contrast ("Medium High Contrast"). The scene renders untoned into a half-float,
// multisampled target; this pass tones it to the canvas, alpha kept (premultiplied).
import * as THREE from 'three';

const frag = `
uniform sampler2D src; uniform float exposure, sat, contrast; varying vec2 vUv;
vec3 agxContrast(vec3 x) { vec3 x2 = x * x, x4 = x2 * x2;
  return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232; }
vec3 agx(vec3 v) {
  const mat3 m = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992, 0.878468636469772, 0.0784336,
                      0.0792237451477643, 0.0791661274605434, 0.879142973793104);
  v = m * v; v = clamp(log2(max(v, 1e-10)), -12.47393, 4.026069); v = (v + 12.47393) / 16.500999; return agxContrast(v); }
void main() {
  vec4 c = texture2D(src, vUv);
  if (c.a <= 0.0) { gl_FragColor = vec4(0.0); return; }
  vec3 t = agx(c.rgb / c.a * exposure);
  float l = dot(t, vec3(0.2126, 0.7152, 0.0722)); t = l + (t - l) * sat;
  t = clamp(0.5 + (t - 0.5) * contrast, 0.0, 1.0);
  gl_FragColor = vec4(t * c.a, c.a);
}`;

export function makeGrade(w, h, samples = 8) {
  const target = new THREE.WebGLRenderTarget(w, h, { type: THREE.HalfFloatType, samples });
  const mat = new THREE.ShaderMaterial({
    uniforms: { src: { value: target.texture }, exposure: { value: 1 }, sat: { value: 1 }, contrast: { value: 1 } },
    vertexShader: 'varying vec2 vUv; void main() { vUv = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }',
    fragmentShader: frag, depthTest: false, depthWrite: false, transparent: true, premultipliedAlpha: true,
    blending: THREE.CustomBlending, blendSrc: THREE.OneFactor, blendDst: THREE.ZeroFactor });
  const quad = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), mat), qs = new THREE.Scene(), qc = new THREE.Camera();
  qs.add(quad);
  return {
    target,
    setSize(W, H) { target.setSize(W, H); },
    render(renderer, scene, camera, look) {
      const tm = renderer.toneMapping;
      renderer.toneMapping = THREE.NoToneMapping;
      renderer.setRenderTarget(target); renderer.setClearColor(0x000000, 0); renderer.clear(); renderer.render(scene, camera);
      renderer.setRenderTarget(null);
      mat.uniforms.exposure.value = look.exposure; mat.uniforms.sat.value = look.sat ?? 1; mat.uniforms.contrast.value = look.contrast ?? 1;
      renderer.clear(); renderer.render(qs, qc);
      renderer.toneMapping = tm;
    },
  };
}
