# Mr Variogram

A desk-assistant character for mining people: a line with eyes. He *is* a spherical variogram model, drawn as a
soft clay line. His eyes perch on its shoulder, and the part of the line past the range is his arm. The
experimental-variogram dots are his data and play with him. Original design; the soft-clay look was steered by
savannahxyz's style (smooth, matte, rounded, softly lit), rendered in Blender.

![look test](sheet/variogram-blender-test-pair.png)

His parameters are the variogram's own, so a lot of the acting is geostatistics:
- the plot draws itself when he appears;
- the sill jumps when he's alarmed;
- he tries on the exponential and gaussian models (Thinking, IdleModelMorph);
- he tries on variogram models like outfits, down to an appalling hole effect (GetTechy).

When he dreams (IdleNuggetDream) he becomes a **pure nugget-effect model**: the nugget rises to the sill, the curve
goes flat and golden, and the dots lose their structure too. They float up to the sill as tumbling gold nuggets.
Then he wakes with a start.

## Pipeline

1. **`index.html`**: the rig, the animation keys and a quick three.js preview.
   - Serve it with `uv run ..\agentkit\serve.py` and open http://127.0.0.1:8767/variogram/.
   - "export frames for Blender" writes `out/frames.json`: every frame of every animation as plain geometry, deduplicated. The geometry is line points, eyes, pupils, lids, brows, dots, props and effects.
2. **`blender/render_frames.py`**: renders each unique frame in the clay look (Cycles, transparent, 2× the sprite size). It's resumable and can render a range:
   `blender -b -P blender/render_frames.py -- out/frames.json out/frames [first] [last] [samples] [scale]`
   It takes about 0.6 s a frame on a laptop CPU (Ryzen AI 9 HX 370), and about 15 minutes for the whole set.
3. **`pack.py`**: produces `out/variogram.pak` (sprites, 15 MB) and `out/variogram.txt`. Run it with `uv run pack.py`. It:
   - downsamples the renders;
   - draws the 2D effects (knock ripples, sparkles, Zzz, the blast);
   - deduplicates the frames;
   - writes the sprites and manifest that `../player/out/chippy.exe` plays, with sounds, loops and exits.
   `uv run pack.py --density 2` makes the `@2x` set from the same renders. The packer itself is shared: `../agentkit/pack.py`.
4. **`mksounds.py`**: writes `out/sounds/*.wav`. Run it once.

The player finds him on its own at startup (right-click → Character → variogram). `out/` is generated and
gitignored. `blender/test_render.py` is the original look test.

## Animations (all of the Agent set)

| Animation | What happens |
|---|---|
| Show / Hide | The plot draws itself; the dots pop in / he collapses flat and vanishes. |
| Explain, Alert, Greeting, GoodBye, Wave | Arm gestures and nods; the sill jumps; a hop and a wave; a wave and a sag. |
| GetAttention | Taps the screen glass with the end of his arm (ripples). |
| Congratulate | A jump, the dots bounce, sparkles. |
| Thinking | The dots orbit his eyes while he morphs spherical → exponential → gaussian (loops). |
| Searching | A search ellipse sweeps round the data (loops). |
| CheckingSomething | Looks at each dot in turn, with a nod for each (loops). |
| Writing | Writes on a notepad with the end of his arm. |
| Save | The dots hop up and gather round him. |
| Print | A kriged grade map slides up. |
| SendMail | Flicks a paper plane away and watches it go. |
| EmptyTrash | Dynamite by the outlier, kaboom; the dot comes back. |
| GetArtsy | Each dot blooms into paint; the blobs blend into a smooth, kriged-looking clay surface behind him, and he admires it like a painter. |
| GetTechy | Tries on models like outfits: exponential, Gaussian, linear, then the hole effect (he goes wavy, the dots recoil), and snaps back to spherical. |
| GetWizardy | Conditional simulation: with a flourish he splits into four ghost realisations that fan out and dance in canon, then snap back into one. |
| Hearing_1, Processing | Listening (loops); the line wiggles like a progress wave while the dots shuffle (loops). |
| Gestures, 8 looks | Points with his arm; eyes and a head tilt. |
| Idles | Idle1_1, IdleSideToSide, IdleEyeBrowRaise, IdleBlink, IdleHeadScratch, IdleFingerTap, IdleModelMorph, IdleDots. |
| Sleepy idles | IdleSnooze (lies low, Zzz); IdleNuggetDream (the pure nugget dream above). |
