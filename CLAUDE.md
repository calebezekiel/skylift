# Skylift: notes for Claude Code

Skylift is a JUCE 8 audio plugin (EDM build-up effect: filter rise, beat repeat, swoosh, impact, Auto Build and Drop, 50 presets, 14 color schemes). Formats: VST3 + AU on Mac, VST3 on Windows. It is never built locally by the owner; the Mac does not have Xcode. Installers are built on GitHub's machines by `.github/workflows/build.yml`.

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

## Layout

- `Source/PluginProcessor.*`: parameters, DSP, host-beat-grid timing, quantized Auto Build and Drop.
- `Source/PluginEditor.*`: the interface (960x810 design, scales by width), logo, color menu, window-size menu.
- `Source/PortalView.h`: the sparkle field. `Source/SkyliftLookAndFeel.h`: knobs, buttons, dropdowns.
- `Source/Themes.h`: 14 color schemes (generated data). `Source/Presets.h`: the 50 presets.
- Plugin IDs (must not change once users have projects): manufacturer `Sklb`, plugin `Skl1`.

## Known limits (be honest about these)

- Not tested inside a real DAW. The engine was tested headlessly against a simulated host and the UI was rendered offscreen.
- Pro Tools (AAX) is not supported.
- Names and trademarks for "Skylift" have not been cleared.
