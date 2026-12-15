// Chippy for the web: a character drawn live with three.js (WebGL2), with Office 97 style balloons, idle life, sounds, and a
// pop-out window (Document Picture-in-Picture, Chrome and Edge) that stays on top of everything.
//
//   import { Chippy } from './chippy-web.js';
//   const c = await Chippy.create({ character: 'variogram' });
//   await c.say('Hello!'); const i = await c.choose('Ship it?', ['Yes', 'Not yet']); c.animate('Wave'); c.popOut();
//
// The rigs and animations are the characters' own modules (../variogram/vg.js); the look is fitted to their Cycles frames
// (variogram-look.js); grade.js is the final tone curve.
import * as THREE from 'three';
import { sampleAnim } from '../agentkit/agentkit.js';
import { makeGrade } from './grade.js';

const CHARACTERS = {
  variogram: async () => {
    const [look, vg] = await Promise.all([import('./variogram-look.js'), import('../variogram/vg.js')]);
    const stage = look.variogramStage({ ...look.LOOK });
    return { name: 'Mr Variogram', stage, look, ANIMS: vg.ANIMS, REST: vg.REST, stateAt: vg.stateAt, sampleAnim, SOUNDS: vg.SOUNDS, EVSOUND: vg.EVSOUND,
      sounds: new URL('./sounds/variogram/', import.meta.url),   // variogram/mksounds.py's output, copied here for the web
      idles: ['IdleModelMorph', 'IdleDots', 'IdleBlink', 'Idle1_1', 'IdleSideToSide', 'IdleEyeBrowRaise', 'IdleHeadScratch', 'IdleFingerTap'] };
  },
  chip: async () => {
    const look = await import('./chip-look.js');
    const stage = await look.chipStage({ ...look.LOOK }), C = stage.C;
    return { name: 'Chip', stage, look, ANIMS: C.ANIMS, REST: C.REST, stateAt: stage.stateAt, sampleAnim: C.sampleAnim, SOUNDS: C.SOUNDS, EVSOUND: C.EVSOUND,
      sounds: new URL('./sounds/chip/', import.meta.url),   // chip/mksounds.py's output, copied here for the web
      idles: ['IdleChip', 'Idle1_1', 'IdleSideToSide', 'IdleEyeBrowRaise', 'IdleHeadScratch', 'IdleFingerTap', 'Thinking'] };
  },
};
CHARACTERS.stereonet = async () => {
  const look = await import('./stereonet-look.js');
  const stage = await look.stereonetStage({ ...look.LOOK }), S = stage.S;
  return { name: 'Mistereo', stage, look, ANIMS: S.ANIMS, REST: S.REST, stateAt: stage.stateAt, sampleAnim, SOUNDS: S.SOUNDS, EVSOUND: S.EVSOUND,
    sounds: new URL('./sounds/stereonet/', import.meta.url),   // stereonet/mksounds.py's output, copied here for the web
    idles: S.IDLES };
};
export const CHARACTER_NAMES = { variogram: 'Mr Variogram', chip: 'Chip', stereonet: 'Mistereo' };

const CSS = `
.chippy{position:fixed;z-index:2147483000;user-select:none;-webkit-user-select:none;font:13px Tahoma,"MS Sans Serif",Verdana,sans-serif}
.chippy canvas{display:block;cursor:grab}
.chippy .bal{position:absolute;bottom:80%;right:10px;min-width:120px;max-width:260px;background:#ffffe1;color:#000;border:1px solid #000;
  border-radius:10px;padding:8px 10px;margin-bottom:0;box-shadow:2px 2px 0 rgba(0,0,0,.25);line-height:1.35}
.chippy .bal:after,.chippy .bal:before{content:"";position:absolute;right:46px;border:solid transparent}
.chippy .bal:before{top:100%;border-width:12px 10px 0 0;border-top-color:#000;margin-top:0}
.chippy .bal:after{top:100%;border-width:10px 8px 0 0;border-top-color:#ffffe1;right:47px}
.chippy .bal .t{font-weight:bold;margin-bottom:4px}
.chippy .bal ul{list-style:none;margin:6px 0 0;padding:0}
.chippy .bal li{padding:2px 0 2px 18px;position:relative;cursor:pointer}
.chippy .bal li:before{content:"";position:absolute;left:2px;top:6px;width:9px;height:9px;border-radius:50%;background:radial-gradient(circle at 35% 35%,#8fb2ff,#1a3fb8)}
.chippy .bal li:hover{text-decoration:underline}
.chippy .bal button{margin-top:6px;font:inherit;padding:1px 14px}
.chippy .menu{position:absolute;bottom:20px;left:20px;background:#fff;border:1px solid #888;box-shadow:2px 2px 6px rgba(0,0,0,.3);min-width:170px;padding:3px 0;max-height:320px;overflow:auto}
.chippy .menu div{padding:3px 14px;cursor:default;white-space:nowrap}
.chippy .menu div:hover{background:#0a246a;color:#fff}
.chippy .menu hr{border:0;border-top:1px solid #ccc;margin:3px 0}
`;

