# Chippy

A desk assistant for Windows, in the spirit of the old Office assistants: a little character that sits on
your desktop, plays animations, idles, talks in speech balloons, asks questions and answers to clicks. It
comes with two characters of our own, and scripts and agents (including Claude, over MCP) can drive it
through a control pipe.

<p align="center">
  <img src="variogram/sheet/variogram-demo.png" alt="Mr Variogram trying on variogram models, then splitting into dancing simulation realisations" width="285">
  <img src="chip/sheet/chip-demo.png" alt="Chip getting attention, printing an ammonite into his outcrop, and waving" width="285">
</p>

- **Chip**: a geologist's rock hammer on an outcrop, in forged steel and blue vinyl.
- **Mr Variogram**: a variogram model with eyes, in soft clay, and his experimental dots. He tries on models
  like outfits, paints kriged surfaces and, when he's feeling wizardy, splits into simulation realisations.

**On the web:** [gentropic.org/chippy](https://gentropic.org/chippy/) has both characters drawn live in your
browser (three.js, WebGL2), with balloons, questions and tips. In Chrome and Edge they can pop out into a small window
that stays on top of your other apps. Nothing to install.

Not affiliated with Microsoft. No Microsoft characters, art or sounds are included. The player can also load
Microsoft Agent 2.0 characters converted from `.ACS` files you already have (`player/acs2sheet.py`).

## Quick start

From the Releases page: unzip `chippy-win64.zip` somewhere, unzip `chip.zip` and/or `variogram.zip` into the
same folder (each makes its own subfolder), and run `chippy.exe`. Right-click him for the menu.

## Building

- **Player** (`player/`): plain C against Win32, one file, no dependencies. With the MSVC build tools
  installed, run `player\build.cmd`: it writes `player\out\chippy.exe` (and `chippyc.exe`, the same program as a
  console app for scripts). Details, controls, the pipe protocol and the MCP server: [player/README.md](player/README.md).
- **Characters** (`chip/`, `variogram/`): each is a three.js page that rigs and animates the character
  (`index.html`, served by `agentkit/serve.py`), a Blender script that renders every unique frame
  (`blender/render_frames.py`), a sound synthesiser (`mksounds.py`) and a packer (`pack.py`). See each
  character's README. The player finds characters built here at `<repo>\<character>\out\*.txt`.
- **agentkit** (`agentkit/`): the shared parts: the rig and animation engine, the dev server, the packer
  and the `.pak` sprite format (an index plus one PNG per sprite, decoded on demand with Windows' own WIC).
  `agentkit/demo.py` makes the animated previews above from a character's manifest and `.pak`.
- **Live renderer** (`variogram/live/vglive.c`): Mr Variogram (and a prototype Chip) in Direct3D 11, matched to the
  Cycles renders. `player\build.cmd` links it into the player for the fit mode; `variogram\live\build.cmd` builds
  it on its own.
- **Web** (`web/`): the browser player, `chippy-web.js`. Serve the repo with `uv run agentkit/serve.py` and open
  `http://127.0.0.1:8767/web/`. `web/look.html` compares the web look with the Cycles frames and can refit it.

## Driving it

```bat
player\out\chippyc.exe --choose "Ship it?" "Yes" "Not yet"
player\out\chippyc.exe --send "{\"cmd\":\"tip\",\"text\":\"Build finished.\"}"
python player\chippy-ctl.py say "Build finished."
python player\chippy-ctl.py animate GetTechy
```

**With Claude:** either copy `skill/chippy` into `~/.claude/skills/` (Claude then drives him through
`chippyc.exe --send`, and the skill only loads when it's relevant), or register the built-in MCP server:
`claude mcp add chippy -- C:\path\to\chippyc.exe --mcp`. Neither needs Python or Node.

Each running Chippy listens on `\\.\pipe\chippy-<pid>` for one-line JSON commands (`say`, `ask`, `choose`,
`tip`, `animate`, `character`, `status`, ...) and streams events (clicks, choices, searches). `chippy-ctl`
(Python or Node) wraps it in a small line language, and `chippy-mcp` exposes that as one MCP tool.

## Mr Variogram fits variograms

His body is a variogram model, so he can fit one. Send Chippy an experimental variogram and his window turns into the
fit, drawn live with Direct3D 11. The lags are his dots, his foot is the nugget, and each structure has a joint at its
range and sill. He starts autofitted (weighted least squares). You drag him until it looks right, then submit. The model
comes back as JSON.

```bat
player\out\chippyc.exe --send "{\"cmd\":\"fit\",\"csv\":\"cu.var.csv\",\"structures\":2}"
```

<p align="center"><img src="variogram/sheet/variogram-fit-nested.png" alt="Mr Variogram fitting the same variogram with one, two and three structures; faint ghosts show each nested structure" width="760"></p>

- Up to three nested structures plus the nugget: spherical, exponential or Gaussian.
- Locks for any sill, the nugget, or the total sill (for example the data variance).
- Anisotropy: three of him, red, green and blue, for the major, semi-major and minor directions, sharing the nugget and
  sills, each direction with its own ranges.
- From agents through the MCP tool or the skill, the same `fit` command.

The details (handles, menu, the JSON, and the renderer as its own program, `variogram/live/vglive.exe`):
[player/README.md](player/README.md#mr-variograms-fit-mode-fit-a-variogram-by-hand).

## Licence

MIT, see [LICENSE](LICENSE). Chip's studio lighting on the web (`web/env/studio-lit.hdr`) is made from Blender's bundled
`studio.exr`, CC0, by Greg Zaal ([Poly Haven](https://polyhaven.com)).
