Chippy: a desk assistant for Windows. https://github.com/gentropic/chippy

1. Unzip this folder somewhere, then unzip chip.zip, variogram.zip and/or stereonet.zip into it (each makes its own
   subfolder).
2. Run chippy.exe. Drag the character around; click it; right-click for the menu; C switches characters.

Scripts:  chippyc.exe --say "Hello"
          chippyc.exe --choose "Ship it?" "Yes" "Not yet"
          chippyc.exe --send "{\"cmd\":\"tip\",\"text\":\"Build finished.\"}"     (any pipe command, as JSON)

Mr Variogram fits variograms: send an experimental variogram (a CSV of lag,gamma,pairs) and his window becomes the
fit. Drag his foot (nugget) and joints (range, sill); right-click for models, locks, structures, autofit, Submit.
          chippyc.exe --send "{\"cmd\":\"fit\",\"csv\":\"C:\\full\\path\\to\\samples\\nested-n01-s035r40-s055r180.csv\",\"structures\":2}"
          vglive.exe --fit samples\spherical-n018-s1-r120.csv     (the same, standalone; writes <csv>.fit.json)

Mistereo is a pocket field stereonet, and works as one: right-click her > Use me as a stereonet. She turns to face
you. Turn the net with Alt+drag, the wheel, the arrow keys or the rim; click for a point; drag to trace along the
net's great circle (Shift: its small circle; Ctrl: the whole circle). Enter submits (the plot goes to the clipboard as
JSON), Esc closes.
          chippyc.exe --send "{\"cmd\":\"stereonet\",\"planes\":[[60,30]]}"     (opens with data; replies with the plot)
          snlive.exe --tool --out plot.json     (the same, standalone; run it from this folder)

Chip lends you his analyser: right-click him > Use my analyser. A yellow scope takes his place; drag it over anything on
the screen. Wheel: sampled area (one pixel to the whole lens); Ctrl+wheel: magnification. The screen shows hex/RGB, Lab
and the Munsell notation; MODE cycles to an L* histogram, an a*b* vectorscope and an L* variogram of the pixels. HOLD
freezes the image, LOG records a sample, COPY copies one, Enter returns the log as JSON (clipboard from the menu).
          chippyc.exe --send "{\"cmd\":\"analyser\"}"     (replies with the logged samples)
          scope.exe     (the same scope on its own; run it from this folder)

The live modes need Direct3D 11. Details: https://github.com/gentropic/chippy/blob/main/player/README.md

On the web, no install: https://gentropic.org/chippy/

With Claude Code, either:
  - the skill: copy skill\chippy into %USERPROFILE%\.claude\skills\  (Claude drives it with chippyc.exe --send)
  - or MCP:    claude mcp add chippy -- C:\path\to\chippyc.exe --mcp

Unsigned binaries: Windows SmartScreen may warn the first time. Not affiliated with Microsoft.
