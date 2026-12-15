#!/usr/bin/env python3
"""test_chippy.py - end-to-end test of Chippy's control pipe, chippy-ctl.py, chippy-mcp.py and
chippyc.exe. Needs a running Chippy (or pass --launch). A small "robot" answers the balloons
the way a person would (arrow keys + Enter, typing + Search) through window messages.

    python test_chippy.py [--launch]
"""
import ctypes
import importlib.util
import json
import os
import subprocess
import sys
import threading
import time
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("chippy_ctl", os.path.join(HERE, "chippy-ctl.py"))
ctl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ctl)

u32 = ctypes.windll.user32
u32.FindWindowW.restype = wintypes.HWND
u32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
u32.FindWindowExW.restype = wintypes.HWND
u32.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
u32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
u32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPCWSTR]
u32.IsWindowVisible.argtypes = [wintypes.HWND]
VK = {"DOWN": 0x28, "UP": 0x26, "RETURN": 0x0D, "ESCAPE": 0x1B}
WM_KEYDOWN, WM_SETTEXT, BM_CLICK = 0x0100, 0x000C, 0x00F5


def wait_visible(cls, timeout=10):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        h = u32.FindWindowW(cls, None)
        if h and u32.IsWindowVisible(h):
            return h
        time.sleep(0.1)
    raise AssertionError(f"{cls} never showed up")


def robot(keys=(), text=None, cls="ChippyChooseBalloon", delay=0.8):
    """press keys on the balloon (and/or type into its box and click Search) from another thread"""
    def run():
        h = wait_visible(cls)
        time.sleep(delay)
        if text is not None:
            edit = u32.FindWindowExW(h, None, "EDIT", None)
            u32.SendMessageW(edit, WM_SETTEXT, 0, text)
            if cls == "ChippyAskBalloon":
                u32.PostMessageW(u32.FindWindowExW(h, None, "BUTTON", "&Search"), BM_CLICK, 0, 0)
        for k in keys:
            u32.PostMessageW(h, WM_KEYDOWN, VK[k], 0)
            time.sleep(0.2)
    t = threading.Thread(target=run, daemon=True)
    t.start()
    return t


def clicker(n, cls="ChippySayBalloon"):
    """click a balloon n times, ~1 s apart (the speech balloon: reveal / turn the page / close)"""
    def run():
        h = wait_visible(cls)
        for _ in range(n):
            time.sleep(1.0)
            u32.PostMessageW(h, 0x0201, 0, 0)          # WM_LBUTTONDOWN
    threading.Thread(target=run, daemon=True).start()


def tip_robot(tick):
    def run():
        h = wait_visible("ChippyTipBalloon")
        time.sleep(0.8)
        if tick:
            u32.SendMessageW(u32.FindWindowExW(h, None, "BUTTON", "&Don't show me this tip again"), BM_CLICK, 0, None)
        u32.PostMessageW(u32.FindWindowExW(h, None, "BUTTON", "OK"), BM_CLICK, 0, 0)
    threading.Thread(target=run, daemon=True).start()


raw = ctypes.WinDLL("user32")          # untyped-args twin of u32, for LPARAM-style calls
raw.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
raw.SendMessageW.restype = wintypes.LPARAM


def huge_edit():
    return u32.FindWindowExW(u32.FindWindowW("ChippyHugeBalloon", None), None, "EDIT", None)


def huge_text():
    e = huge_edit()
    n = raw.SendMessageW(e, 0x000E, 0, 0)               # WM_GETTEXTLENGTH
    buf = ctypes.create_unicode_buffer(n + 1)
    raw.SendMessageW(e, 0x000D, n + 1, ctypes.addressof(buf))   # WM_GETTEXT
    return buf.value


def huge_copy_all():
    e = huge_edit()
    raw.SendMessageW(e, 0x00B1, 0, -1)                  # EM_SETSEL all
    raw.SendMessageW(e, 0x0301, 0, 0)                   # WM_COPY
    time.sleep(0.2)
    out = subprocess.run(["powershell", "-NoProfile", "-Command", "Get-Clipboard -Raw"],
                         capture_output=True, text=True, encoding="utf-8").stdout
    return out


passed = failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print(f"  ok   {name}")
    else:
        failed += 1
        print(f"  FAIL {name} {detail}")


