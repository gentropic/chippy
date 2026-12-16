# chippy: a native Win32 desktop-assistant player

A desk assistant on a modern Windows desktop: our own characters (Chip the rock hammer, Mr Variogram) or
Microsoft Agent 2.0 characters converted from `.ACS` files you already have, with no Agent runtime, and drivable
by scripts and agents through a control pipe. Plain C against Win32, one file, no dependencies.
Not affiliated with Microsoft; no Microsoft characters, art or sounds are included.

| file | what |
|---|---|
| `acs2sheet.py` | parses an `.ACS` (stdlib Python) into a sprite atlas + manifests + sounds |
| `chippy.c`, `build.cmd` | the player (plain C, Win32 + GDI + winmm): `out\chippy.exe`, plus `out\chippyc.exe`, the same program as a console app |
| `chippy-ctl.py` / `chippy-ctl.mjs` | pipe clients + CLIs (Python stdlib / Node 18+, no deps), one line language |
| `chippy-mcp.py` / `chippy-mcp.mjs` | MCP servers (stdio, hand-written JSON-RPC, no SDK) with one tool, `chippy(script)` |
| `test_chippy.py` / `test_chippy.mjs` | end-to-end tests: pipe, line language, MCP, CLI |

The extracted artwork and sounds are Microsoft's: they live only in `out/` (gitignored). Bring your
own `.ACS` (e.g. from an Office 97/2000/XP CD: `CLIPPIT.ACS`, `ROCKY.ACS`, `F1.ACS`, `OFFCAT.ACS`,
`MNATURE.ACS`, `LOGO.ACS`, `DOT.ACS` — all seven convert).

## Run

```bat
:: 1. build (MSVC x64, calls vcvars64 itself) -> out\chippy.exe + out\chippyc.exe
build.cmd

:: 2. characters: unzip a character from the Releases page into its folder (chip\out\, variogram\out\),
::    or build one yourself (see ..\chip\README.md), or convert an Agent .ACS file you own:
uv run --with pillow acs2sheet.py path\to\CHARACTER.ACS      :: writes out\<name>\{<name>.pak,.txt,sounds\*.wav}
::    optional: --frames Wave,GetAttention  dumps those animations' frames as PNGs to eyeball

:: 3. run
out\chippy.exe                              :: Show, then rest + idle animations
out\chippy.exe GetAttention                 :: Show, then play an animation
out\chippy.exe --say "It looks like you're looking for a drill hole. Would you like help?"
out\chippy.exe --ask --search-dir C:\data   :: search balloon matching file names under C:\data
out\chippy.exe --char out\rocky\rocky.txt --scale 2 --mute --idle lively
```

