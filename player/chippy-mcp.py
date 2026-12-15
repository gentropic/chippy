#!/usr/bin/env python3
"""chippy-mcp.py - MCP server (stdio, newline-delimited JSON-RPC 2.0, stdlib only) with one tool,
`chippy(script)`: runs the chippy-ctl line language against the running Chippy.

Shares the parser and pipe client with chippy-ctl.py (loaded from the same folder).
Register:  claude mcp add chippy -- python C:\\path\\to\\chippy-mcp.py
"""
import importlib.util
import json
import os
import sys
import threading

_spec = importlib.util.spec_from_file_location(
    "chippy_ctl", os.path.join(os.path.dirname(os.path.abspath(__file__)), "chippy-ctl.py"))
ctl = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ctl)

TOOL = {
    "name": "chippy",
    "description": (
        "Drive Chippy, the Office Assistant on the user's Windows desktop. `script`: one command per line, "
        "shell-style quoting, optional key=value fields. In texts, \\n is a line break.\n"
        "status — character, animations, idle mode, position, balloon\n"
        "say TEXT [animation=NAME] [wait=false] — speech balloon, a page at a time; waits until read\n"
        "say TEXT mode=huge [mono=false] [append=true] · stream TEXT — the huge scrollable balloon for long output\n"
        "tip TEXT [id=ID] [title=T] — light-bulb tip, waits for OK: {dont_show}; ticked ids never show again\n"
        "balloon [mode=classic|huge] [cols=N] [rows=N] [mono=bool] [lines=N] · close — settings · close balloons\n"
        "choose QUESTION OPTION... [input=true] [timeout=S] [cancel=false] — waits for the user's pick: "
        "{index,text,input?}; index 0 = dismissed/Cancel/timeout\n"
        "ask [PROMPT] — search balloon; waits for the typed {text} (null if dismissed)\n"
        "animate NAME | stop — e.g. GetAttention, Wave, Congratulate, Searching, Thinking, Explain\n"
        "idle off|normal|lively · move X Y · corner [bottom-right|bottom-left|top-right|top-left] · hide · show\n"
        "event [SECONDS] [EVENT...] — wait for clicked/search/choice/dismissed/animation_done\n"
        "wait SECONDS · launch — start Chippy if none is running\n"
        "Returns one line per command (ok {json} / error msg); stops at the first error."),
    "inputSchema": {
        "type": "object",
        "properties": {"script": {"type": "string", "description": "commands, one per line"}},
        "required": ["script"],
    },
}

_out = threading.Lock()


def send(msg):
    data = json.dumps(msg, ensure_ascii=False) + "\n"
    with _out:
        sys.stdout.write(data)
        sys.stdout.flush()


def call_tool(mid, params):
    try:
        if params.get("name") != "chippy":
            send({"jsonrpc": "2.0", "id": mid, "error": {"code": -32602, "message": f"unknown tool {params.get('name')}"}})
            return
        script = str((params.get("arguments") or {}).get("script", ""))
        lines, ok = ctl.run_script(script)
        send({"jsonrpc": "2.0", "id": mid, "result": {
            "content": [{"type": "text", "text": "\n".join(lines) or "ok (nothing to run)"}], "isError": not ok}})
    except Exception as e:  # noqa: BLE001 - report, never die
        send({"jsonrpc": "2.0", "id": mid, "error": {"code": -32603, "message": str(e)}})


def main():
    sys.stdin.reconfigure(encoding="utf-8")
    sys.stdout.reconfigure(encoding="utf-8")
    for line in sys.stdin:
        if not line.strip():
            continue
        try:
            msg = json.loads(line)
        except ValueError:
            send({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "parse error"}})
            continue
        mid, method, params = msg.get("id"), msg.get("method"), msg.get("params") or {}
        if method == "initialize":
            send({"jsonrpc": "2.0", "id": mid, "result": {
                "protocolVersion": params.get("protocolVersion", "2025-06-18"),
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "chippy", "version": "0.2"}}})
        elif method == "ping":
            send({"jsonrpc": "2.0", "id": mid, "result": {}})
        elif method == "tools/list":
            send({"jsonrpc": "2.0", "id": mid, "result": {"tools": [TOOL]}})
        elif method == "tools/call":
            # a choose/ask blocks until the person answers: run it off the reader thread
            threading.Thread(target=call_tool, args=(mid, params), daemon=True).start()
        elif method and method.startswith("notifications/"):
            pass
        elif mid is not None:
            send({"jsonrpc": "2.0", "id": mid, "error": {"code": -32601, "message": f"method not found: {method}"}})


if __name__ == "__main__":
    main()
