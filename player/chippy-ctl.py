#!/usr/bin/env python3
"""chippy-ctl - drive a running Chippy through its control pipe (stdlib only).

    chippy-ctl [--pid N] [--launch] COMMAND [ARGS...]     one command
    chippy-ctl [--pid N] [--launch] run FILE|-            a script, one command per line
    chippy-ctl [--pid N] --events [EVENT...]              stream events (one JSON line each)

Commands (the same line language in scripts and in chippy-mcp's `chippy` tool; shell-style
quoting; `key=value` sets an optional field; `#` starts a comment):

    status                                  character, animations, idle mode, position, balloon
    say TEXT [animation=NAME] [wait=false]  speech balloon, a page (2 lines) at a time; waits for the end
    say TEXT mode=huge [mono=false] [append=true]   the huge scrollable balloon ("code mode")
    stream TEXT                             append to the huge balloon (for streaming output)
    tip TEXT [id=ID] [title=TITLE]          light-bulb tip; waits for OK: {dont_show, ...}
    balloon [mode=classic|huge] [cols=N] [rows=N] [mono=true|false] [lines=N]   balloon settings
    close                                   close any balloon
    choose QUESTION OPTION... [input=true] [timeout=S] [cancel=false]
                                            waits for the pick: {index, text, input?}; 0 = none
    ask [PROMPT]                            search balloon; waits for {text} (null if dismissed)
    animate NAME | stop                     play an animation | back to the rest pose
    idle off|normal|lively                  idle animations
    move X Y | corner [bottom-right|bottom-left|top-right|top-left]
    character [NAME|PATH]                   switch character (no argument: the current one + the list)
    hide | show | quit
    subscribe [EVENT...]                    clicked search choice dismissed animation_done
    event [SECONDS] [EVENT...]              wait for the next event (default 30 s)
    wait SECONDS                            pause
    launch                                  start chippy.exe if none is running

Output: one line per command, `ok {json}` or `error message`; a script stops at the first error.
Single commands print just the JSON result; `choose` prints "index<TAB>text" and exits with the
index. Exit status: 101 a command was refused, 102 no Chippy reachable.
"""
import json
import os
import shlex
import subprocess
import sys
import time

PIPE_DIR = "\\\\.\\pipe\\"
EVENTS = ["clicked", "search", "choice", "dismissed", "animation_done"]
HERE = os.path.dirname(os.path.abspath(__file__))


class Unreachable(Exception):
    pass


def find_pipes():
    try:
        names = os.listdir(PIPE_DIR)
    except OSError:
        names = []
    return sorted(n for n in names if n.startswith("chippy-") and n[7:].isdigit())


class Chippy:
    """One connection to \\\\.\\pipe\\chippy-<pid>. Requests and replies are JSON lines."""

    def __init__(self, pid=None):
        names = [f"chippy-{pid}"] if pid else find_pipes()
        self.f = None
        for n in names:
            try:
                self.f = open(PIPE_DIR + n, "r+b", buffering=0)
                self.pipe = PIPE_DIR + n
                break
            except OSError:
                continue
        if not self.f:
            raise Unreachable("no Chippy is running (start chippy.exe, or use --launch)")
        self.buf = b""
        self.next_id = 0
        self.events = []

    def close(self):
        if self.f:
            self.f.close()
            self.f = None

    def _line(self):
        while b"\n" not in self.buf:
            chunk = self.f.read(65536)
            if not chunk:
                raise Unreachable("Chippy closed the pipe")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return json.loads(line.decode("utf-8"))

    def call(self, cmd, **fields):
        self.next_id += 1
        req = {"id": self.next_id, "cmd": cmd, **fields}
        self.f.write((json.dumps(req, ensure_ascii=False) + "\n").encode("utf-8"))
        while True:
            msg = self._line()
            if "id" not in msg:
                self.events.append(msg)
                continue
            if msg.get("id") == self.next_id:
                return msg

    def next_event(self, timeout):
        """Wait for an event (needs a subscribe first). Blocking read: the pipe has no timeout,
        so a watchdog thread closes nothing - we poll with PeekNamedPipe instead."""
        if self.events:
            return self.events.pop(0)
        import ctypes
        import msvcrt
        handle = msvcrt.get_osfhandle(self.f.fileno())
        avail = ctypes.c_ulong()
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if b"\n" in self.buf:
                break
            ok = ctypes.windll.kernel32.PeekNamedPipe(handle, None, 0, None, ctypes.byref(avail), None)
            if not ok:
                raise Unreachable("Chippy closed the pipe")
            if avail.value:
                self.buf += self.f.read(avail.value)
                continue
            time.sleep(0.05)
        if b"\n" not in self.buf:
            return None
        msg = self._line()
        return msg if "id" not in msg else None