def main():
    if "--launch" in sys.argv:
        ctl.launch()
    print("pipe, via chippy-ctl.py's client:")
    c = ctl.Chippy()
    st = c.call("status")
    check("status lists animations", st["ok"] and "Wave" in st["result"]["animations"], st)
    check("animate Wave", c.call("animate", name="Wave")["ok"])
    check("animate unknown is refused", not c.call("animate", name="Nope")["ok"])
    check("say (wait=false)", c.call("say", text="Testing the pipe. Olá!", wait=False)["result"].get("shown") is True)
    time.sleep(1.5)

    watcher = ctl.Chippy()
    watcher.call("subscribe", events=["choice", "dismissed", "search"])
    robot(["DOWN", "RETURN"])
    r = c.call("choose", question="Pick one", options=["First", "Second"])["result"]
    check("choose -> first option by keys", r == {"index": 1, "text": "First"}, r)
    ev = watcher.next_event(3)
    check("choice event", ev and ev.get("event") == "choice" and ev.get("index") == 1, ev)

    robot(["ESCAPE"])
    r = c.call("choose", question="Dismiss me", options=["A", "B"])["result"]
    check("choose dismissed -> 0", r["index"] == 0, r)
    ev = watcher.next_event(3)
    check("dismissed event", ev and ev.get("event") == "dismissed", ev)

    r = c.call("choose", question="Timing out", options=["A"], timeout=1)["result"]
    check("choose timeout -> 0", r["index"] == 0, r)
    watcher.next_event(1)

    robot(["RETURN"], text="typed answer")          # Enter in the box = the first option
    r = c.call("choose", question="With a box", options=["Use it", "Ignore"], input=True)["result"]
    check("choose with input", r == {"index": 1, "text": "Use it", "input": "typed answer"}, r)
    watcher.next_event(1)

    robot(text="drill hole", cls="ChippyAskBalloon")
    r = c.call("ask", prompt="What are you looking for?")["result"]
    check("ask -> typed text", r == {"text": "drill hole"}, r)
    ev = watcher.next_event(3)
    check("search event", ev and ev.get("event") == "search" and ev.get("text") == "drill hole", ev)
    watcher.close()

    pos = c.call("status")["result"]["position"]
    m = c.call("move", x=pos["x"] - 50, y=pos["y"])["result"]
    check("move", m["x"] == pos["x"] - 50, m)
    cr = c.call("corner")["result"]
    check("corner (bottom-right)", abs(cr["x"] - pos["x"]) < 40 and abs(cr["y"] - pos["y"]) < 40, (cr, pos))
    ch = c.call("character")["result"]
    check("character lists itself", ch["character"] in [x["name"] for x in ch["characters"]], ch)
    others = [x for x in ch["characters"] if x["name"] != ch["character"]]
    if others:   # switch to another character and back: the bottom-right corner stays put
        st0 = c.call("status")["result"]["position"]
        sw = c.call("character", name=others[0]["name"])["result"]
        st1 = c.call("status")["result"]
        check("character switch", sw["character"] == others[0]["name"] == st1["character"], sw)
        p1 = st1["position"]
        check("switch keeps the corner", abs(p1["x"] + p1["w"] - st0["x"] - st0["w"]) <= 1 and abs(p1["y"] + p1["h"] - st0["y"] - st0["h"]) <= 1, (st0, p1))
        check("character switch back", c.call("character", name=ch["character"])["result"]["character"] == ch["character"])
    check("unknown character is refused", c.call("character", name="no-such-character")["ok"] is False)
    check("idle lively", c.call("idle", mode="lively")["result"] == {"idle": "lively"})
    check("idle normal", c.call("idle", mode="normal")["result"] == {"idle": "normal"})
    check("stop", c.call("stop")["ok"])
    c.f.write(b"this is not json\n")
    bad = c._line()
    check("bad JSON is refused", bad.get("ok") is False and bad.get("id") is None, bad)
    c.close()

    print("paging, tips, huge balloon:")
    c = ctl.Chippy()
    w2 = ctl.Chippy()
    w2.call("subscribe", events=["said", "tip"])
    clicker(5)                     # a person clicking through the pages
    r = c.call("say", text="This is a long speech that cannot fit in Clippit's two-line balloon, so it is shown "
                           "a balloonful at a time and turned on a click or after a pause.")["result"]
    check("say pages, replies after the last one", r.get("pages", 0) >= 3 and r.get("how") in ("clicked", "done"), r)
    ev = w2.next_event(3)
    check("said event", ev and ev.get("event") == "said" and ev.get("pages") == r.get("pages"), ev)

    tid = f"test-{int(time.time())}"
    tip_robot(tick=True)
    r = c.call("tip", text="Did you know? You can drag me.", tip_id=tid, title="Tip")["result"]
    check("tip -> OK with the box ticked", r.get("closed") == "ok" and r.get("dont_show") is True, r)
    ev = w2.next_event(3)
    check("tip event", ev and ev.get("event") == "tip" and ev.get("tip_id") == tid, ev)
    r = c.call("tip", text="again", tip_id=tid)["result"]
    check("ticked tip id is suppressed", r == {"shown": False, "suppressed": True}, r)
    ini = os.path.join(os.environ["APPDATA"], "chippy", "chippy.ini")
    ctypes.windll.kernel32.WritePrivateProfileStringW("tips", tid, None, ini)      # tidy up
    w2.close()

    r = c.call("say", text="first line\n", mode="huge", mono=True)["result"]
    check("huge say", r.get("mode") == "huge" and r.get("length") > 0, r)
    for i in range(3):
        r = c.call("stream", text=f"chunk {i}\n")["result"]
    st = c.call("status")["result"]
    check("stream appends", st["balloon"] == "huge" and st["huge_length"] == r["length"], (st["balloon"], st["huge_length"], r))
    text = huge_text()
    check("huge text arrived (CRLF lines)", text == "first line\r\nchunk 0\r\nchunk 1\r\nchunk 2\r\n", repr(text))
    norm = lambda t: t.replace("\r\n", "\n").rstrip("\n")   # Get-Clipboard re-ends lines
    clip = huge_copy_all()
    check("copy to clipboard", norm(clip) == norm(text), repr(clip))
    r = c.call("balloon", cols=80, rows=20, mono=False)["result"]
    check("balloon settings", r["cols"] == 80 and r["rows"] == 20 and r["mono"] is False, r)
    c.call("balloon", cols=100, rows=30, mono=True)
    check("close", c.call("close")["ok"] and c.call("status")["result"]["balloon"] == "none")
    c.close()

    print("line language (run_script):")
    robot(["DOWN", "DOWN", "RETURN"])
    lines, ok = ctl.run_script('animate GetAttention\nsay "A script!"\nwait 1\n'
                               'choose "Would you like help?" "Search the archive" "No thanks"\nstatus')
    check("script ran", ok and len(lines) == 5, lines)
    check("script choose", json.loads(lines[3][3:])["index"] == 2, lines[3])
    lines, ok = ctl.run_script("animate Wave\nfrobnicate\nsay never")
    check("script stops at the first error", not ok and len(lines) == 2 and lines[1].startswith("error"), lines)

    print("MCP (chippy-mcp.py over stdio):")
    p = subprocess.Popen([sys.executable, "-I", os.path.join(HERE, "chippy-mcp.py")], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, text=True, encoding="utf-8")

    def rpc(mid, method, params=None):
        p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": mid, "method": method, "params": params or {}}) + "\n")
        p.stdin.flush()
        return json.loads(p.stdout.readline())
    init = rpc(1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "0"}})
    check("initialize", init["result"]["serverInfo"]["name"] == "chippy", init)
    p.stdin.write(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n")
    tools = rpc(2, "tools/list")["result"]["tools"]
    check("one tool: chippy", [t["name"] for t in tools] == ["chippy"], tools)
    robot(["DOWN", "RETURN"])
    res = rpc(3, "tools/call", {"name": "chippy", "arguments": {"script": 'say "Hi from MCP"\nchoose "MCP asks" "Yes" "No"'}})["result"]
    text = res["content"][0]["text"]
    check("tools/call runs the script", not res["isError"] and '"index": 1' in text, text)
    res = rpc(4, "tools/call", {"name": "chippy", "arguments": {"script": "animate Nope"}})["result"]
    check("tools/call reports errors", res["isError"], res)
    p.stdin.close()
    p.wait(5)

    print("command line (chippyc.exe --choose):")
    robot(["DOWN", "DOWN", "RETURN"])
    cp = subprocess.run([os.path.join(HERE, "out", "chippyc.exe"), "--choose", "From the exe", "One", "Two"],
                        capture_output=True, text=True, encoding="utf-8", timeout=30)
    check("chippyc --choose prints and exits with the index", cp.returncode == 2 and cp.stdout.strip() == "2\tTwo",
          (cp.returncode, cp.stdout))
    cp = subprocess.run([sys.executable, "-I", os.path.join(HERE, "chippy-ctl.py"), "say", "All tests done!"],
                        capture_output=True, text=True, timeout=30)
    check("chippy-ctl.py say", cp.returncode == 0, cp.stderr)

    print(f"{passed} passed, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
