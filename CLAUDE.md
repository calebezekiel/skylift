# Ascend (formerly Skylift): notes for Claude Code

Renamed Skylift -> Ascend on 2026-12-11 at the owner's request (product name, logo, installers, bundle ID, plugin codes). The code, folder, build targets (`SkyliftCheck`, `SKYLIFT_CHECK`) and repo `calebezekiel/skylift` keep the old name on purpose.

Skylift is a JUCE 8 audio plugin (EDM build-up effect: filter rise, beat repeat, swoosh, impact, Lift (auto build, drops by itself, a second press switches it off; Drop is a parameter with no button), 100 presets of 8 bars in 7 categories, 14 color schemes). Formats: VST3 + AU on Mac, VST3 on Windows. It is never built locally by the owner; the Mac does not have Xcode. Installers are built on GitHub's machines by `.github/workflows/build.yml`.

## What to do when asked to "build" or "ship" it

1. Make sure `gh auth status` works. If not, ask the user to run `gh auth login`.
2. Create a repository and push everything, including the hidden `.github` folder:
   ```
   git init && git add -A && git commit -m "Skylift"
   gh repo create skylift --private --source=. --push
   ```
3. Watch the build: `gh run watch` (about 15 minutes; the first run downloads JUCE).
4. Download the installers: `gh run download -D installers`. You get `Ascend-Mac-Installer` (a .pkg) and `Ascend-Windows` (a .zip with Install.bat).
5. If a job fails, read `gh run view --log-failed`, fix the code, push again.
6. In the Mac job, the step "Check the Audio Unit loads (auval)" must say AU VALIDATION SUCCEEDED. That is what Logic and GarageBand need.

The Mac package is unsigned: tell the user to right-click it and choose Open.

## Building and pushing from this Mac

Since 2026-12-10 this Mac has the Command Line Tools (git, clang). CMake 4.5.1 and gh 2.107.0 (official release archives, sha256 checked) are in `~/.local/skylift-tools/`; gh is logged in (keychain). Local build of the check: `cmake -B build -DCMAKE_BUILD_TYPE=Release -DSKYLIFT_CHECK=ON && cmake --build build --target SkyliftCheck -j 16` (a full check run takes a while; pass a section list for quick runs). The project folder is a local git repo (branch `safety/pre-audit-2026-12-10` = state before the repair). Pushing to GitHub still goes through `GH=~/.local/skylift-tools/gh_2.107.0_macOS_amd64/bin/gh tools/push-via-api.sh calebezekiel/skylift "message"`. The repo is private `calebezekiel/skylift`.

## Where the installers go (owner, 2026-12-12)

- The latest installers sit at the top of this folder: `00 INSTALL ASCEND (latest).pkg` and `00 INSTALL ASCEND (latest) Windows.zip`, replaced on every build by `tools/ship-local.sh <Ascend.vst3> <Ascend.component> [Windows.zip]`; every version is kept in `releases/`.
- `tools/make-installer.sh` (used by the CI too) makes the bundles non-relocatable and its preinstall removes every old Ascend and Skylift (VST3 + AU) in /Library and ~/Library. Without that, 0.9's VST3 followed an old copy elsewhere and never reached /Library.

## Layout

