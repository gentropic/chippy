#!/usr/bin/env node
// chippy-mcp.mjs - MCP server (stdio, newline-delimited JSON-RPC 2.0, no SDK) with one tool,
// `chippy(script)`: runs the chippy-ctl line language against the running Chippy.
// Register:  claude mcp add chippy -- node C:\path\to\chippy-mcp.mjs
import readline from 'node:readline';
import { runScript } from './chippy-ctl.mjs';

export const TOOL = {
  name: 'chippy',
  description:
    "Drive Chippy, the Office Assistant on the user's Windows desktop. `script`: one command per line, " +
    "shell-style quoting, optional key=value fields. In texts, \\n is a line break.\n" +
    "status — character, animations, idle mode, position, balloon\n" +
    "say TEXT [animation=NAME] [wait=false] — speech balloon, a page at a time; waits until read\n" +
    "say TEXT mode=huge [mono=false] [append=true] · stream TEXT — the huge scrollable balloon for long output\n" +
    "tip TEXT [id=ID] [title=T] — light-bulb tip, waits for OK: {dont_show}; ticked ids never show again\n" +
    "balloon [mode=classic|huge] [cols=N] [rows=N] [mono=bool] [lines=N] · close — settings · close balloons\n" +
    "choose QUESTION OPTION... [input=true] [timeout=S] [cancel=false] — waits for the user's pick: {index,text,input?}; index 0 = dismissed/Cancel/timeout\n" +
    "ask [PROMPT] — search balloon; waits for the typed {text} (null if dismissed)\n" +
    "animate NAME | stop — e.g. GetAttention, Wave, Congratulate, Searching, Thinking, Explain\n" +
    "idle off|normal|lively · move X Y · corner [bottom-right|bottom-left|top-right|top-left] · hide · show\n" +
    "event [SECONDS] [EVENT...] — wait for clicked/search/choice/dismissed/animation_done\n" +
    "wait SECONDS · launch — start Chippy if none is running\n" +
    "Returns one line per command (ok {json} / error msg); stops at the first error.",
  inputSchema: {
    type: 'object',
    properties: { script: { type: 'string', description: 'commands, one per line' } },
    required: ['script'],
  },
};

const send = msg => process.stdout.write(JSON.stringify(msg) + '\n');

async function handle(msg) {
  const { id, method, params } = msg;
  const reply = result => id !== undefined && send({ jsonrpc: '2.0', id, result });
  const fail = (code, message) => id !== undefined && send({ jsonrpc: '2.0', id, error: { code, message } });
  switch (method) {
    case 'initialize':
      return reply({
        protocolVersion: params?.protocolVersion ?? '2025-06-18',
        capabilities: { tools: {} },
        serverInfo: { name: 'chippy', version: '0.2' },
      });
    case 'ping': return reply({});
    case 'tools/list': return reply({ tools: [TOOL] });
    case 'tools/call': {
      if (params?.name !== 'chippy') return fail(-32602, `unknown tool ${params?.name}`);
      const script = String(params?.arguments?.script ?? '');
      const r = await runScript(script);
      return reply({ content: [{ type: 'text', text: r.lines.join('\n') || 'ok (nothing to run)' }], isError: !r.ok });
    }
    default:
      if (method?.startsWith('notifications/')) return;
      return fail(-32601, `method not found: ${method}`);
  }
}

readline.createInterface({ input: process.stdin }).on('line', line => {
  if (!line.trim()) return;
  let msg;
  try { msg = JSON.parse(line); } catch { return send({ jsonrpc: '2.0', id: null, error: { code: -32700, message: 'parse error' } }); }
  handle(msg).catch(e => msg.id !== undefined && send({ jsonrpc: '2.0', id: msg.id, error: { code: -32603, message: String(e?.message ?? e) } }));
});
