# Chip

An original desk-assistant character for geologists: a rock hammer (pick head) standing on an outcrop.
He's the geological counterpart of the classic Office assistant, in a design of our own. No Microsoft art,
frames or sounds are used: the model, the animations and the synthesized sounds are all ours.

![model sheet](sheet/chip-model-sheet-v0.png)

## Run

In the browser (the 3D rig, every animation, idle life):

```
uv run serve.py        # http://127.0.0.1:8766/
uv run mksounds.py     # once: out/sounds/*.wav (the page plays them with "sound" ticked)
```

On the desktop, in the native Agent player from `../player/`. Export once from the page ("export for
chippy.exe": about 10 s), then:

```
..\player\out\chippy.exe --new --char C:\path\to\lab\fun\chip\out\chip.txt
```

The player's control pipe, `chippy-ctl` and the MCP server all work with Chip unchanged. For example:

```
python ..\player\chippy-ctl.py --pid N say "It looks like you're plotting a stereonet. Would you like help?"
```

`out/` is generated and gitignored. It holds `chip.pak` (the sprites, 19 MB; `chip@2x.pak` 66 MB), `chip.txt` (the
manifest) and `sounds/`. `serve.py` is a static server plus `POST /save?name=<x>[&dir=sheet|out]`
(localhost only), which the page uses to store the model sheet and the export.

## Blender renders (the sprites)

![Blender frames](sheet/chip-blender-frames.png)

He's rendered in Blender for real materials:
- a forged steel head, between polished and satin;
- a plain blue vinyl grip;
- enamel eyes;
- gritty sandstone with the page's dipping beds.

The pipeline:
1. The page's `__chip.exportBlenderFrames()` writes:
   - `out/frames.json`;
   - `out/glb/<key>.glb`, one glTF per unique frame: body, props and flying chips;
   - `slab.glb` and `knob.glb`, exported once.
2. `blender -b -P blender/render_frames.py -- out/frames.json out/glb out/frames` renders each frame at 2× the sprite size, about 0.9 s a frame. It swaps in the materials from `blender/materials.py` by name, uses Blender's bundled studio HDRI, and is resumable.
3. `uv run pack.py` writes the 1× set; `uv run pack.py --density 2` writes `chip@2x.*`. Both use `../agentkit/pack.py`.

Frames are keyed by their pose and effects. After changing something static (a prop's placement, the rock), delete
the affected renders in `out/frames/` so they render again.

`blender/look_test.py` renders a single still for look development. The page's own "export for chippy.exe" still
works as a quick preview export.

## Design rules

- Steel head (one solid forged block, flat top, no waist), blue rubber grip, straight at rest. The handle is
  the body and bends like a wire when he acts (cartoon licence); the head stays rigid.
- The eyes ride the collar, never the striking face. No mouth: the eyes and brows do the acting.
- The face counter-rolls toward upright when the head is swung, so he stays readable mid-strike.
- Units: the handle is 50 u long: a 29.5 u grip and a short 20 u steel shank that flares into the head.
- Props are field tools: hand lens, compass, field notebook, sample bag, stereonet, handheld XRF. Plus
  geology for the rest: an ammonite print, a chip off the outcrop, an amethyst.

## Animations

All the names of the Agent set, so scripts written for Clippit work. Chip's own versions:

| Animation | What happens |
|---|---|
| Show / Hide | Pops up with his outcrop, overshoot and settle / shrinks away. |
| RestPose, Explain, Alert | Rest; a lean-in nod for speech; a startled stretch with big eyes. |
| Greeting / GoodBye / Wave | A hop and a bow with closed eyes / head wags and a bow / head wags. |
| Congratulate | Crouch, jump with a full spin, sparkles, happy squint. |
| GetAttention | Hops at you and knocks on the screen glass three times with the hammer face (ripples, glints), then "hey!". |
| Thinking | A hand lens pops up; his right eye grows behind it; he reads the screen (loops at random). |
| Searching | Takes a bearing with a compass (lid open, mirror). He turns left and right while the needle keeps north (loops). |
| CheckingSomething | Reads the field notebook, flips a page, "hm" (loops). |
| Writing | Writes field notes with the pick tip on the notebook lying beside him; the lines appear as he writes. |
| Save | Chips a sample off the knob straight into a sample bag (tagged CH-01) and ties it. |
| Print | Stamps an ammonite print into the knob with the hammer face (thud, dust); the print shows on its front. |
| SendMail | A paper plane appears; he bats it away with the hammer face and watches it go. |
| EmptyTrash | Smashes the knob to bits; the shards fly; the knob grows back. |
| GetArtsy | Plots three planes and their poles on a stereonet (equal-angle net) with the pick tip. |
| GetTechy | A handheld XRF analyser on the knob: beam, beeps, Si/Fe/Ca/Al/K bars on its screen. |
| GetWizardy | An amethyst rises from behind the knob, spinning and glowing; he watches in awe. |
| Hearing_1 | Head tilted, one brow up, small nods (loops). |
| Processing | Quick taps on the knob with the hammer face (loops). |
| GestureLeft / Right / Up / Down | Points with the pick. |
| Look* (8 directions) | Eyes and head, hold, back. |
| Idle1_1, IdleSideToSide, IdleEyeBrowRaise, IdleHeadScratch, IdleFingerTap | Looking around, swaying, brow raises, a puzzled head shake, bored taps of his butt on the rock. |
| IdleChip | Taps the knob with the pick; a chip flies; he watches it land; a pleased hop jolts it off the slab. |
| IdleSnooze | Nods off leaning toward the knob, Zzz and snores, wakes with a start. |

Agent behaviour in the export:
- **Loops:** the looping ones (Thinking, Searching, CheckingSomething, Hearing_1, Processing) branch back at random, like Agent's.
- **Interrupts:** interrupting them, or the gestures and looks, jumps to their put-away section (exit branches).
- **Idles:** the idle levels are `IDLINGLEVEL1..3`. Level 3 adds IdleSnooze.

## How it's built (index.html)

- **Rig:**
  - body: `tx ty tz ry`, lean `rx rz`, bend `bx bz`, S-curve `sz`, squash `sq`;
  - head: `hx hy hz`, plus swing `hs`;
  - face: `lx ly`, `track`, `es eL eR`, `ps`, `bl blL blR`, `brow browL browR tilt`;
  - world scale `gs` (Show/Hide);
  - one or two parameters per prop.
- **Keys:** `[ms, {params}, easing]`. Keys mean "arrive at this pose by then". An eased move takes at most 700 ms and holds before that; linear keys (progress, clocks) span the whole gap. Easing types: `io` smooth, `i` in, `o` out, `b` back with overshoot, `l` linear.
- **Solved contacts:** the pick on the knob, the hammer face on the knob, the pick on the notebook, the hammer face on the slab, and the face on the paper plane are solved at load (a small grid search over the rig). They follow any change to the model.
- **Effects are a pure function of animation time:** knock ripples, chips and shards (deterministic physics baked at load), sparkles, dust. So the page, the review sheets and the exported frames agree.
- **Export:**
  - renders every animation at 10 fps, 3× supersampled down to 160×150;
  - drops duplicate frames (about 30 % are duplicates);
  - writes the atlas and manifest in the format `acs2sheet.py` produces for the real Agent characters, with sounds per frame, loop branches and exit frames.

Review helpers (browser console):
- `await contact(['Writing', 'Save'])` draws one row of frames per animation.
- `await strip('IdleChip', [0, 880, 1300])` draws frames at exact times.
- `__chip.hold(params, anim, t)` freezes a pose.
- `__chip.solve(...)` explores reach.
- `__chip.exportAgent({ only: ['Thinking'] })` does a dry run.

## Next

- Timing passes from watching him at speed on the desktop (the contact sheets don't show timing).
- A geologist idle that licks a rock to check it. It needs a mouth decision first.
- Agent's balloon font and colours are Clippit's defaults; Chip could get his own (field-book yellow?).
