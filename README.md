# Skylift

One-knob EDM build-up effect: filter rise, beat repeat, pulse, swoosh, impact and space (reverb, echo, stereo narrowing), with one Lift button, 100 presets in 7 categories and 14 colour schemes. Put it on a group or master track. Everything it plays is locked to the song's beat grid, counted from the start of the song.

## Which file goes in which DAW

| DAW | Mac | Windows |
|---|---|---|
| Ableton Live | VST3 or AU | VST3 |
| FL Studio | VST3 | VST3 |
| Logic Pro | AU | no Windows version |
| GarageBand | AU | no Windows version |
| Reason 12.5 or newer | VST3 | VST3 |
| Cubase, Studio One, Bitwig, Reaper | VST3 (Studio One, Bitwig and Reaper also take AU on Mac) | VST3 |
| Pro Tools | **Not supported.** It only loads AAX, which needs Avid's developer kit and signing. | **Not supported** |

The Mac installer puts in both VST3 and AU. The Windows package is VST3 only. Any DAW that loads VST3 (or AU on Mac) should work, but only the DAWs above were considered, and none has been tried by the developer.

## Get the installers (no compiling on your computer)

1. Make a free account at github.com and create a new empty repository.
2. Upload everything in this folder (including the hidden `.github` folder).
3. Open the Actions tab. "Build installers" runs by itself (about 10-15 minutes).
4. Open the finished run and download:
   - `Skylift-Mac-Installer` (unzip it, then right-click `Skylift-Mac-Installer.pkg` > Open; it is unsigned, so a plain double-click is blocked)
   - `Skylift-Windows` (unzip, right-click `Install.bat` > Run as administrator)
5. In your DAW, rescan plug-ins. Find it as "Skylift".

The Mac job also runs Apple's `auval` check on the Audio Unit. Open the "Check the Audio Unit loads" step in the log. If it says "AU VALIDATION SUCCEEDED", Logic and GarageBand will accept it.

## Timing and the grid

- Beat Repeat slices are cut on your DAW's beat grid and re-lock to it every slice, so repeats never drift. Beat one is grabbed once when the repeats start; each faster step cuts up that same beat from its start.
- **Snap** (Off / Beat / Bar, default Bar): LIFT starts on a bar line and runs for the chosen length, locked to your DAW's timeline, so the impact lands on the 1 of the bar after the build (a 2-bar build started on bar 1 lands on bar 3). Press it anywhere in the first beat of a bar and it counts from that bar; later than that, it starts on the next bar. Pressed while stopped, it starts when you press play. Loops and relocates keep it on the grid.
- The status box shows HOST SYNC while your DAW transport is playing. When the transport is stopped, Skylift keeps time with its own clock at the host tempo (FREE CLOCK), so it still works but is not tied to your DAW's bars.
- Tempo, time signature and bar positions are read from the host (Ableton, Logic, FL Studio, GarageBand all provide them).

## Colour schemes

Click the logo, the waveform icon or the gear icon (top right) to see all 14 color schemes by name; the power icon lights up while Skylift is working on the audio, and to pick a window size. Your choice is saved with your project.

## Resizing

Drag the handle in the bottom-right corner, or click the logo and pick a window size (50% to 150%). Everything scales together, and the size is saved with your project.

## Presets and dropdowns