export class Chippy {
  static async create(opts = {}) { const c = new Chippy(opts); await c.load(opts.character || 'variogram'); return c; }

  constructor({ scale = 1.5, right = 24, bottom = 24, mute = true } = {}) {   // silent until the person turns sound on (menu)
    this.scale = scale; this.mute = mute; this.win = window; this.doc = document;
    if (!document.getElementById('chippy-css')) { const s = document.createElement('style'); s.id = 'chippy-css'; s.textContent = CSS; document.head.appendChild(s); }
    this.el = Object.assign(document.createElement('div'), { className: 'chippy' });
    Object.assign(this.el.style, { right: right + 'px', bottom: bottom + 'px' });
    document.body.appendChild(this.el);
    this.renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true, premultipliedAlpha: true });
    this.el.appendChild(this.renderer.domElement);
    this.play = null; this.dirty = true; this.blinkAt = performance.now() + 2000; this.blinkT = -1; this.nextIdle = performance.now() + 9000;
    this.idleOn = true; this.audio = null; this.buffers = {};
    this.wire();
  }

  async load(name) {
    this.closeBalloon?.();
    this.charName = name;
    this.cache ??= {};
    this.ch = await (this.cache[name] ??= CHARACTERS[name]());   // built once: Chip's meshes are his module's own
    this.buffers = {};
    this.grade?.target.dispose();
    const [w, h] = this.ch.stage.size, dpr = Math.min(3, (this.win.devicePixelRatio || 1));
    this.W = Math.round(w * this.scale); this.H = Math.round(h * this.scale);
    this.renderer.setPixelRatio(dpr); this.renderer.setSize(this.W, this.H);
    this.ch.look.configureRenderer(this.renderer, this.ch.stage.look);
    this.grade = makeGrade(this.W * dpr, this.H * dpr);
    this.ch.stage.rest();
    this.animate('Show');
    this.loop();
  }

  /** Switch character ('variogram' or 'chip'). The window keeps its corner. */
  async character(name) {
    if (!CHARACTERS[name] || name === this.charName || this.switching) return false;
    this.switching = true; this.play = null;
    try { await this.load(name); } finally { this.switching = false; }
    return true;
  }

  render() { this.grade.render(this.renderer, this.ch.stage.scene, this.ch.stage.camera, this.ch.stage.look); }
  /** Resize the character's canvas (CSS px); the bottom-right corner stays put. */
  resize(w, h) {
    const dpr = Math.min(3, this.win.devicePixelRatio || 1), r = this.el.getBoundingClientRect();
    if (this.el.style.left) Object.assign(this.el.style, { left: (r.right - w) + 'px', top: (r.bottom - h) + 'px' });
    this.W = w; this.H = h; this.renderer.setSize(w, h);
    this.grade.target.dispose(); this.grade = makeGrade(w * dpr, h * dpr);
    const c = this.ch.stage.camera; c.aspect = w / h; c.updateProjectionMatrix();
    this.dirty = true;
  }
  /** Mistereo only: she becomes a pocket stereonet you plot on, optionally opened with {lines, planes} already plotted (as the
   *  pipe's stereonet command). Resolves {submitted, plot?} when you submit (Enter) or close (Esc). */
  async stereonet({ size = 'medium', lines, planes } = {}) {
    if (this.charName !== 'stereonet') throw new Error('the stereonet tool needs Mistereo: chippy.character("stereonet") first');
    if (this.tool) throw new Error('the stereonet tool is already open');
    this.closeBalloon(); this.play = null;
    const { StereonetTool } = await import('./stereonet-tool.js');
    this.tool = new StereonetTool(this);
    return this.tool.open(size, { lines, planes });
  }

  // ---------------------------------------------------------------- animation
  animate(name) {
    const a = this.ch.ANIMS[name];
    if (!a) return false;
    this.play = { a, t: 0, exit: false, last: performance.now() }; this.dirty = true;
    return true;
  }
  stop() { const p = this.play; if (!p) return; p.exit = true; if (p.a.exit && p.t < p.a.exit) p.t = p.a.exit; }

  sound(name) {
    if (this.mute) return;
    const i = this.ch.SOUNDS.indexOf(this.ch.EVSOUND[name] ?? name);
    if (i < 0) return;
    try {
      this.audio ??= new (this.win.AudioContext || AudioContext)();
      this.buffers[i] ??= fetch(new URL(`${i}.wav`, this.ch.sounds)).then(r => r.arrayBuffer()).then(b => this.audio.decodeAudioData(b)).catch(() => null);
      this.buffers[i].then(b => { if (!b) return; const s = this.audio.createBufferSource(); s.buffer = b; s.connect(this.audio.destination); s.start(); });
    } catch { /* no audio: fine */ }
  }

  frame(now) {
    if (this.tool) { this.tool.frame(now); return; }
    let p = { ...this.ch.REST }, a = null, t = now, drawIt = this.dirty;
    const pl = this.play;
    if (pl) {
      const dt = Math.min(100, now - pl.last); pl.last = now;
      const t0 = pl.t; pl.t += dt; t = pl.t; a = pl.a;
      if (a.loop && !pl.exit && t0 < a.loop.at && t >= a.loop.at && Math.random() < a.loop.p) t = pl.t = a.loop.to + (t - a.loop.at);
      else for (const ev of a.events) if (t0 < ev.t && t >= ev.t) this.sound(ev.name);
      p = this.ch.sampleAnim(a, Math.min(t, a.dur), this.ch.REST);
      drawIt = true;
      if (t >= a.dur) { this.play = null; this.nextIdle = now + 9000 + Math.random() * 12000; this.dirty = true; }
    }
    if (now > this.blinkAt) { this.blinkT = 0; this.blinkAt = now + 1800 + Math.random() * 4000; }
    if (this.blinkT >= 0) { this.blinkT += 16; const k = 1 - Math.abs(this.blinkT / 75 - 1); if (k < 0 && this.blinkT > 150) this.blinkT = -1; else p.bl = Math.max(p.bl, k); drawIt = true; }
    if (!this.play && this.idleOn && now > this.nextIdle && !this.busy) this.animate(this.ch.idles[Math.floor(Math.random() * this.ch.idles.length)]);
    if (!drawIt) return;   // nothing moved: no frame
    this.dirty = false;
    this.lastPose = p;
    this.ch.stage.draw(this.ch.stateAt(a, a ? Math.min(t, a.dur) : now, p));
    this.render();
  }
  loop() {
    const tick = now => { this.frame(now); this.raf = this.win.requestAnimationFrame(tick); };
    this.win.cancelAnimationFrame?.(this.raf);
    this.raf = this.win.requestAnimationFrame(tick);
  }

  // ---------------------------------------------------------------- balloons (one at a time)
  balloon(html) {
    this.closeBalloon();
    const b = this.doc.createElement('div'); b.className = 'bal'; b.innerHTML = html; this.el.appendChild(b); this.bal = b;
    return b;
  }
  closeBalloon() { if (this.bal) { this.bal.remove(); this.bal = null; } if (this.balDone) { const d = this.balDone; this.balDone = null; d(); } }
  say(text, { animation = 'Explain', wait = true } = {}) {
    const b = this.balloon(''), words = String(text).split(/(\s+)/);
    if (animation) this.animate(animation);
    let i = 0;
    return new Promise(res => {
      this.balDone = () => res({ how: 'closed' });
      const step = () => {
        if (this.bal !== b) return;
        if (i < words.length) { b.textContent += words[i++] + (words[i] ?? ''); i++; this.win.setTimeout(step, 130); return; }
        this.win.setTimeout(() => { if (this.bal === b) { this.balDone = null; b.remove(); this.bal = null; res({ how: 'done' }); } }, 2500 + 60 * text.length);
      };
      b.onclick = () => { this.balDone = null; b.remove(); this.bal = null; res({ how: 'clicked' }); };
      step();
      if (!wait) res({ shown: true });
    });
  }
  choose(question, options, { cancel = true } = {}) {
    const esc = s => String(s).replace(/[&<>]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' }[c]));
    const b = this.balloon(`<div>${esc(question)}</div><ul>${options.map((o, i) => `<li data-i="${i + 1}">${esc(o)}</li>`).join('')}${cancel ? '<li data-i="0">Cancel</li>' : ''}</ul>`);
    this.animate('GetAttention');
    return new Promise(res => {
      this.balDone = () => res({ index: 0, text: '' });
      b.querySelectorAll('li').forEach(li => li.onclick = () => {
        const i = +li.dataset.i; this.balDone = null; b.remove(); this.bal = null;
        if (i) this.animate('Congratulate');
        res({ index: i, text: i ? options[i - 1] : '' });
      });
    });
  }
  tip(text, { title = 'Did you know?' } = {}) {
    const esc = s => String(s).replace(/[&<>]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' }[c]));
    const b = this.balloon(`<div class="t">💡 ${esc(title)}</div><div>${esc(text)}</div><button>OK</button>`);
    this.animate('Alert');
    return new Promise(res => {
      this.balDone = () => res({ closed: 'interrupted' });
      b.querySelector('button').onclick = () => { this.balDone = null; b.remove(); this.bal = null; res({ closed: 'ok' }); };
    });
  }

  // ---------------------------------------------------------------- the pop-out (Document Picture-in-Picture)
  get canPopOut() { return 'documentPictureInPicture' in window; }
  async popOut() {
    if (!this.canPopOut) return false;
    if (this.pip) return true;
    const pip = await window.documentPictureInPicture.requestWindow({ width: Math.max(this.W + 40, 300), height: this.H + 200 });
    const css = pip.document.createElement('style'); css.textContent = CSS + 'body{margin:0;background:#c0c0c0;overflow:hidden}.chippy{position:absolute}';
    pip.document.head.appendChild(css);
    this.home = { parent: this.el.parentNode, right: this.el.style.right, bottom: this.el.style.bottom };
    Object.assign(this.el.style, { right: '12px', bottom: '8px', left: '', top: '' });
    pip.document.body.appendChild(this.el);
    this.pip = pip; this.win = pip; this.doc = pip.document; this.audio = null; this.buffers = {};
    this.loop();
    pip.addEventListener('pagehide', () => this.popIn());
    return true;
  }
  popIn() {
    if (!this.pip) return;
    this.home.parent.appendChild(this.el);
    Object.assign(this.el.style, { right: this.home.right, bottom: this.home.bottom });
    this.pip = null; this.win = window; this.doc = document; this.audio = null; this.buffers = {};
    this.loop();
  }

  // ---------------------------------------------------------------- input: drag, right-click menu
  wire() {
    const cv = this.renderer.domElement;
    cv.addEventListener('pointerdown', e => {
      if (e.button !== 0) return;
      const r = this.el.getBoundingClientRect(), dx = e.clientX - r.left, dy = e.clientY - r.top;
      let moved = false;
      const move = ev => { moved = true; Object.assign(this.el.style, { left: (ev.clientX - dx) + 'px', top: (ev.clientY - dy) + 'px', right: '', bottom: '' }); };
      const up = () => { this.doc.removeEventListener('pointermove', move); this.doc.removeEventListener('pointerup', up); if (!moved) this.onClick?.(); };
      this.doc.addEventListener('pointermove', move); this.doc.addEventListener('pointerup', up);
    });
    cv.addEventListener('contextmenu', e => { e.preventDefault(); this.menu(); });
  }
  menu() {
    this.el.querySelector('.menu')?.remove();
    const m = this.doc.createElement('div'); m.className = 'menu';
    const item = (label, fn) => { const d = this.doc.createElement('div'); d.textContent = label; d.onclick = () => { m.remove(); fn(); }; m.appendChild(d); };
    const sep = () => m.appendChild(this.doc.createElement('hr'));
    if (this.canPopOut) item(this.pip ? 'Back into the page' : 'Pop out (stays on top)', () => this.pip ? this.pip.close() : this.popOut());
    if (this.charName === 'stereonet') item('Use me as a stereonet (plot on me)', () => this.stereonet().then(r => { if (r.submitted) this.say(`Plotted ${['lines', 'planes', 'arcs', 'small_circles', 'small_circle_arcs'].reduce((n, k) => n + r.plot[k].length, 0)} things. (chippy.stereonet() returns them to scripts.)`, { wait: false }); }));
    item(this.idleOn ? 'Idle animations: on' : 'Idle animations: off', () => { this.idleOn = !this.idleOn; });
    item(this.mute ? 'Sound: off' : 'Sound: on', () => { this.mute = !this.mute; });
    for (const [k, n] of Object.entries(CHARACTER_NAMES)) if (k !== this.charName) item('Switch to ' + n, () => this.character(k));
    sep();
    for (const n of Object.keys(this.ch.ANIMS).filter(n => !/^(RestPose|Hide|Show)$/.test(n)).sort()) item(n, () => this.animate(n));
    this.el.appendChild(m);
    const away = ev => { if (!m.contains(ev.target)) { m.remove(); this.doc.removeEventListener('pointerdown', away, true); } };
    this.doc.addEventListener('pointerdown', away, true);
  }
}
