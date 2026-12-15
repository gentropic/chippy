#!/usr/bin/env node
// chippy-ctl.mjs - drive a running Chippy through its control pipe. Node 18+, no dependencies.
//
//   node chippy-ctl.mjs [--pid N] [--launch] COMMAND [ARGS...]
//   node chippy-ctl.mjs [--pid N] [--launch] run FILE|-
//   node chippy-ctl.mjs [--pid N] --events [EVENT...]
//
// Same commands, line language and output as chippy-ctl.py (see its docstring / the README).
// As a module (Electron, scripts):
//   import { Chippy } from './chippy-ctl.mjs';
//   const c = await Chippy.connect();            // discovers \\.\pipe\chippy-<pid>
//   await c.send('say', { text: 'Hi!' });         // -> result object (throws on "ok": false)
//   const pick = await c.send('choose', { question: 'Q?', options: ['A', 'B'] });
//   c.on('event', ev => console.log(ev)); await c.send('subscribe');
//   const lines = await c.run('animate Wave\nsay "done"');   // the line language
//   c.close();
import net from 'node:net';
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { EventEmitter } from 'node:events';
import { fileURLToPath } from 'node:url';

const PIPE_DIR = '\\\\.\\pipe\\';
export const EVENTS = ['clicked', 'search', 'choice', 'dismissed', 'animation_done'];
const HERE = path.dirname(fileURLToPath(import.meta.url));

export class Unreachable extends Error {}
export class Refused extends Error {}

export function findPipes() {
  let names = [];
  try { names = fs.readdirSync(PIPE_DIR); } catch { /* no pipes */ }
  return names.filter(n => /^chippy-\d+$/.test(n)).sort();
}

export async function launch(waitMs = 15000) {
  if (findPipes().length) return false;
  const exe = process.env.CHIPPY_EXE || path.join(HERE, 'out', 'chippy.exe');
  if (!fs.existsSync(exe)) throw new Unreachable(`chippy.exe not found at ${exe} (set CHIPPY_EXE)`);
  spawn(exe, ['--new'], { detached: true, stdio: 'ignore' }).unref();
  const end = Date.now() + waitMs;
  while (Date.now() < end) {
    if (findPipes().length) { await sleep(300); return true; }
    await sleep(150);
  }
  throw new Unreachable("chippy.exe started but its pipe never appeared");
}

const sleep = ms => new Promise(r => setTimeout(r, ms));

export class Chippy extends EventEmitter {
  constructor(sock, pipe) {
    super();
    this.sock = sock; this.pipe = pipe; this.nextId = 0;
    this.waiting = new Map(); this.buf = ''; this.queue = [];
    sock.setEncoding('utf8');
    sock.on('data', d => {
      this.buf += d;
      let i;
      while ((i = this.buf.indexOf('\n')) >= 0) {
        const line = this.buf.slice(0, i); this.buf = this.buf.slice(i + 1);
        if (!line.trim()) continue;
        let msg; try { msg = JSON.parse(line); } catch { continue; }
        if (msg.id !== undefined && msg.id !== null && this.waiting.has(msg.id)) {
          const w = this.waiting.get(msg.id); this.waiting.delete(msg.id); w(msg);
        } else if (msg.event) {
          this.queue.push(msg); this.emit('event', msg);
        }
      }
    });
    const gone = () => {
      for (const w of this.waiting.values()) w({ ok: false, error: 'Chippy closed the pipe', gone: true });
      this.waiting.clear(); this.closed = true; this.emit('close');
    };
    sock.on('close', gone); sock.on('error', gone);
  }

  static connect({ pid } = {}) {
    const names = pid ? [`chippy-${pid}`] : findPipes();
    return new Promise((resolve, reject) => {
      const tryNext = () => {
        const n = names.shift();
        if (!n) return reject(new Unreachable('no Chippy is running (start chippy.exe, or use --launch)'));
        const s = net.connect(PIPE_DIR + n);
        s.once('connect', () => { s.removeAllListeners('error'); resolve(new Chippy(s, PIPE_DIR + n)); });
        s.once('error', tryNext);
      };
      tryNext();
    });
  }