def launch(wait=15.0):
    if find_pipes():
        return False
    exe = os.environ.get("CHIPPY_EXE") or os.path.join(HERE, "out", "chippy.exe")
    if not os.path.exists(exe):
        raise Unreachable(f"chippy.exe not found at {exe} (set CHIPPY_EXE)")
    subprocess.Popen([exe, "--new"], close_fds=True, creationflags=0x00000008)  # DETACHED_PROCESS
    end = time.monotonic() + wait
    while time.monotonic() < end:
        if find_pipes():
            time.sleep(0.3)
            return True
        time.sleep(0.15)
    raise Unreachable("chippy.exe started but its pipe never appeared")


# ---------------------------------------------------------------- the line language
# command -> (positional field names, the last one swallows the rest as a list?, known optional fields)
GRAMMAR = {
    "status": ([], None, []), "hello": ([], None, []),
    "say": (["text"], None, ["animation", "mode", "mono", "append", "wait"]),
    "stream": (["text"], None, []),
    "tip": (["text"], None, ["id", "title"]),
    "balloon": ([], None, ["mode", "cols", "rows", "mono", "lines"]),
    "close": ([], None, []),
    "choose": (["question"], "options", ["input", "timeout", "cancel"]),
    "ask": (["prompt"], None, []),
    "animate": (["name"], None, []),
    "stop": ([], None, []),
    "idle": (["mode"], None, []),
    "move": (["x", "y"], None, []),
    "corner": (["where"], None, []),
    "character": (["name"], None, []),
    "hide": ([], None, []), "show": ([], None, []), "quit": ([], None, []),
    "subscribe": ([], "events", []),
    # client-side
    "event": (["seconds"], "events", []),
    "wait": (["seconds"], None, []),
    "launch": ([], None, []),
}


def _value(s):
    try:
        return json.loads(s)
    except ValueError:
        return s


def parse_tokens(tokens):
    """['choose', 'Q', 'A', 'B', 'timeout=10'] -> ('choose', {'question': 'Q', 'options': ['A','B'], 'timeout': 10})"""
    if not tokens:
        raise ValueError("empty command")
    cmd, args = tokens[0].lower(), tokens[1:]
    if cmd not in GRAMMAR:
        raise ValueError(f"unknown command {cmd!r} (known: {', '.join(GRAMMAR)})")
    pos, rest, opts = GRAMMAR[cmd]
    fields, positional = {}, []
    for a in args:
        k, eq, v = a.partition("=")
        if eq and k in opts:
            fields[k] = _value(v)
        else:
            positional.append(a)
    for name in pos:
        if positional:
            v = positional.pop(0)
            fields[name] = _value(v) if name in ("x", "y", "seconds") else v
    if rest:
        if positional or rest == "options":
            fields[rest] = positional
            positional = []
    if positional:
        raise ValueError(f"{cmd}: unexpected {' '.join(positional)!r}")
    if cmd in ("say", "stream", "tip") and "text" not in fields:
        raise ValueError(f"{cmd} needs TEXT")
    if cmd == "stream" or (cmd == "say" and fields.get("mode") == "huge"):
        fields["text"] = fields["text"].replace("\\n", "\n")     # scripts can't hold real newlines
    if "id" in fields:                       # the pipe's own "id" is the request id
        fields["tip_id"] = str(fields.pop("id"))
    if cmd == "choose" and (not fields.get("question") or not fields.get("options")):
        raise ValueError("choose needs QUESTION and at least one OPTION")
    if cmd in ("animate", "idle") and len(fields) < 1:
        raise ValueError(f"{cmd} needs an argument")
    if cmd == "move" and ("x" not in fields or "y" not in fields):
        raise ValueError("move needs X Y")
    return cmd, fields