- `Source/PluginProcessor.*`: parameters, DSP, host-beat-grid timing, quantized Lift (auto build) and Drop.
- `Source/PluginEditor.*`: the interface (960x640 design, scales by width; static parts cached in bgCache), logo, color menu, window-size menu.
- The Ascend skin (0.11, Caleb's art, the default look): `Source/skin/` holds the art cleaned of its painted-in values (made from `art/skin-0.11/*.png` by `tools/skin/clean_full.py` / `clean_compact.py`, needs pillow/numpy/opencv), embedded as BinaryData `SkyliftSkin`. The editor has 3 looks (state property `look`: 1 Ascend 1200x600 at 100%, 2 compact strip 1400x182, 0 Classic = the 14 schemes), picked from the gear / logo menu. Skin positions are art pixels (3840 wide) in `layoutSkin`; the knobs, rings, read-outs, meters, status and sparkles are drawn live on top (`drawSkinKnob` in the look and feel).
- `Source/PortalView.h`: the sparkle field. `Source/SkyliftLookAndFeel.h`: knobs, buttons, dropdowns.
- `Source/Themes.h`: 14 color schemes (generated data). `Source/Presets.h`: the 100 presets.
- `tests/SkyliftCheck.cpp`: headless check run by the `check` job. It plays every preset through a test loop, checks timing (repeat starts on beat 2 and every slice is on the 1/4-1/8-1/16-1/32 plan, drop on the bar; ON THE GRID: every sharp hit in the real output of every preset is on a straight 1/32 line), levels and NaNs, and uploads `Skylift-Check` and runs it twice (results.txt must match). It also covers every preset at every length, 4 sample rates x 8 block sizes x 6 tempos x 3 meters, host events mid-build (second press, preset change, bypass, stop, loop, jump), and renders every preset at 2 and 4 bars (Skylift-Renders artifact). Skylift-Check holds report.txt, results.txt and the interface PNGs. pluginval (strictness 10) runs on the Mac AU/VST3 and Windows VST3 in the pluginval-* jobs. Read report.txt after every change to the DSP or presets.
- The Mac job runs on `macos-15-intel` because the arm64 `macos-latest` pool repeatedly failed to pick up jobs. It builds for Intel Macs only (x86_64), as the owner needs.
- Plugin IDs (must not change once users have projects): manufacturer `Ascd`, plugin `Asc1`, bundle `com.ascend.ascend` (Skylift's were `Sklb` / `Skl1`, never shipped). Installers: `Ascend-Mac-Installer`, `Ascend-Windows`; check artifacts `Ascend-Check`, `Ascend-Renders`.

## Release gate (owner, 2026-12-12, applies to every plugin)

- Every knob must work at every combination of settings: the `combos` check (EVERY KNOB x EVERY SETTING) runs every pair of values of all 15 controls (all-pairs), with a Lift and by hand, and checks no NaN, never above -0.3 dBFS, landing on the sample, bit-exact return after the impact, and that each knob changes the sound.
- Presets must show and work however many times the plugin is used in a session: the `presetmenu` check runs 3 instances, reopens each editor 4 times, and clicks the real box 48 times with Lifts, audio and host preset changes between; all 100 presets must be listed and load, and the box must follow host changes.

## Master-bus rules (keep these when changing the DSP)

- Idle must stay a true bypass: output == input delayed by the reported latency, bit for bit. The `check` job tests this (TRANSPARENCY line in report.txt).
- Output must never exceed -0.3 dBFS while active (lookahead limiter in the output stage). The check fails any preset that does, on a normal and a loud master.
- Keep CPU low: idle skips all effect processing; only run the parts the current settings use.

## Build structure (the owner's spec, updated 2026-12-11)

- A Lift build (owner's audio demo, 2026-12-11, measured sample by sample: 120 BPM, 8 bars) plays its first half note, then every slice restarts the START OF THE BUILD (recorded into `stut` as it plays, `recPos`, up to a bar): half notes for half the build, quarter notes for a quarter, eighth notes for an eighth, then the build's first bar once more straight through (the last slice is the longest of bar / 1/2 / 1/4 / 1/8 that fits the last eighth), then the drop. Step numbers 1..6 = 1 bar, 1/2, 1/4, 1/8, 1/16, 1/32 (`stepBeats`), the same as the Division choices. The filter, riser, space etc. rise one equal quarter per step (`planLift`) and pump on every slice (slice motion). The manual Build ring uses even quarters of 1/4, 1/8, 1/16, 1/32 (shape 2; no labels on the ring since 0.8) and a parked knob repeats there forever (KNOB DIVISIONS check). The DIVISION knob (third left card, param `division`: Auto, 1 bar, 1/2 ... 1/32) holds one division. Presets use repeat style 1 (Accelerating) only.
- Builds of 8 bars or more (owner, 2026-12-12, replaces the 12-11 rule): the base rate for 4 bars, then twice as fast every 2 bars to the drop, the last 2 bars included (no straight last bar), down to 1/32. Shorter builds: base for half, 2x for a quarter, 4x for the last quarter. Styles (rMode): 1 Accelerating (base 1/2, presets' default), 7 Accelerating x2 (base 1/4), 9 Classic (bar replay) = the 0.9 plan (preset 2), 10 Dotted climb (3:4), 11 Tresillo climb (3-3-2), 12 Euclid climb (5 of 8) (`patternFor`: onsets in a cell counted from each segment start, straight roll below the pattern's smallest unit), 13 Octave arp (every other slice an octave up: rate 2 keeps hits on the grid), 14 Slow burn (base 1 bar). The repeat enters on the first slice line at or after max(1 beat, base unit). The owner asked for polyrhythms and melodic repeats: only grid-safe ones so far (fifths would need a time-keeping pitch shifter).
- The preset menu is a custom `PresetBox::showPopup`; it must call `hidePopup()` when its menu closes (`menuFinished`), or ComboBox never opens again (the 0.8 "dropdown stops working" bug). PRESET MENU check clicks it 12 times.
- Swoosh (0.9, owner: the old riser sounded cheesy): built from the track: swell (the repeat through a rising high-pass into `swellVerb`), noise breathing with the track's hits, Shepard "Endless rise" on the detected root (`shepRoot`). Old sine sirens are gone; types 3/4 renamed Endless rise / Endless rise + swell (indices unchanged).
- Presets do not set Length (`autoBars`, default 4 bars) or Division (owner, 2026-12-11).
- The drop: `startDrop` sets `dropped`, and `dropSnapSm` (1 ms) crossfades the output to the untouched input until a new build starts (CLEAN DROP check: residual under -40 dB after 1 ms on every preset). No duck of the music under the impact. The last bar stops feeding the echo / reverb (`spaceSendSm`).
- No snare and no pulse: the owner removed both (2026-12-11). The `snType` / `snare` parameter IDs stay (named Unused 1/2) so saved projects load; they do nothing. The PULSE card is gone from the interface (card slot 2 left empty).
- The last bar of a Lift build has nothing below 300 Hz (24 dB/oct; the music is cut before the level makeup so the repeat stays loud), then the impact on the 1. No silence gap, no un-chopped live bar (removed 2026-12-11: the owner wants the repeats to never disappear).
- The impact boom tunes itself to the song's root (auto-detect only, by the owner's choice). IMPACT BLEND keeps it at +2..+6 dB on the drop.
- The check encodes this spec independently (`specPlan` in tests/SkyliftCheck.cpp): exact repeat slice pattern, repeat step at every block, repeat running at every block to the drop, BUILD START HELD TO THE DROP (every slice equals the build's start sample for sample), CLEAN DROP, PRESETS AFTER LIFTS, 1 ms onset tolerance. `SkyliftCheck --render-demo in.wav out.wav` renders a 120 BPM loop through an 8-bar Lift (repeat only) to compare with the owner's demo. Local runs: `build/SkyliftCheck_artefacts/Release/SkyliftCheck out "presets,onsets,beatone"` (second argument picks sections).

## Timing rules

- The grid is counted from ppq 0 only (the host's last-bar-start is ignored). Presets use only straight repeats (no triplet or pitch-up modes); the echo is a 1/4 note.

## Known limits (be honest about these)

- Not tested inside a real DAW. The engine was tested headlessly against a simulated host and the UI was rendered offscreen.
- Pro Tools (AAX) is not supported.
- The name "Ascend" has not been trademark-cleared (a quick search found no plugin named Ascend; Audio Damage sells a reverb called Ascent).