With no `--char` and nothing remembered, `chippy.exe` takes the first character it discovers (see Characters).
To hand it to someone: copy `chippy.exe` (+ `chippyc.exe`) and a character folder (`chip\` with `chip.txt`,
`chip.pak`, `sounds\`) side by side.

**Controls:** drag to move · **click** = "What would you like to do?" · **right-click** = menu
(*What would you like to do?*, *Say something* (canned lines), *Animate* → any animation by name,
*Do something!*, *Character* (switch, or *Other...* to open a manifest), *Idle animations*
Off/Normal/Lively, *Size* 1x–4x, *Mute*, *Quit*) · **Space** = random animation · **1–4** = size ·
**M** = mute · **C** = next character · **Esc** = Hide animation and quit. Only opaque
pixels are clickable. Default size follows the screen DPI (2x at 175 %). Menu choices (idle mode,
size, mute) persist in `%APPDATA%\chippy\chippy.ini`; command-line flags override them for that run.

## Characters

One player, any character: right-click → **Character** switches at runtime (or **C** cycles). The window
keeps its bottom-right corner and resizes to the new character's frames. Idle mode, size and any open
balloons carry over; a speech balloon is interrupted. The player knows:

- every manifest one folder below the exe (`out\clippit\clippit.txt`, `out\rocky\rocky.txt`, ...);
- sibling projects' exports, `<exe>\..\..\<project>\out\*.txt`. That picks up
  [Chip](../chip/README.md), our own geologist's assistant, once you've exported him;
- anything opened with `--char` or *Other...*.

**Hi-dpi (`@2x`) sets.** A character can ship a second, double-resolution set beside the first:
`chip.txt` + `chip@2x.txt`. The @2x manifest says `DENSITY 2`. At sizes 2× and 4× the player loads the @2x set and
draws it 1:1 or doubled; at 1× and 3× it uses the normal set. Changing the size reloads the right set and keeps
the bottom-right corner in place. The @2x files are variants, not characters, so they don't appear in the menu.
Players without this support ignore the `DENSITY` line.

**Sprites: `.pak`.** Beside each manifest sits `<name>.pak`: a small index plus one PNG per unique sprite (format in
`../agentkit/spak.py`). The player keeps only the index in memory and decodes the sprite on screen with WIC, Windows'
built-in image decoder, straight to premultiplied BGRA. That's well under a millisecond per frame, about 4 MB of the
player's own memory, and near-instant character and size switches. It is 10-30x smaller than the old 32-bit BMP
atlas: Mr Variogram is 15 MB (61 MB @2x, was 705 MB), Chip 19 MB (66 MB), Clippit 5.5 MB. The file is opened with
full sharing and the packer replaces it with a POSIX-semantics rename, so repacking a loaded character just works;
the player keeps its old copy until the next load. A `.bmp` atlas still works when there's no `.pak` (memory-mapped;
locked while loaded). `uv run --with pillow ../agentkit/spak.py <atlas.bmp>` converts one.

Menu, key and pipe changes save only the setting that changed. A run's `--mute`, `--idle` or `--scale` is never
written to `chippy.ini` by changing something else.

The last character used and the known list persist in `chippy.ini`. `--char` still wins for that run.
A manifest counts when its first line is `CHAR` and its `.pak` (or `.bmp`) sprites sit beside it. An optional `NAME` line gives the character's display name (`NAME Mr Variogram`); otherwise it's the file name, capitalised.

## Mr Variogram's fit mode: fit a variogram by hand

Mr Variogram's body is a variogram model, so he can fit one. Hand Chippy an experimental variogram and the window
turns into the fit: the window grows (its bottom-right corner stays put), Mr Variogram is drawn live with Direct3D 11
instead of from his sprites, the lags are his blue dots, and he starts autofitted. You drag him until the fit looks
right and submit; the window goes back to the character and the result comes back as JSON.

```bat
chippyc.exe --send "{\"cmd\":\"fit\",\"csv\":\"C:\\data\\cu.var.csv\",\"structures\":2}"
```

or, from an agent, the MCP tool's `{"cmd": "fit", "csv": "C:\\data\\cu.var.csv", "structures": 2}` (see *Built in: `--send`
and `--mcp`* below). The CSV is
`lag,gamma[,pairs]`, one lag per row, at least 3 rows (a header row is fine). `data` [[lag, gamma, pairs], ...] works
instead of a file. Pairs weight the autofit; they default to 1.

**What you see.** The dots are the experimental values. His body is the model: his foot sits at the nugget (a nugget of
0 lies on the floor, and the floor shadow shows how far up he starts); each structure has a joint on his body at its
range, at the height of its sill. With 2 or 3 nested structures, the other structures show as faint ghosts of him, so
you can see each one's share. A readout at the bottom-left gives the numbers as you drag. His eyes follow the cursor.

**Handles.**
- **His foot:** drag up or down to change the nugget.
- **A joint:** drag across to change that structure's range, up or down for its sill. The handle you grab doesn't jump to
  the cursor.
- **Right-click** (the menu applies to the structure you last pointed at):
  - the model: *Spherical*, *Exponential*, *Gaussian*. Switching doesn't refit, so your adjustments stay.
  - *Lock this sill*, *Lock the nugget*, *Lock the total sill*. A lock holds through dragging and autofit.
  - *Add a structure* / *Remove structure N* (1 to 3, plus the nugget).
  - *Autofit (try every model)* or *Autofit these models*.
  - *Submit* and *Close*.
- **Keys:** **Enter** submits, **Esc** closes without.

**The autofit** is weighted least squares with Cressie's weights (pairs / γ²): non-negative nugget and sills, and the
ranges searched on a grid (finer for one structure, coarser for three). It respects the locks. *Try every model* tries
every combination of models (up to 27 for three structures); *these models* keeps each structure's model.

**Locks from the start.** `lock` opens with values fixed and the rest autofitted:
```json
{"cmd": "fit", "csv": "cu.var.csv", "structures": 2, "lock": {"nugget": 0.1, "sills": [null, 0.6], "total_sill": 1.0}}
```
`total_sill` fixes nugget + sills, typically the data variance. The free parts share what's left. Dragging one gives to,
or takes from, the others in proportion, and stops when they run out.

**Anisotropy: three Mr Variograms.** Pass `directions` [major, semi-major, minor] instead of `csv`, each a path or data,
with an optional `rotation` [azimuth, dip, rake]. The window shows three panels, red, green and blue, one per
direction. They share one nugget and the structures' models and sills (geometric anisotropy). Each structure has its own
range in each direction, and you drag it in that direction's panel. The autofit fits all three together. The rotation is
not used in the fit; it's passed through to the result.

**The answer.** When the window closes, the pipe replies `{"submitted": true, "fit": {...}}`, or
`{"submitted": false}` if you closed it without submitting, and the player raises a `fit` event. The fit:

```json
{"nugget": 0.1,
 "structures": [{"model": "spherical", "sill": 0.35, "range": 40},
                {"model": "exponential", "sill": 0.55, "range": 180}],
 "total_sill": 1.0,
 "experimental": [{"lag": 10, "gamma": 0.31, "pairs": 512}, ...]}
```

With `directions`, each structure has `ranges` [major, semi, minor] instead of `range`, and the fit adds `directions`
(and `rotation` if given); `experimental` is then one list per direction. Ranges are practical ranges: the exponential
and Gaussian models reach 95 % of their sill there (the 3 in their exponents). Only one fit runs at a time; a second gets an error ("a fit is already open"). If
Direct3D 11 can't start, the reply is `{"submitted": false, "error": ...}` and Chippy carries on as before.

**Standalone.** The renderer is also its own program, `../variogram/live/vglive.exe`. It takes the same options:

```bat
vglive.exe --fit cu.var.csv [--structures 2] [--out result.json] [--at X,Y]
vglive.exe --aniso major.csv semi.csv minor.csv [--rotation 30,0,0]
vglive.exe --fit cu.var.csv --set-nugget 0.1 --set-sill 2=0.6 --lock nugget --lock 2 --refit
vglive.exe --fit cu.var.csv --set-total 1.0 --refit
```

Exit code 0 means submitted (the JSON is in `--out`, else `<csv>.fit.json`), 1 means closed without.
`../variogram/live/samples/` has test variograms: single, nested, and the three anisotropy directions.

**Cost.** A frame is drawn only when something changes: a drag, the hover, the model, or a change in where his eyes
point. A window left open uses no GPU and next to no CPU. Shaders are compiled once and cached under
`%LOCALAPPDATA%\chippy\shaders\`.

## Live Chip (prototype)

`vglive.exe --chip [dir]` draws Chip live with the same renderer: physically based steel, rubber grip and sandstone,
lit by the studio environment of his Blender renders, pre-blurred the way GGX blurs it. The smudges on the steel come
from roughness noise, as they do in Cycles. It reads `chip-rest.mesh` and `studio.env`, which `../chip/live/bake.py`
writes. For now he only rests and follows the cursor with his eyes. The pre-rendered `.pak` sets stay the default for
both characters.

## Mistereo's stereonet tool: plot on her

Mistereo is a pocket field stereonet (`../stereonet/`), and she works as one. With her as the character, right-click ›
**Use me as a stereonet**, or send `{"cmd": "stereonet"}` on the pipe. Her window grows and she turns to face you, drawn
live with Direct3D 11 (`../stereonet/live/snlive.c`, linked in).

It works like the real thing: you turn the net under the acetate and trace along it.

- **Turning the net is the main control**: **Alt+drag** anywhere on it (as with a finger on the net), the mouse wheel (1° a
  notch, 10° with Shift), the arrow keys, or drag the rim around it. **N** turns it back to north. The board outside moves
  the window.
- **Click**: a point (a line or a pole). **Ctrl-click**: the net's whole great circle through it; **Ctrl+Shift-click**: its
  whole small circle.
- **Drag**: trace from where you pressed, following the printed net in its current rotation. The modifiers act live while
  you drag, and what you hold when you let go is what's inked: nothing, an arc along the net's great circle; **Shift**,
  along its small circle; **Ctrl**, the whole great circle; **Ctrl+Shift**, the whole small circle. Press or release them
  mid-drag to switch.
- The readout shows the net's turn, and under the cursor the trend/plunge and the great circle you're on (dip direction/
  dip). Ctrl+Z undoes; the menu clears the acetate and sets the size. The size follows hers: 2.4x, 3.2x or 4x her sprite at
  Chippy's current scale. **Enter** submits, **Esc** closes.
- Curves that cross the primitive wrap to the other side, as on paper (Schmidt net: equal-area, lower hemisphere).

From the pipe it can open with data already plotted, and it replies when the window closes:

```json
{"cmd": "stereonet", "lines": [[120, 40], {"trend": 200, "plunge": 15}], "planes": [[60, 30]], "size": "medium"}
```
```json
{"submitted": true, "plot": {"net": "schmidt (equal-area, lower hemisphere)", "net_turn_deg": 0.0,
 "lines": [{"trend": 120.0, "plunge": 40.0}, ...], "planes": [{"dip_direction": 60.0, "dip": 30.0}],
 "arcs": [{"from": {...}, "to": {...}, "angle": 86.5}], "small_circles": [{"axis": {...}, "half_angle": 27.6}],
 "small_circle_arcs": [{"axis": {...}, "half_angle": 74.9, "turned": -23.3}]}}
```

Started from the menu, the plot goes to the clipboard as JSON instead. `../stereonet/live/out/snlive.exe --tool [--out
plot.json]` runs the same tool on its own.

## Chip's analyser: a scope over the screen

With Chip as the character, right-click › **Use my analyser**, or send `{"cmd": "analyser"}` on the pipe. Chip vanishes and
his analyser takes his place, anchored where he stood: its own floating window (`../chip/analyser/scope.c`, linked in), a
rugged yellow instrument whose round lens shows a magnified, live view of what's beneath it (it hides itself from screen
capture, so it never reads itself).

- **Drag** the body anywhere; arrows nudge it a pixel. The crosshair's centre is what it reads.
- **Wheel** over it: the sampled area, from a single pixel to the whole lens (Shift: a pixel at a time). **Ctrl+wheel**: the
  magnification, 1x to 16x. The wheel works without focus and while dragging.
- **The screen**: swatch, Munsell chip (as logged in the field) and precise notation, hex, RGB, L\*a\*b\*, LCh, uniformity.
  **MODE** (Tab) cycles pages: values, L\* histogram, a\*b\* vectorscope, and the **L\* variogram** of the sampled pixels
  (FFT, Marcotte 1996): dots against lag with the sill, a variogram map, sill / practical range / anisotropy.
- **HOLD** (H) freezes the image; the ring, magnification and pages still work on the frozen view. **LOG** (click the lens,
  Space) records a sample with the data of the current page. **COPY** (C) copies the current sample, page data included.
- **Right-click** for the menu: hold, log, copy, the screen page, magnification, submit, close, and **Show in screenshots**
  (S). The scope normally hides itself from screen capture, because its lens reads the screen beneath it and would
  otherwise read itself; that hides it from your screenshots too. The toggle lifts that and freezes the view meanwhile
  (the lens keeps its last clean reading), with no HOLD text or LED, so the screenshot shows a clean instrument.
- **Enter** submits the log, **Esc** or **×** closes. Chip comes back.

The pipe reply:

```json
{"submitted": true, "analysis": {"samples": [{"x": 2679, "y": 1503, "radius": 4, "rgb": [12, 12, 12], "hex": "#0C0C0C",
 "lab": [3.32, 0.0, 0.0], "munsell": {"chip": "N 0/", "notation": "N 0.3/", "hue": 35.37, "value": 0.30, "chroma": 0.04},
 "variogram": {"variable": "L*", "sill": 2.118, "range_px": 7, "anisotropy": {"ratio": 1.4, "direction_deg": 10}, "lags": [[1, 0.295], ...]}}]}}
```

Started from the menu, the log goes to the clipboard. Munsell comes from `munsell.lut` (`munsell_lut.py`, colour-science's
renotation inversion); the housing is `housing/*.png` (`blender/render_housing.py`, from `scope.exe --layout`). Both are found
beside the exe, in the repo's `chip/analyser`, or in a release's `chip` folder. `chip/analyser/out/scope.exe` runs the scope on
its own (`build.cmd`).

## Driving Chippy from the command line

A second `chippy.exe` is just a client of the running one's pipe (below):

```bat
chippy.exe --say "Build finished: 3 warnings."     :: speech balloon + Explain
chippy.exe Wave                                      :: play an animation
chippy.exe --ask                                     :: open the search balloon
chippy.exe --idle off                                :: idle mode for this run (not saved)
chippy.exe --quit                                    :: Hide and exit
chippyc.exe --choose "It looks like you're writing a letter.\n\nWould you like help?" ^
            "Get help with writing the letter" "Just type the letter without help"
            [--input] [--no-cancel] [--timeout 30]
```

`--choose` shows the multiple-choice balloon, **waits** for the pick, prints `index<TAB>text`
(`<TAB>input` too with `--input`) and exits with the index: 1-based, **0 = dismissed, Cancel or
timeout**. `\n` in a text is a line break. Use `chippyc.exe` from cmd scripts (a console app, so cmd
waits and `%ERRORLEVEL%` is the index); `chippy.exe --choose` works too where the caller waits
(PowerShell `$r = & chippy.exe --choose ...`). If no Chippy is running, `--choose` (and anything via
`chippyc`) starts one first. `--new` starts a second, independent Chippy.

## Control pipe

- **The pipe:** `\\.\pipe\chippy-<pid>`, always on (driving it is the point of a desktop toy).
  Local clients only (`PIPE_REJECT_REMOTE_CLIENTS`); only the owner's processes and SYSTEM may open
  it (`D:P(A;;GA;;;OW)(A;;GA;;;SY)`). Overlapped I/O serviced on the UI thread between messages
  (`MsgWaitForMultipleObjectsEx`), so commands see and change exactly what's on screen and never
  block it; up to 8 clients at once.
- **Discovery:** enumerate `\\.\pipe\chippy-*`, or read `%LOCALAPPDATA%\chippy\instances\<pid>.json`
  (`{"pid", "pipe"}`, removed on exit).
- **Framing:** one JSON object per line, UTF-8, each way. A request has `cmd` and an `id`; the reply
  has the same `id` and `"ok": true, "result": {…}` or `"ok": false, "error": "…"`. Lines without an
  `id` from Chippy are events, sent only after `subscribe`.

| cmd | fields | result |
|---|---|---|
| `status` (`hello`) | — | `pid`, `pipe`, `character`, `characters`, `animations`, `idle`, `visible`, `position` {x, y, w, h}, `playing`, `balloon` (none, say, ask, choose, tip, huge), `balloon_settings`, `huge_length`, `scale`, `muted` |
| `say` | `text`, `animation` (instead of Explain), `wait` (default true), `mode` (classic / huge; default per `balloon`), `mono`, `append` (huge) | classic: **after the last page** `pages`, `how` (done, clicked, dismissed, interrupted, closed); `wait: false`: at once `shown`, `pages`; huge: `mode`, `length` |
| `stream` | `text` | appends to the huge balloon (opens it): `mode`, `length` |
| `tip` | `text`, `title`, `tip_id` (not `id`: that's the request's) | **when closed:** `shown`, `tip_id`, `closed` (ok, dismissed, interrupted), `dont_show`; or `shown: false, suppressed: true` for a ticked-away id |
| `example` | `index` (0 = the first entry of the right-click "Say something" menu) | `index`. The menu shows one of each balloon: two questions (pick an answer and he replies), two lines in a balloon sized to the whole text, and a "Did you know?" tip |
| `fit` | `data` [[lag, gamma, pairs], ...] (or objects with those keys; at least 3) or `csv` (a path), or `directions` [major, semi-major, minor] (each data or a path) with optional `rotation` [azimuth, dip, rake] for the anisotropy mode (three Mr Variograms: one nugget, shared structures and sills, a range per direction); `structures` (1-3, default 1); `lock` {nugget: x, sills: [x or null, ...], total_sill: x} opens with those values fixed (total_sill: nugget + sills is fixed and the free parts share it, e.g. the data variance) and the rest autofitted (the window's menu can unlock them) | **when the window closes:** `submitted`, and `fit` {nugget, structures [{model, sill, range}], total_sill, experimental}. This window becomes the fit: it grows (its bottom-right corner stays) and shows Mr Variogram drawn live with Direct3D (`../variogram/live/vglive.c`, linked in), autofitted; the person drags to adjust and submits (Enter / right-click) or closes (Esc), then the window goes back to the character |
| `balloon` | `mode` (classic / huge: what plain `say` uses), `cols`, `rows` (huge size in characters, default 100 × 30), `mono` (Consolas, default true), `lines` (classic page height; default the ACS's) | the settings |
| `close` | — | closes every balloon (a waiting `choose`/`ask` gets its "dismissed" reply) |
| `choose` | `question`, `options` [..], `input` (a text box), `timeout` (s), `cancel` (default true: a Cancel line) | **when the person picks / dismisses:** `index` (1-based; 0 = dismissed, Cancel or timeout), `text`, `input` |
| `ask` | `prompt` (replaces "What would you like to do?"); `wait: false` just opens the person's own search balloon | **on Search:** `text`; `text: null, dismissed: true` if closed |
| `animate` | `name` | `name` |
| `stop` | — | back to the rest pose (via exit branches) |
| `idle` | `mode`: off, normal, lively | `idle` |
| `move` | `x`, `y` (screen pixels) | `position` |
| `corner` | `where`: bottom-right (default), bottom-left, top-right, top-left | `position` |
| `character` | `name`: a known character's name or a manifest `.txt` path; omitted = just list | `character`, `path`, `characters` [{name, path}] |
| `hide` / `show` | — | `visible` (Hide / Show animations play) |
| `subscribe` | `events`: a name, a list, or omitted for all | `events` |
| `quit` | — | replies, then Hide and exit |

**Events:** `fit` {submitted} (a fit window closed) · `clicked` (the person clicked Chippy) · `search` {text} (submitted the search balloon) ·
`choice` {index, text, input?} · `dismissed` {balloon: choose / ask / huge} · `animation_done` {name} ·
`said` {pages, how} (a classic speech balloon finished) · `tip` {tip_id, closed, dont_show}.
One question at a time: a new `choose` dismisses the pending one (its asker gets index 0); if an
asker disconnects, its balloon closes.

## Built in: `--send` and `--mcp`

`chippyc.exe` needs nothing else to be driven, by scripts or by Claude:

- **`chippyc.exe --send JSON`**: runs pipe commands (one object, or a list run in order, stopping at the first
  error), starting Chippy if none is running. One line per command: `ok {result}` / `error message`; exit 0, 1
  on an error, 2 on bad JSON. Two local extras: `{"cmd":"wait","seconds":N}` and `{"cmd":"launch"}`.
  `chippyc.exe --send '[{"cmd":"animate","name":"Congratulate"},{"cmd":"say","text":"Done!"}]'`
- **`chippyc.exe --mcp`**: the same as an MCP server over stdin/stdout (JSON-RPC 2.0, one tool, `chippy`,
  whose `commands` argument is that list). No Python or Node needed:
  `claude mcp add chippy -- C:\path\to\chippyc.exe --mcp`
- **A skill** (`../skill/chippy/SKILL.md`) teaches Claude to do the same through `--send`, with no MCP server at
  all: copy the `chippy` folder into `~/.claude/skills/`. It only loads when it's relevant, where an MCP
  tool's description sits in every session's context.

## chippy-ctl and the line language

`chippy-ctl.py` (Python, stdlib) and `chippy-ctl.mjs` (Node 18+, no deps) behave the same:

```
chippy-ctl [--pid N] [--launch] COMMAND [ARGS...]     one command; prints the JSON result
chippy-ctl [--pid N] [--launch] run FILE|-            a script, one command per line
chippy-ctl [--pid N] --events [EVENT...]              stream events
```

Commands, shell-style quoting, `key=value` for optional fields, `#` comments:

```
status
say TEXT [animation=NAME] [wait=false]
say TEXT mode=huge [mono=false] [append=true]
stream TEXT
tip TEXT [id=ID] [title=TITLE]          (id= is sent as tip_id)
balloon [mode=classic|huge] [cols=N] [rows=N] [mono=true|false] [lines=N]
close
choose QUESTION OPTION... [input=true] [timeout=S] [cancel=false]
ask [PROMPT]
animate NAME | stop | idle off|normal|lively
move X Y | corner [bottom-right|bottom-left|top-right|top-left]
character [NAME|PATH]
hide | show | quit | subscribe [EVENT...]
event [SECONDS] [EVENT...]      (client side: wait for the next event)
wait SECONDS | launch           (client side: pause | start chippy.exe if none is running)
```

In huge-mode texts (`stream`, `say ... mode=huge`) the client turns `\n` into a newline (a script
line can't hold one); classic texts get the same treatment from Chippy. A script prints one line per command (`ok {json}` / `error message`) and stops at the first error.
`choose` alone prints `index<TAB>text` and exits with the index. Exit status 101 = refused,
102 = no Chippy reachable. `--launch` / `launch` use `CHIPPY_EXE` or `out\chippy.exe`.

`chippy-ctl.mjs` is also a module: `import { Chippy } from './chippy-ctl.mjs'` →
`await Chippy.connect()`, `await c.send('choose', {question, options})`, `c.on('event', …)`,
`await c.run(script)`, `c.close()`.

**Which one:** JS for Electron apps (they can import `chippy-ctl.mjs` directly) and for machines
with Node but no Python; Python for our own scripts. Same behaviour, same tests.

## MCP

`chippy-mcp.py` / `chippy-mcp.mjs`: MCP over stdio (newline-delimited JSON-RPC 2.0, written by hand —
no SDK, no dependencies) with **one tool, `chippy(script)`**, which runs the line language above (no
code execution: only the fixed command set). `choose` / `ask` block that tool call until the person
answers or the timeout. Needs Python or Node; `chippyc.exe --mcp` (above) is the same without either. To try these in Claude Code:

```
claude mcp add chippy -- node C:\path\to\chippy\player\chippy-mcp.mjs
claude mcp add chippy -- python C:\path\to\chippy\player\chippy-mcp.py
```

## Behaviour

- Starts with `Show`; after any animation it returns to `RestPose`. Idle modes: **Off** (rest pose
  only), **Normal** (an idle animation every 10–30 s), **Lively** (every 5–10 s). Like Agent, idles
  come from the character's `IDLINGLEVEL1` state, escalating to `IDLINGLEVEL2` after a minute without
  interaction and `IDLINGLEVEL3` (the sleepy ones: rope pile, snooze, atom) after three minutes.
  Agent idles often branch straight to their last frame (e.g. `IdleHeadScratch` frame 0 skips to the
  end 85 % of the time), so when a roll shows under 4 frames the next idle comes 1–3 s later. No idles
  while a question is waiting. Speech and explicit animations always play.
- Picking an animation while one is running **interrupts it via exit branches** (e.g. `LookDown`
  frame 1 jumps to its "look back up" frames); animations with no exit branches are cut immediately.
- Transition type 1 (exit-branch animations) hold their last frame until interrupted or 5 s;
  type 0 plays the named return animation. (All 43 CLIPPIT animations are type 2 = none.)
- Frame timing measured with `--log`: median 11 ms late, worst 28 ms (Windows timer granularity);
  frame durations are 1/100 s in the file.

## Balloons

- **Speech:** a second layered (per-pixel alpha) topmost window drawn with GDI, follows Chippy when
  dragged. Like Agent, the text is wrapped to the character's chars-per-line and shown **a page at a
  time** (BALLOONINFO's line count: Clippit's is 2; `balloon lines=N` overrides), each page revealed
  word by word (130 ms per word). The next page follows after a reading pause (1.5 s + 55 ms per
  character) or at once on a click / Space; a small triangle in the corner means there's more.
  After the last page it waits a little, then closes. Right-click dismisses. Speaking plays `Explain`
  (or `GetAttention`). The pipe's `say` replies, and `said` fires, only after the last page.
- **Tip:** the Office light-bulb tip. A light bulb (drawn with GDI, 4× oversampled: yellow glass,
  grey screw base) beside an optional bold title and the text, a **"Don't show me this tip again"**
  checkbox (shown when the tip has an id) and **OK**. Enter = OK, Esc or right-click = dismissed.
  Ticked ids go in `chippy.ini` `[tips]` and are never shown again (`tip` then replies `suppressed`).
  Plays `Alert`.
- **Huge balloon ("code mode"):** deliberately unrealistic. A terminal-sized balloon (default 100 × 30
  characters in Consolas) in the same yellow style with the tail, for long agent output; the classic
  balloon stays the default (`balloon mode=huge` switches plain `say`). A read-only multi-line edit
  control does the work: mouse-wheel scrolling, selection, Ctrl+C / Ctrl+A, the Copy / Select All
  context menu. Text can be streamed in (`stream`, or `say append=true`): it follows the end unless
  you've scrolled up. Resize it from the edges away from the tail; it re-anchors over Chippy when you
  let go. Close with × or Esc. It stays open until closed; other balloons hide it while they're up
  and bring it back afterwards.
- **Multiple choice:** question, optional text box, options as wrapped lines with blue round bullets
  (hover lights the bullet, hand cursor), a Cancel line; ↑/↓ + Enter, Esc dismisses, right-click
  dismisses. Plays `GetAttention` when asking and `Congratulate` after a pick.
- **"What would you like to do?":** bold title, white two-line question box pre-filled with "Type
  your question here, and then click Search." (selected), flat **Options** (opens the menu) and
  **Search** buttons, results as blue-bullet lines below. Chippy plays `Searching`. `do_search()` in
  `chippy.c` is the hook: today it matches file names under `--search-dir` (all query words,
  case-insensitive, depth ≤ 8, ≤ 8 hits) or echoes the query as a stub; swap its body for a call to a
  local search service and `add_result(label, path)` each hit. Clicking a file result reveals it in
  Explorer (never executes it); folders open. Through the pipe (`ask`), the submitted text goes to the
  asking client instead and Chippy plays `Thinking`.
- The choice and search balloons are region-shaped (`SetWindowRgn`) normal windows rather than
  layered ones, because Win32 child controls don't paint inside an `UpdateLayeredWindow` window.

### Fidelity (what the look was matched against)

References (kept in `out/ref/`, not committed):
- `Clippy-letter.PNG` from Wikipedia's Office Assistant article (Office 2000/XP "It looks like you're
  writing a letter" with blue-bullet options): https://en.wikipedia.org/wiki/File:Clippy-letter.PNG
- The Word 2000 "What would you like to do?" balloon in CSUN's Word 2000 guide:
  https://csun.edu/~csunitr/guides/word/2000/beg05.html (`images/beg05-fig01.gif`)
- `Clippy Hidden in office.png` (Wikipedia; context only).

Matched: Tahoma 8 pt (the ACS asks for MS Sans Serif, but Office's own balloons used Tahoma) and a
bold title; 1 px black border; ~6 px corner radius; ~7 px padding; the narrow tail with a vertical
right edge and slanted left edge; glossy blue bullets ~9 px with an ~18 px hanging indent and ~6 px
between options; question paragraphs; the search balloon's layout (bold title, borderless white
2-line box with the selected prompt, Options left / Search right, results as bullets). Side-by-side
shots: `out/compare-choose.png`, `out/compare-ask.png`.

Deliberately different: the background stays Clippit's own BALLOONINFO colour (255,255,225); the
reference reads 255,255,204, most likely a 256-colour capture snapping to the web palette. Width
follows Clippit's 28 chars per line, about 12 % wider than the reference. Buttons are classic flat
Win32 buttons, not the Office 2000/XP rounded style. Text is ClearType rather than the unsmoothed
originals. The letter balloon's "Don't show me this tip again" checkbox lives on the tip balloon.
No screenshot of an Office tip balloon turned up. The tip follows the Office balloon docs (the
`msoIconTip` icon, heading, text, buttons) and the same balloon metrics. The original's "yellow
bulb appears above the Assistant, click it for the tip" behaviour isn't implemented: `tip` shows
the balloon directly.

## The ACS format, briefly

Reference: Remy Lebeau, *Microsoft Agent Character Data Specification* (v1.7). Little-endian.

- **Header:** `ULONG 0xABCDABC3` + four `ACSLOCATOR`s (`ULONG offset, ULONG size`) → character info,
  animation list, image list, audio list.
- **STRING:** `ULONG nchars` + UTF-16LE chars + a `0x0000` terminator (no terminator when n = 0).
- **Character info:** version, locator to localized names, GUID, `width × height` (Clippy: 124×93),
  transparent palette index (Clippy: 253), flags (`0x20` → VOICEINFO follows, `0x200` → BALLOONINFO
  follows), anim-set version, `ULONG`-counted palette of **BGRx** quads (256), optional tray icon
  (two size-prefixed icon blobs), then the **states** (`IDLINGLEVEL1..3`, `HIDING`, `GESTURINGLEFT`, …
  → lists of animation names).
- **BALLOONINFO:** `BYTE lines, BYTE chars/line`, three colours, `STRING font, LONG height, LONG weight,
  BOOL italic, BYTE ?`. Gotcha: the balloon colours are **COLORREF order (R,G,B,0)**, not the BGR of
  the palette (read as BGR, Office's pale yellow comes out pale cyan).
- **Animation list:** `ULONG` count of `{STRING name, ACSLOCATOR}`; each animation is
  `STRING name, BYTE transition (0 return / 1 exit branches / 2 none), STRING return, USHORT nframes`,
  and each frame is: `USHORT`-counted images `{ULONG image, SHORT x, SHORT y}` (composited **last to
  first**), `USHORT sound` (`0xFFFF` = none), `USHORT duration` in **1/100 s**, `SHORT exit frame`
  (`-1`/`-2` = none), `BYTE`-counted branches `{USHORT frame, USHORT probability %}`, `BYTE`-counted
  mouth overlays (for TTS lip-sync; parsed, not rendered).
- **Images:** list of `{ACSLOCATOR, ULONG checksum}` → `BYTE ?, USHORT w, USHORT h, BYTE compressed,
  DATABLOCK pixels, COMPRESSED region`. Pixels are an 8-bit bottom-up DIB, rows padded to 4 bytes.
- **Compression:** `0x00`, an LSB-first bit stream, six `0xFF`. Bit 0 → literal byte (next 8 bits).
  Bit 1 → back-reference: count starts at 2; 0–3 leading 1-bits pick a 6/9/12/20-bit offset (+1 / +65 /
  +577 / +4673); a 20-bit `0xFFFFF` ends the stream, otherwise 20-bit offsets add 1 to the count; then
  *n* leading 1-bits (max 11) add `(2^n − 1) + next n bits` to the count. Copy byte-by-byte (overlaps).
- **Audio:** list of `{ACSLOCATOR, checksum}` → plain RIFF WAVE files (Clippy: MS-ADPCM 11 kHz),
  playable as-is with `PlaySound(SND_MEMORY)`.

## Converter output

- `<name>.pak` — the sprites the player loads (with Pillow: `uv run --with pillow acs2sheet.py ...`)
- `<name>.bmp` / `.png` — atlas, one character-sized cell per **unique composited frame**
  (Clippy: 902 frames, 27×34 cells, 3348×3162 px — the same layout clippy.js ships). Alpha comes from
  the palette's transparent index (fully on/off; no partial alpha in the source art).
- `<name>.json` — clippy.js-shaped: `framesize`, `overlayCount`, `sounds`, `animations` →
  `frames[{duration ms, images:[[x,y]], sound, exitBranch, branching:{branches:[{frameIndex, weight}]}}]`,
  plus `useExitBranching` / `returnAnimation`, the `states` table and `balloon`.
- `<name>.txt` — line format for the C player: `CHAR w h nsounds nanims`,
  `BALLOON lines cpl fgR fgG fgB bgR bgG bgB bdR bdG bdB height weight font name`,
  `STATE name n names…`, `ANIM name transition return|- nframes`,
  `F duration cellx celly sound exit nbranches (frame weight)…` (cell `-1 -1` = empty frame).

## Tests

With a Chippy running: `python test_chippy.py` (38 checks: every pipe command, events, paging,
tips, the huge balloon with streaming and copy, the line language, `chippy-mcp.py`,
`chippyc.exe --choose`) and `node test_chippy.mjs` (23 checks: the module, paging, tips, huge +
stream through the line language, `chippy-mcp.mjs`, the JS CLI). A "robot" answers the balloons through window
messages (arrow keys, Enter, Esc, typing, clicking Search); expect balloons to flash by on screen.

## Not done

- Mouth overlays / TTS speech (the balloon is text-only; Agent's lip-sync overlays are parsed, unused).
- The "bulb above the Assistant" tip announcement; tip balloons from Office's own tip database.
- `.ACF`/`.ACA` (web-download) characters and Agent 1.5 (OLE compound) files — `.ACS` 2.0 only.
- System-DPI aware only: on a monitor with a different scale, Windows bitmap-stretches it.