  /** one request; resolves with its result, throws Refused / Unreachable */
  send(cmd, fields = {}) {
    if (this.closed) return Promise.reject(new Unreachable('Chippy closed the pipe'));
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      this.waiting.set(id, msg => msg.ok ? resolve(msg.result ?? {})
        : reject(msg.gone ? new Unreachable(msg.error) : new Refused(msg.error || 'refused')));
      this.sock.write(JSON.stringify({ id, cmd, ...fields }) + '\n');
    });
  }

  /** the next event (after subscribe), or null after timeoutMs */
  nextEvent(timeoutMs = 30000) {
    if (this.queue.length) return Promise.resolve(this.queue.shift());
    return new Promise(resolve => {
      const t = setTimeout(() => { this.off('event', f); resolve(null); }, timeoutMs);
      const f = ev => { clearTimeout(t); this.off('event', f); this.queue.splice(this.queue.indexOf(ev), 1); resolve(ev); };
      this.on('event', f);
    });
  }

  /** run a script in the line language; -> { lines, ok } */
  run(script) { return runScript(script, this); }

  close() { this.sock.end(); this.sock.destroy(); }
}

// ---------------------------------------------------------------- the line language
// command -> [positional fields, field that swallows the rest as a list, known optional fields]
const GRAMMAR = {
  status: [[], null, []], hello: [[], null, []],
  say: [['text'], null, ['animation', 'mode', 'mono', 'append', 'wait']],
  stream: [['text'], null, []],
  tip: [['text'], null, ['id', 'title']],
  balloon: [[], null, ['mode', 'cols', 'rows', 'mono', 'lines']],
  close: [[], null, []],
  choose: [['question'], 'options', ['input', 'timeout', 'cancel']],
  ask: [['prompt'], null, []],
  animate: [['name'], null, []],
  stop: [[], null, []],
  idle: [['mode'], null, []],
  move: [['x', 'y'], null, []],
  corner: [['where'], null, []],
  character: [['name'], null, []],
  hide: [[], null, []], show: [[], null, []], quit: [[], null, []],
  subscribe: [[], 'events', []],
  event: [['seconds'], 'events', []],     // client-side
  wait: [['seconds'], null, []],
  launch: [[], null, []],
};

/** POSIX-shell-style split (like Python's shlex.split(comments=True)) */
export function shellSplit(line) {
  const out = []; let cur = '', has = false, q = null;
  for (let i = 0; i < line.length; i++) {
    const ch = line[i];
    if (q === "'") { if (ch === "'") q = null; else cur += ch; continue; }
    if (q === '"') {
      if (ch === '"') q = null;
      else if (ch === '\\' && i + 1 < line.length && '"\\$`\n'.includes(line[i + 1])) cur += line[++i];
      else cur += ch;
      continue;
    }
    if (ch === "'" || ch === '"') { q = ch; has = true; continue; }
    if (ch === '\\' && i + 1 < line.length) { cur += line[++i]; has = true; continue; }
    if (ch === '#' && !has && !cur) break;
    if (/\s/.test(ch)) { if (has || cur) out.push(cur); cur = ''; has = false; continue; }
    cur += ch; has = true;
  }
  if (q) throw new Error('No closing quotation');
  if (has || cur) out.push(cur);
  return out;
}

const value = s => { try { return JSON.parse(s); } catch { return s; } };

export function parseTokens(tokens) {
  if (!tokens.length) throw new Error('empty command');
  const cmd = tokens[0].toLowerCase(), args = tokens.slice(1);
  if (!(cmd in GRAMMAR)) throw new Error(`unknown command '${cmd}' (known: ${Object.keys(GRAMMAR).join(', ')})`);
  const [pos, rest, opts] = GRAMMAR[cmd];
  const fields = {}; let positional = [];
  for (const a of args) {
    const i = a.indexOf('=');
    if (i > 0 && opts.includes(a.slice(0, i))) fields[a.slice(0, i)] = value(a.slice(i + 1));
    else positional.push(a);
  }
  for (const name of pos) if (positional.length) {
    const v = positional.shift();
    fields[name] = ['x', 'y', 'seconds'].includes(name) ? value(v) : v;
  }
  if (rest && (positional.length || rest === 'options')) { fields[rest] = positional; positional = []; }
  if (positional.length) throw new Error(`${cmd}: unexpected '${positional.join(' ')}'`);
  if (['say', 'stream', 'tip'].includes(cmd) && !('text' in fields)) throw new Error(`${cmd} needs TEXT`);
  if (cmd === 'stream' || (cmd === 'say' && fields.mode === 'huge')) fields.text = fields.text.replaceAll('\\n', '\n');
  if ('id' in fields) { fields.tip_id = String(fields.id); delete fields.id; }   // "id" is the request id
  if (cmd === 'choose' && (!fields.question || !fields.options?.length)) throw new Error('choose needs QUESTION and at least one OPTION');
  if ((cmd === 'animate' || cmd === 'idle') && !Object.keys(fields).length) throw new Error(`${cmd} needs an argument`);
  if (cmd === 'move' && (!('x' in fields) || !('y' in fields))) throw new Error('move needs X Y');
  return [cmd, fields];
}

