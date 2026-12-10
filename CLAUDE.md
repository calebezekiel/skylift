# Skylift: notes for Claude Code

Skylift is a JUCE 8 audio plugin (EDM build-up effect: filter rise, beat repeat, swoosh, impact, Lift (auto build, drops by itself, a second press switches it off; Drop is a parameter with no button), 100 presets of 4 bars in 7 categories, 14 color schemes). Formats: VST3 + AU on Mac, VST3 on Windows. It is never built locally by the owner; the Mac does not have Xcode. Installers are built on GitHub's machines by `.github/workflows/build.yml`.

## What to do when asked to "build" or "ship" it

1. Make sure `gh auth status` works. If not, ask the user to run `gh auth login`.
2. Create a repository and push everything, including the hidden `.github` folder:
   ```
   git init && git add -A && git commit -m "Skylift"
   gh repo create skylift --private --source=. --push
   ```
3. Watch the build: `gh run watch` (about 15 minutes; the first run downloads JUCE).
4. Download the installers: `gh run download -D installers`. You get `Skylift-Mac-Installer` (a .pkg) and `Skylift-Windows` (a .zip with Install.bat).
5. If a job fails, read `gh run view --log-failed`, fix the code, push again.
6. In the Mac job, the step "Check the Audio Unit loads (auval)" must say AU VALIDATION SUCCEEDED. That is what Logic and GarageBand need.

The Mac package is unsigned: tell the user to right-click it and choose Open.

## Pushing from this Mac (no git here)

This Mac has no Command Line Tools, so `git` does not work. Use the official `gh` release zip (verify its sha256), log in once with `gh auth login -w` (the login is kept in the keychain), then push with `GH=/path/to/gh tools/push-via-api.sh calebezekiel/skylift "message"`. The repo is private `calebezekiel/skylift`.

## Layout

- `Source/PluginProcessor.*`: parameters, DSP, host-beat-grid timing, quantized Lift (auto build) and Drop.
- `Source/PluginEditor.*`: the interface (960x640 design, scales by width; static parts cached in bgCache), logo, color menu, window-size menu.
- `Source/PortalView.h`: the sparkle field. `Source/SkyliftLookAndFeel.h`: knobs, buttons, dropdowns.
- `Source/Themes.h`: 14 color schemes (generated data). `Source/Presets.h`: the 60 presets.
- `tests/SkyliftCheck.cpp`: headless check run by the `check` job. It plays every preset through a test loop, checks timing (repeat and snare start on the first beat, drop on the bar; ON THE GRID: every sharp hit in the real output of every preset is on a straight 1/32 line; SNARE DRY: the roll is never echoed or reverbed and every hit is on a straight 1/32 line), levels and NaNs, and uploads `Skylift-Check` and runs it twice (results.txt must match). It also covers every preset at every length, 4 sample rates x 8 block sizes x 6 tempos x 3 meters, host events mid-build (second press, preset change, bypass, stop, loop, jump), and renders every preset at 2 and 4 bars (Skylift-Renders artifact). Skylift-Check holds report.txt, results.txt and the interface PNGs. pluginval (strictness 10) runs on the Mac AU/VST3 and Windows VST3 in the pluginval-* jobs. Read report.txt after every change to the DSP or presets.
- The Mac job runs on `macos-15-intel` because the arm64 `macos-latest` pool repeatedly failed to pick up jobs. It builds for Intel Macs only (x86_64), as the owner needs.
- Plugin IDs (must not change once users have projects): manufacturer `Sklb`, plugin `Skl1`.

## Master-bus rules (keep these when changing the DSP)

- Idle must stay a true bypass: output == input delayed by the reported latency, bit for bit. The `check` job tests this (TRANSPARENCY line in report.txt).
- Output must never exceed -0.3 dBFS while active (lookahead limiter in the output stage). The check fails any preset that does, on a normal and a loud master.
- Keep CPU low: idle skips all effect processing; only run the parts the current settings use.

## Timing rules

- The grid is counted from ppq 0 only (the host's last-bar-start is ignored). Presets use only straight repeats (no triplet or pitch-up modes); the echo is a 1/4 note; the snare is added after the space stage.

## Known limits (be honest about these)

- Not tested inside a real DAW. The engine was tested headlessly against a simulated host and the UI was rendered offscreen.
- Pro Tools (AAX) is not supported.
- Names and trademarks for "Skylift" have not been cleared.
