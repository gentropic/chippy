---
name: chippy
description: Talk to the user through Chippy, the desk assistant on their Windows desktop (Chip the rock hammer, Mr Variogram, ...). Use when the user asks you to tell them something through Chippy, to have him ask them a question or confirm something, to play an animation, or to announce when a long task finishes.
---

# Chippy

Chippy is a small animated character on the user's Windows desktop that talks in speech balloons, asks
questions with clickable answers and plays animations. You drive it with `chippyc.exe` (the console build of
the player), which sends the player's JSON commands and prints one line per command: `ok {result}` or
`error message`. It starts Chippy if he isn't running.

**Where it is:** `chippyc.exe` sits in the folder the user unzipped Chippy into. If `chippyc` isn't on
PATH, ask the user for the folder once (or look for `chippyc.exe` under their Downloads or Documents) and
use the full path.

## Sending commands

One command (an object) or several (a list), run in order, stopping at the first error. Quote the JSON
in single quotes (bash, and PowerShell 7.3 or later, pass the double quotes inside them through):

```bash
chippyc.exe --send '{"cmd":"say","text":"The build finished. 3 tests failed."}'
chippyc.exe --send '[{"cmd":"animate","name":"Congratulate"},{"cmd":"say","text":"All done!"}]'
```

Exit code 0 = all ok, 1 = a command failed, 2 = bad JSON.

## Commands

| command | what it does |
|---|---|
| `{"cmd":"status"}` | current character, the characters and animations available, which balloon is open |
| `{"cmd":"say","text":"...","wait":false}` | speech balloon. Without `"wait":false` it waits until the balloon is read (seconds) |
| `{"cmd":"say","text":"...","mode":"huge"}` | the big scrollable balloon, for long text or output |
| `{"cmd":"tip","text":"...","title":"Did you know?"}` | light-bulb tip; waits for the user's OK |
| `{"cmd":"choose","question":"...","options":["Yes","No"]}` | waits for the user's pick: `index` is 1-based, 0 = dismissed or Cancel. Add `"timeout":60` to give up after a minute, `"input":true` for a text box |
| `{"cmd":"ask","prompt":"..."}` | a text box; waits for what the user types (`text`, or null if dismissed) |
| `{"cmd":"animate","name":"Wave"}` | play an animation (Greeting, Wave, GetAttention, Congratulate, Thinking, Searching, Explain, GetTechy, GetArtsy, GetWizardy, ...; `status` lists them) |
| `{"cmd":"character","name":"variogram"}` | switch character (`status` lists them) |
| `{"cmd":"close"}` / `{"cmd":"hide"}` / `{"cmd":"show"}` | close balloons / send him away / bring him back |
| `{"cmd":"fit","data":[[10,0.28,857],[25,0.44,772],...],"structures":1}` | Chippy turns into Mr Variogram's variogram-fitting view (his window grows, then goes back): autofits the experimental variogram (lag, gamma, pairs; or `"csv":"path"`), the user drags to adjust and submits; waits, then returns `submitted` and `fit` {nugget, structures [{model, sill, range}], total_sill}. For anisotropy, `"directions":[major, semi, minor]` (each data or a csv path) and optional `"rotation":[az,dip,rake]`: three Mr Variograms, one nugget and shared sills, `ranges` [major, semi, minor] per structure. `"lock":{"nugget":0.2,"sills":[0.5,null]}` (or `"total_sill":1.0`, e.g. the data variance, shared by the free parts) opens with those fixed and the rest fitted; the user can unlock them |
| `{"cmd":"stereonet","lines":[[120,40]],"planes":[[60,30]]}` | only with the `stereonet` character (Mistereo): she becomes a pocket Schmidt net, opened with that data; the user turns the net and plots on it the field way (click: a point; drag: an arc along the net's great or small circle; Ctrl: the whole circle), then submits; returns `{submitted, plot:{lines, planes, arcs, small_circles, small_circle_arcs}}` (directions in degrees; lower hemisphere). Switch character first if needed |
| `{"cmd":"analyser"}` | only with the `chip` character: Chip vanishes and his analyser (a scope over the screen) takes his place; the user samples colours (hex/RGB, Lab, Munsell chip and notation; pages for an L* histogram, an a*b* vectorscope and an L* variogram by FFT), logs samples and presses Enter; returns `{submitted, analysis:{samples:[...]}}` (each sample with position, radius, colour, Munsell, and the data of the page it was logged on) |
| `{"cmd":"wait","seconds":2}` | pause between commands |

In texts, `\n` is a line break.

## Manners

- Keep balloon text short: a sentence or two. Use `"mode":"huge"` for anything longer.
- `say`, `tip`, `choose` and `ask` block until the user responds; use `"wait":false` on `say` when you
  don't need to wait, and a `timeout` on `choose` when the user may be away.
- Pick an animation that fits: Congratulate for success, GetAttention before something important,
  Thinking or Searching while you work.
- Don't use him for every message; the terminal is still where the work is. He's for the moments the user
  asked for, or a long task's end.

## MCP alternative

The same commands are available as an MCP tool, `chippy` (one argument, `commands`: a list of these
objects), by registering `chippyc.exe --mcp`:

```
claude mcp add chippy -- C:\path\to\chippyc.exe --mcp
```