export function parseLine(line) {
  line = line.trim();
  if (!line || line.startsWith('#')) return null;
  return parseTokens(shellSplit(line));
}

/** runs one parsed command (client-side ones too); connects lazily through getConn */
async function runOne(cmd, fields, getConn) {
  if (cmd === 'wait') { await sleep(1000 * Number(fields.seconds ?? 1)); return {}; }
  if (cmd === 'launch') return { launched: await launch() };
  const c = await getConn();
  if (cmd === 'event') {
    await c.send('subscribe', { events: fields.events?.length ? fields.events : EVENTS });
    return (await c.nextEvent(1000 * Number(fields.seconds ?? 30))) ?? { event: null, timeout: true };
  }
  return c.send(cmd, fields);
}

export async function runScript(script, conn = null, { pid } = {}) {
  const lines = []; let own = null;
  const getConn = async () => conn ?? (own ??= await Chippy.connect({ pid }));
  try {
    const src = script.split(/\r?\n/);
    for (let n = 0; n < src.length; n++) {
      let parsed;
      try { parsed = parseLine(src[n]); } catch (e) { lines.push(`error line ${n + 1}: ${e.message}`); return { lines, ok: false }; }
      if (!parsed) continue;
      try { lines.push('ok ' + JSON.stringify(await runOne(...parsed, getConn))); }
      catch (e) { lines.push(`error ${e.message}`); return { lines, ok: false, unreachable: e instanceof Unreachable }; }
    }
    return { lines, ok: true };
  } finally { own?.close(); }
}

// ---------------------------------------------------------------- CLI
async function main(argv) {
  let pid = null, wantLaunch = false, events = false;
  while (argv.length && argv[0].startsWith('--')) {
    const a = argv.shift();
    if (a === '--pid') pid = Number(argv.shift());
    else if (a === '--launch') wantLaunch = true;
    else if (a === '--events') events = true;
    else if (a === '--help' || a === '-h') { console.log(fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').split('\nimport ')[0]); return 0; }
    else { console.error(`unknown option ${a}`); return 101; }
  }
  try {
    if (wantLaunch) await launch();
    if (events) {
      const c = await Chippy.connect({ pid });
      console.log(JSON.stringify(await c.send('subscribe', { events: argv.length ? argv : EVENTS })));
      c.on('event', ev => console.log(JSON.stringify(ev)));
      await new Promise(r => c.on('close', r));
      return 0;
    }
    if (!argv.length) { console.log('usage: chippy-ctl.mjs [--pid N] [--launch] COMMAND [ARGS] | run FILE|- | --events'); return 0; }
    if (argv[0] === 'run') {
      const src = argv[1] && argv[1] !== '-' ? fs.readFileSync(argv[1], 'utf8') : fs.readFileSync(0, 'utf8');
      const r = await runScript(src, null, { pid });
      console.log(r.lines.join('\n'));
      return r.ok ? 0 : r.unreachable ? 102 : 101;
    }
    const [cmd, fields] = parseTokens(argv);
    let own = null;
    try {
      const res = await runOne(cmd, fields, async () => (own ??= await Chippy.connect({ pid })));
      if (cmd === 'choose') {
        let line = `${res.index ?? 0}\t${res.text ?? ''}`;
        if ('input' in res) line += `\t${res.input}`;
        console.log(line);
        return Number(res.index ?? 0);
      }
      console.log(JSON.stringify(res));
      return 0;
    } finally { own?.close(); }
  } catch (e) {
    console.error(`error ${e.message}`);
    return e instanceof Unreachable ? 102 : 101;
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main(process.argv.slice(2)).then(code => { process.exitCode = code; });
}