- **Every preset is a complete build.** Loading one sets every control (and Snap to Bar). Put Skylift on your master or music bus, press play, press LIFT on (or just after) a bar line: it builds for the preset's length and lands on the 1 of the next bar by itself.
- There are 100 presets, all 4 bars long and tuned for that (pick a longer Length for longer builds). The Preset dropdown groups them into Essentials, Festival & Big Room, House & Techno, Bass, Dubstep & Trap, Melodic, Trance & Pop, Next-Gen and Tools, with a View All list at the bottom. The Essentials are the go-to builds: a beat repeat that holds beat one of your loop all the way to the drop, cut into 1/4, 1/8, 1/16, then 1/32 notes (a quarter of the build each: one bar each in a 4-bar build), a noise pulse that plays one burst per slice (so it speeds up in lockstep with the repeat) while getting louder and brighter, a last bar with the low end taken out, a rising filter, a riser, reverb or echo that grows while the stereo image narrows, and an impact on the 1 of the next bar: a boom, a click, a crash and a reverb tail, with the music ducked for a moment under it so it is heard on any speakers. The impact boom is tuned to the song: while the build plays, Skylift listens to the bass and tunes the boom to the root note it hears (DAWs do not tell plugins the key, so it listens instead; if it is unsure, the boom keeps its usual pitch).
- The genre categories tune the same parts for each style; Next-Gen holds newer ideas; Tools has single-effect presets (Impact Only, Filter Sweep Only and so on) and a fake-out build that never drops.
- These are informed starting points based on common build-up technique. They are not copies of any particular producer's sound, and they have not been ranked by any chart or survey.
- Every effect has its own dropdown so you can mix and match after loading a preset.
- Map the Preset dropdown to a MIDI knob in Ableton (Cmd+M) to flip through presets live.

## Made for the master bus

- **Transparent when idle.** When nothing is building, dropping or ringing out, Skylift passes your audio through untouched, bit for bit, and skips its effect processing, so it costs almost no CPU. It fades smoothly in and out of the effect.
- **Never peaks.** While it is working, a lookahead peak limiter keeps the output at or below -0.3 dBFS without clipping or distortion.
- It reports 1.5 ms of latency for that lookahead; your DAW compensates for it automatically.
- The sparkle display slows down when Skylift is idle and quiet, to save CPU while the window is open.

## Controls

- **BUILD**: the macro ring. 0 = clean, 1 = full build. During LIFT the ring and percentage climb with the build and show 100% at the drop.
- **LIFT**: runs BUILD from 0 to 1 over the Length you choose (1-32 bars), then drops by itself. Press LIFT again during a build to switch it off: it glides back out with no impact. The build hears beat one, then holds it and cuts it faster and faster, evenly: 1/4, 1/8, 1/16, then 1/32 notes, a quarter of the build each. The repeat never leaves the mix before the drop. The last bar has nothing below 300 Hz, and the impact hits on the 1 of the next bar. The sound never drops out: there is no silent gap before the impact, the filter stops at musical limits (high-pass up to 1 kHz, low-pass down to 400 Hz), and a level guard turns the filtered music up by up to 6 dB so it stays close to your track's level.
- **Drop** (no button; it is a parameter for MIDI or automation): ends a build early and fires the impact on the next line.
- **Filter Rise / Beat Repeat / Pulse / Swoosh / Impact / Space**: how much of each part you hear. Each has a dropdown to pick its style.
- **Beat Repeat** starts on beat 2 of the build, repeating beat one to the drop, and stays punchy: half of it skips the rising filter. "Accelerating" (every preset) steps 1/4, 1/8, 1/16, 1/32 notes, a quarter of the build each; "Late burst" holds 1/4 notes for three quarters of the build, then runs fast. The other styles (triplet, steady 1/8-1/32, half-bar, alt) are for manual use: they do not move in lockstep with the pulse.
- **Pulse** (replaces the snare roll): Noise, Soft, Air, Tight and Wide pulse. A short gated burst of white noise through a rising band-pass, one per repeat slice, starting on the downbeat: 1/4, 1/8, 1/16, then 1/32 notes. It has no pitch, so it fits any key. Every burst is a straight note exactly on the song's grid, and it is kept dry: the Space echo and reverb never repeat it. It gets louder and brighter as the build rises and stops for the drop.
- **Space**: reverb rise, ping-pong echo rise (a straight 1/4-note echo, so every repeat lands on a beat), narrow (stereo closes toward mono so the drop hits wide), or combinations.
- **Curve**: how the build speeds up.
- The sparkles drift on their own when nothing is playing and dance to the audio going into the plugin.

Each change of LIFT's value counts as a press, and each press switches the build on or off, so map a MIDI pad in toggle mode (a momentary pad sends two changes per hit).

## Building on your own Mac (optional)

Needs the free Command Line Tools (`xcode-select --install`) and CMake. Then:

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
```

The plugin is copied to `~/Library/Audio/Plug-Ins/VST3/` and `~/Library/Audio/Plug-Ins/Components/`.