def parse_line(line):
    line = line.strip()
    if not line or line.startswith("#"):
        return None
    return parse_tokens(shlex.split(line, comments=True, posix=True))


class Session:
    """Runs parsed commands; connects lazily so `launch` can come first."""

    def __init__(self, pid=None):
        self.pid = pid
        self.c = None

    def conn(self):
        if not self.c:
            self.c = Chippy(self.pid)
        return self.c

    def close(self):
        if self.c:
            self.c.close()

    def run(self, cmd, fields):
        """-> (ok, result dict or error text)"""
        if cmd == "wait":
            time.sleep(float(fields.get("seconds", 1)))
            return True, {}
        if cmd == "launch":
            return True, {"launched": launch()}
        if cmd == "event":
            c = self.conn()
            evs = fields.get("events") or EVENTS
            r = c.call("subscribe", events=evs)
            if not r.get("ok"):
                return False, r.get("error")
            ev = c.next_event(float(fields.get("seconds", 30)))
            return True, ev or {"event": None, "timeout": True}
        r = self.conn().call(cmd, **fields)
        return (True, r.get("result", {})) if r.get("ok") else (False, r.get("error", "refused"))


def run_script(text, pid=None):
    """Run a script in the line language; returns (lines, all_ok). Stops at the first error."""
    out, s = [], Session(pid)
    try:
        for n, line in enumerate(text.splitlines(), 1):
            try:
                parsed = parse_line(line)
            except ValueError as e:
                out.append(f"error line {n}: {e}")
                return out, False
            if not parsed:
                continue
            try:
                ok, res = s.run(*parsed)
            except Unreachable as e:
                out.append(f"error {e}")
                return out, False
            if ok:
                out.append("ok " + json.dumps(res, ensure_ascii=False))
            else:
                out.append(f"error {res}")
                return out, False
        return out, True
    finally:
        s.close()


def main(argv):
    pid, want_launch, events_mode = None, False, False
    while argv and argv[0].startswith("--"):
        a = argv.pop(0)
        if a == "--pid":
            pid = int(argv.pop(0))
        elif a == "--launch":
            want_launch = True
        elif a == "--events":
            events_mode = True
        elif a in ("--help", "-h"):
            print(__doc__)
            return 0
        else:
            print(f"unknown option {a}", file=sys.stderr)
            return 101
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    try:
        if want_launch:
            launch()
        if events_mode:
            c = Chippy(pid)
            r = c.call("subscribe", events=argv or EVENTS)
            print(json.dumps(r), flush=True)
            while True:
                ev = c.next_event(3600)
                if ev:
                    print(json.dumps(ev, ensure_ascii=False), flush=True)
        if not argv:
            print(__doc__)
            return 0
        if argv[0] == "run":
            src = argv[1] if len(argv) > 1 else "-"
            text = sys.stdin.read() if src == "-" else open(src, encoding="utf-8").read()
            lines, ok = run_script(text, pid)
            print("\n".join(lines))
            return 0 if ok else (102 if lines and "no Chippy" in lines[-1] else 101)
        cmd, fields = parse_tokens(argv)
        s = Session(pid)
        try:
            ok, res = s.run(cmd, fields)
        finally:
            s.close()
        if not ok:
            print(f"error {res}", file=sys.stderr)
            return 101
        if cmd == "choose":
            line = f"{res.get('index', 0)}\t{res.get('text', '')}"
            if "input" in res:
                line += f"\t{res['input']}"
            print(line)
            return int(res.get("index", 0))
        print(json.dumps(res, ensure_ascii=False))
        return 0
    except ValueError as e:
        print(f"error {e}", file=sys.stderr)
        return 101
    except Unreachable as e:
        print(f"error {e}", file=sys.stderr)
        return 102
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
