#!/usr/bin/env node
// test_chippy.mjs - end-to-end test of the pipe through chippy-ctl.mjs (as a module and as a CLI)
// and chippy-mcp.mjs. Needs a running Chippy. The "robot" that answers balloons like a person
// is a short PowerShell snippet (Node has no Win32 access without dependencies).
import { spawn, spawnSync } from 'node:child_process';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { Chippy, Refused, runScript } from './chippy-ctl.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
let passed = 0, failed = 0;
const check = (name, cond, detail = '') => {
  if (cond) { passed++; console.log(`  ok   ${name}`); }
  else { failed++; console.log(`  FAIL ${name} ${typeof detail === 'string' ? detail : JSON.stringify(detail)}`); }
};

/** answers a balloon from a separate PowerShell process: keys (DOWN,UP,RETURN,ESCAPE) and/or text */
function robot({ keys = [], text = null, cls = 'ChippyChooseBalloon', clicks = 0, tick = false } = {}) {
  const ps = `
Add-Type @'
using System; using System.Runtime.InteropServices;
public class R {
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string n);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string n);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, int m, IntPtr w, IntPtr l);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, int m, IntPtr w, string l);
}
'@
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 100; $i++) { $h = [R]::FindWindow('${cls}', [NullString]::Value); if ($h -ne [IntPtr]::Zero -and [R]::IsWindowVisible($h)) { break }; Start-Sleep -Milliseconds 100 }
Start-Sleep -Milliseconds 700
${text !== null ? `$e = [R]::FindWindowEx($h, [IntPtr]::Zero, 'EDIT', [NullString]::Value); [R]::SendMessage($e, 0x000C, [IntPtr]::Zero, '${text}') | Out-Null` : ''}
${cls === 'ChippyAskBalloon' ? `[R]::PostMessage([R]::FindWindowEx($h, [IntPtr]::Zero, 'BUTTON', '&Search'), 0x00F5, [IntPtr]0, [IntPtr]0) | Out-Null` : ''}
${Array.from({ length: clicks }, () => `Start-Sleep -Milliseconds 900; [R]::PostMessage($h, 0x0201, [IntPtr]0, [IntPtr]0) | Out-Null`).join('\n')}
${tick ? `[R]::SendMessage([R]::FindWindowEx($h, [IntPtr]::Zero, 'BUTTON', "&Don't show me this tip again"), 0x00F5, [IntPtr]::Zero, $null) | Out-Null` : ''}
${cls === 'ChippyTipBalloon' ? `[R]::PostMessage([R]::FindWindowEx($h, [IntPtr]::Zero, 'BUTTON', 'OK'), 0x00F5, [IntPtr]0, [IntPtr]0) | Out-Null` : ''}
${keys.map(k => `[R]::PostMessage($h, 0x0100, [IntPtr]${({ DOWN: 0x28, UP: 0x26, RETURN: 0x0D, ESCAPE: 0x1B })[k]}, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 200`).join('\n')}
`;
  return new Promise(r => spawn('powershell', ['-NoProfile', '-Command', ps], { stdio: 'ignore' }).on('exit', r));
}

console.log('pipe, via the Chippy module:');
const c = await Chippy.connect();
const st = await c.send('status');
check('status lists animations', st.animations.includes('Wave'), st);
check('animate Wave', (await c.send('animate', { name: 'Wave' })).name === 'Wave');
check('animate unknown is refused', await c.send('animate', { name: 'Nope' }).then(() => false, e => e instanceof Refused));
check('say (wait:false)', (await c.send('say', { text: 'Testing from Node. Olá!', wait: false })).shown === true);
await new Promise(r => setTimeout(r, 1500));

const watcher = await Chippy.connect();
await watcher.send('subscribe', { events: ['choice', 'search'] });
let r = await Promise.all([c.send('choose', { question: 'Pick one (Node)', options: ['First', 'Second'] }), robot({ keys: ['DOWN', 'DOWN', 'RETURN'] })]);
check('choose -> second option by keys', r[0].index === 2 && r[0].text === 'Second', r[0]);
const ev = await watcher.nextEvent(3000);
check('choice event', ev?.event === 'choice' && ev.index === 2, ev);

r = await Promise.all([c.send('ask', {}), robot({ text: 'core logging', cls: 'ChippyAskBalloon' })]);
check('ask -> typed text', r[0].text === 'core logging', r[0]);
const ev2 = await watcher.nextEvent(3000);
check('search event', ev2?.event === 'search' && ev2.text === 'core logging', ev2);
watcher.close();

console.log('paging, tips, huge balloon:');
const w2 = await Chippy.connect();
await w2.send('subscribe', { events: ['said', 'tip'] });
r = await Promise.all([c.send('say', { text: "A long speech that cannot fit in Clippit's two-line balloon, so it is shown a balloonful at a time, turned by a click or after a pause." }),
                       robot({ cls: 'ChippySayBalloon', clicks: 6 })]);
check('say pages, replies after the last one', r[0].pages >= 3 && ['clicked', 'done'].includes(r[0].how), r[0]);
const said = await w2.nextEvent(3000);
check('said event', said?.event === 'said', said);
const tid = `node-test-${Date.now()}`;
r = await Promise.all([runScript(`tip "Did you know? You can drag me." id=${tid} title=Tip`, c), robot({ cls: 'ChippyTipBalloon', tick: true })]);
const tipRes = JSON.parse(r[0].lines[0].slice(3));
check('tip -> OK, box ticked (line language id= -> tip_id)', tipRes.closed === 'ok' && tipRes.dont_show === true && tipRes.tip_id === tid, tipRes);
check('ticked tip id is suppressed', (await c.send('tip', { text: 'again', tip_id: tid })).suppressed === true);
spawnSync('powershell', ['-NoProfile', '-Command', `Add-Type -Name P -Namespace W -MemberDefinition '[DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern bool WritePrivateProfileString(string s, string k, string v, string f);'; [W.P]::WritePrivateProfileString('tips', '${tid}', $null, "$env:APPDATA\\chippy\\chippy.ini") | Out-Null`]);
w2.close();
r = await runScript('say "first\\nsecond\\n" mode=huge\nstream "third\\n"\nstatus', c);
const st2 = JSON.parse(r.lines[2].slice(3));
check('huge + stream (\\n -> newline)', r.ok && st2.balloon === 'huge' && st2.huge_length === 'first\r\nsecond\r\nthird\r\n'.length, r.lines.slice(0, 2).concat([st2.huge_length]));
check('close', (await c.send('close')) && (await c.send('status')).balloon === 'none');

console.log('line language (runScript):');
r = await Promise.all([runScript('animate GetAttention\nsay "A Node script"\nchoose "Help?" "Yes" "No"\nstatus', c), robot({ keys: ['DOWN', 'RETURN'] })]);
check('script ran', r[0].ok && r[0].lines.length === 4, r[0].lines);
check('script choose', JSON.parse(r[0].lines[2].slice(3)).index === 1, r[0].lines[2]);
const bad = await runScript('animate Wave\nfrobnicate\nsay never', c);
check('script stops at the first error', !bad.ok && bad.lines.length === 2, bad.lines);
c.close();

console.log('MCP (chippy-mcp.mjs over stdio):');
const mcp = spawn(process.execPath, [path.join(HERE, 'chippy-mcp.mjs')], { stdio: ['pipe', 'pipe', 'inherit'] });
let mbuf = ''; const pendingRpc = new Map();
mcp.stdout.setEncoding('utf8').on('data', d => {
  mbuf += d; let i;
  while ((i = mbuf.indexOf('\n')) >= 0) { const m = JSON.parse(mbuf.slice(0, i)); mbuf = mbuf.slice(i + 1); pendingRpc.get(m.id)?.(m); }
});
const rpc = (id, method, params = {}) => new Promise(res => { pendingRpc.set(id, res); mcp.stdin.write(JSON.stringify({ jsonrpc: '2.0', id, method, params }) + '\n'); });
const init = await rpc(1, 'initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'test', version: '0' } });
check('initialize', init.result.serverInfo.name === 'chippy', init);
mcp.stdin.write(JSON.stringify({ jsonrpc: '2.0', method: 'notifications/initialized' }) + '\n');
const tools = (await rpc(2, 'tools/list')).result.tools;
check('one tool: chippy', tools.length === 1 && tools[0].name === 'chippy', tools.map(t => t.name));
r = await Promise.all([rpc(3, 'tools/call', { name: 'chippy', arguments: { script: 'say "Hi from MCP (Node)"\nchoose "MCP asks" "Yes" "No"' } }), robot({ keys: ['DOWN', 'DOWN', 'RETURN'] })]);
check('tools/call runs the script', !r[0].result.isError && r[0].result.content[0].text.includes('"index":2'), r[0].result);
const e2 = await rpc(4, 'tools/call', { name: 'chippy', arguments: { script: 'animate Nope' } });
check('tools/call reports errors', e2.result.isError, e2.result);
mcp.stdin.end();

console.log('CLI (node chippy-ctl.mjs):');
const robotDone = robot({ keys: ['DOWN', 'RETURN'] });
const cli = await new Promise(res => {
  const p = spawn(process.execPath, [path.join(HERE, 'chippy-ctl.mjs'), 'choose', 'From the JS CLI', 'Alpha', 'Beta']);
  let out = ''; p.stdout.on('data', d => out += d); p.on('exit', code => res({ code, out }));
});
await robotDone;
check('choose prints and exits with the index', cli.code === 1 && cli.out.trim() === '1\tAlpha', cli);
const say = spawnSync(process.execPath, [path.join(HERE, 'chippy-ctl.mjs'), 'say', 'Node tests done!'], { encoding: 'utf8' });
check('say via CLI', say.status === 0, say.stderr);

console.log(`${passed} passed, ${failed} failed`);
process.exitCode = failed ? 1 : 0;
