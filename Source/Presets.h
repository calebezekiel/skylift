#pragma once

// Option lists for the dropdowns. The index of each name is the value stored in the parameter.
//   Filter:  0 Off, 1 High-pass, 2 High-pass resonant, 3 Band-pass sweep, 4 Low-pass close, 5 Squeeze
//   Repeat:  0 Off, 1 Accelerating, 2 Triplet accelerating, 3 Steady 1/8, 4 Steady 1/16, 5 Steady 1/32,
//            6 Late burst, 7 Accelerating x2, 8 Half-bar accelerating, 9 Classic (bar replay: the 0.9 plan),
//            10 Dotted climb (3:4), 11 Tresillo climb (3-3-2), 12 Euclid climb (5 of 8), 13 Octave arp, 14 Slow burn
//            Presets use 1 (Accelerating: 1/2 notes for 4 bars, then twice as fast every 2 bars to the
//            drop) and 7 (Accelerating x2: the same from 1/4 notes; preset 2 and a few others). See
//            makePlan in PluginProcessor.cpp. The others are manual-only styles.
//   Swoosh:  0 Off, 1 Noise riser, 2 White wash, 3 Siren, 4 Dual siren, 5 Sub rise
//   Impact:  0 Off, 1 Sub boom, 2 Boom + crash, 3 Crash, 4 Punch, 5 Deep drop
//   snare / snAmt: unused (the snare and the pulse that replaced it were removed at the owner's
//            request; the fields and parameter IDs stay so saved projects still load). Always 0.
//   Space:   0 Off, 1 Reverb rise, 2 Echo rise (straight 1/4-note echo, on the beat), 3 Narrow, 4 Reverb + narrow, 5 Echo + reverb wash
//   Curve:   0 Linear, 1 Slow start, 2 Fast start, 3 S-curve
//   Length:  0 1 bar, 1 2 bars, 2 4 bars, 3 8 bars, 4 16 bars, 5 32 bars
//
// Loading a preset sets every control except the Length and Division (and Snap to Bar), so a preset is a complete, ready build:
// press LIFT with the song playing and it rises and lands on the 1 after the build by itself.
// Loading a preset does NOT change the Length (owner, 2026-12-11: it stays as you set it; the
// default is 4 bars). The `bars` field is the length each preset is tuned and checked at (4 bars).
// The steps keep their proportions at any length: half on half notes, a quarter on quarter notes,
// an eighth on eighth notes, then the build's first bar once more (8 bars: 4 + 2 + 1 + 1). The last bar of every Lift build has nothing below 300 Hz, then the impact on the 1.

inline const char* const kPresetCategories[] = {
    "Essentials",
    "Festival & Big Room",
    "House & Techno",
    "Bass, Dubstep & Trap",
    "Melodic, Trance & Pop",
    "Next-Gen",
    "Tools"
};
inline constexpr int kNumPresetCategories = 7;

struct BuildPreset
{
    const char* name;
    int cat; // index into kPresetCategories
    int filt, rep, swoosh, impact, snare, space, curve, bars;
    float fAmt, rAmt, sAmt, iAmt, snAmt, spAmt;
};

inline const BuildPreset kPresets[] =
{
    //  name                          cat  filt rep sw  imp sn  sp  crv bars  filter repeat swoosh impact snare  space
    // ---- Essentials ----
    { "Classic Build",                 0,  1,  1,  1,  2,  0,  4,  0,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.50f },
    { "Classic Bar Replay",            0,  1,  9,  1,  4,  0,  4,  0,  2,   0.80f, 1.00f, 0.60f, 0.85f, 0.00f, 0.50f },
    { "Classic Smooth Build",          0,  1,  1,  1,  2,  0,  4,  3,  2,   0.85f, 1.00f, 0.65f, 0.85f, 0.00f, 0.55f },
    { "Quick Lift",                    0,  1,  7,  1,  2,  0,  3,  2,  2,   0.75f, 1.00f, 0.50f, 0.75f, 0.00f, 0.60f },
    { "Stutter Rise",                  0,  2,  1,  1,  2,  0,  4,  3,  2,   0.85f, 1.00f, 0.60f, 0.80f, 0.00f, 0.50f },
    { "Big Room Climb",                0,  1,  10,  2,  4,  0,  3,  0,  2,   0.80f, 1.00f, 0.60f, 0.90f, 0.00f, 0.60f },
    { "Airy Lift",                     0,  1,  14,  2,  3,  0,  1,  3,  2,   0.70f, 1.00f, 0.50f, 0.75f, 0.00f, 0.50f },
    { "Smooth Swell",                  0,  4,  14,  2,  1,  0,  5,  3,  2,   0.80f, 1.00f, 0.60f, 0.75f, 0.00f, 0.60f },
    { "Wide-to-Mono Slam",             0,  1,  1,  1,  4,  0,  3,  2,  2,   0.80f, 1.00f, 0.60f, 0.95f, 0.00f, 0.90f },
    { "Echo Throw Build",              0,  1,  1,  1,  2,  0,  2,  3,  2,   0.75f, 1.00f, 0.50f, 0.80f, 0.00f, 0.70f },
    { "Tight Climb",                   0,  1,  7,  1,  4,  0,  4,  2,  2,   0.70f, 1.00f, 0.50f, 0.90f, 0.00f, 0.50f },
    { "Deep Sub Build",                0,  4,  1,  5,  5,  0,  3,  3,  2,   0.85f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    { "Siren Rise",                    0,  2,  1,  4,  2,  0,  4,  3,  2,   0.85f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    { "Classic Tension",               0,  1,  1,  1,  2,  0,  4,  0,  2,   0.80f, 1.00f, 0.55f, 0.80f, 0.00f, 0.55f },
    { "Late Burst Build",              0,  1,  1,  1,  4,  0,  3,  3,  2,   0.80f, 1.00f, 0.65f, 0.90f, 0.00f, 0.60f },
    { "One-Click Anthem",              0,  2,  1,  4,  2,  0,  4,  3,  2,   0.90f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    // ---- Festival & Big Room ----
    { "Festival Main Stage",           1,  2,  1,  1,  2,  0,  4,  3,  2,   0.90f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    { "Big Room Drop Prep",            1,  1,  1,  1,  4,  0,  3,  0,  2,   0.85f, 1.00f, 0.65f, 0.95f, 0.00f, 0.60f },
    { "Electro House Scream",          1,  2,  1,  3,  2,  0,  4,  0,  2,   0.90f, 1.00f, 0.80f, 0.90f, 0.00f, 0.50f },
    { "Hardstyle Rave Build",          1,  2,  1,  3,  4,  0,  4,  2,  2,   0.85f, 1.00f, 0.80f, 0.95f, 0.00f, 0.50f },
    { "Anthem Climb",                  1,  2,  1,  4,  2,  0,  4,  3,  2,   0.90f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    { "Stadium Lift",                  1,  1,  1,  2,  2,  0,  4,  3,  2,   0.80f, 1.00f, 0.60f, 0.90f, 0.00f, 0.60f },
    { "Mainstage Mono Slam",           1,  1,  1,  4,  4,  0,  3,  2,  2,   0.85f, 1.00f, 0.70f, 1.00f, 0.00f, 0.85f },
    { "Festival Siren Rise",           1,  2,  1,  4,  2,  0,  4,  0,  2,   0.90f, 1.00f, 0.75f, 0.90f, 0.00f, 0.60f },
    { "Hands-Up Uplifter",             1,  3,  13,  1,  2,  0,  4,  3,  2,   0.85f, 1.00f, 0.65f, 0.85f, 0.00f, 0.60f },
    { "Gabber Stomp",                  1,  2,  1,  3,  4,  0,  3,  2,  2,   0.95f, 1.00f, 0.80f, 1.00f, 0.00f, 0.60f },
    { "Hardcore Frenzy",               1,  2,  7,  3,  2,  0,  3,  2,  2,   0.90f, 1.00f, 0.85f, 0.95f, 0.00f, 0.60f },
    { "Rave Horn Climb",               1,  2,  1,  3,  4,  0,  3,  0,  2,   0.85f, 1.00f, 0.85f, 0.95f, 0.00f, 0.55f },
    { "Big Room Tension",              1,  1,  1,  1,  4,  0,  3,  0,  2,   0.80f, 1.00f, 0.55f, 0.95f, 0.00f, 0.55f },
    { "Laser Show Lift",               1,  3,  1,  4,  2,  0,  5,  3,  2,   0.85f, 1.00f, 0.70f, 0.90f, 0.00f, 0.65f },
    // ---- House & Techno ----
    { "Progressive House Lift",        2,  1,  13,  1,  3,  0,  1,  3,  2,   0.75f, 1.00f, 0.50f, 0.70f, 0.00f, 0.60f },
    { "Tech House Tension",            2,  1,  1,  1,  4,  0,  2,  3,  2,   0.70f, 1.00f, 0.40f, 0.70f, 0.00f, 0.50f },
    { "Bass House Slam",               2,  1,  1,  5,  4,  0,  3,  2,  2,   0.80f, 1.00f, 0.60f, 0.95f, 0.00f, 0.60f },
    { "Dirty House Siren",             2,  3,  11,  4,  2,  0,  4,  2,  2,   0.80f, 1.00f, 0.75f, 0.80f, 0.00f, 0.50f },
    { "Deep House Filter Lift",        2,  5,  1,  1,  1,  0,  1,  3,  2,   0.70f, 1.00f, 0.30f, 0.60f, 0.00f, 0.50f },
    { "Disco House Lift",              2,  1,  1,  2,  3,  0,  1,  3,  2,   0.70f, 1.00f, 0.40f, 0.60f, 0.00f, 0.50f },
    { "Afro House Lift",               2,  1,  10,  2,  1,  0,  1,  3,  2,   0.60f, 1.00f, 0.40f, 0.60f, 0.00f, 0.50f },
    { "Techno Tension Loop",           2,  2,  12,  1,  3,  0,  2,  3,  2,   0.85f, 1.00f, 0.40f, 0.65f, 0.00f, 0.60f },
    { "Peak-Time Techno Rise",         2,  2,  1,  2,  4,  0,  4,  0,  2,   0.85f, 1.00f, 0.55f, 0.80f, 0.00f, 0.60f },
    { "UK Garage Skip",                2,  5,  10,  2,  4,  0,  2,  3,  2,   0.60f, 1.00f, 0.40f, 0.70f, 0.00f, 0.50f },
    { "Minimal Tension",               2,  5,  1,  2,  1,  0,  2,  3,  2,   0.60f, 1.00f, 0.30f, 0.60f, 0.00f, 0.50f },
    { "Melodic Techno Swell",          2,  3,  14,  2,  1,  0,  5,  3,  2,   0.75f, 1.00f, 0.55f, 0.70f, 0.00f, 0.65f },
    { "Jackin' Climb",                 2,  1,  1,  2,  4,  0,  3,  2,  2,   0.75f, 1.00f, 0.45f, 0.85f, 0.00f, 0.55f },
    { "Underground Filter Run",        2,  4,  1,  1,  4,  0,  2,  0,  2,   0.80f, 1.00f, 0.45f, 0.80f, 0.00f, 0.55f },
    // ---- Bass, Dubstep & Trap ----
    { "Dubstep Pre-Drop",              3,  5,  1,  5,  5,  0,  3,  0,  2,   0.80f, 1.00f, 0.60f, 0.95f, 0.00f, 0.70f },
    { "Riddim Tension",                3,  2,  1,  5,  4,  0,  3,  0,  2,   0.75f, 1.00f, 0.50f, 0.95f, 0.00f, 0.60f },
    { "Brostep Snarl",                 3,  3,  1,  3,  2,  0,  3,  0,  2,   0.90f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    { "Melodic Dubstep Rise",          3,  5,  13,  2,  5,  0,  5,  3,  2,   0.80f, 1.00f, 0.60f, 0.90f, 0.00f, 0.60f },
    { "Trap Hype",                     3,  1,  11,  1,  4,  0,  2,  2,  2,   0.70f, 1.00f, 0.50f, 0.90f, 0.00f, 0.50f },
    { "Trap Build",                    3,  1,  1,  1,  4,  0,  2,  0,  2,   0.55f, 1.00f, 0.30f, 0.90f, 0.00f, 0.40f },
    { "Phonk Tension",                 3,  2,  11,  5,  4,  0,  2,  0,  2,   0.70f, 1.00f, 0.60f, 0.90f, 0.00f, 0.50f },
    { "Drum and Bass Rollout",         3,  1,  7,  1,  2,  0,  2,  2,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.50f },
    { "Liquid DnB Lift",               3,  4,  1,  2,  1,  0,  5,  3,  2,   0.70f, 1.00f, 0.50f, 0.65f, 0.00f, 0.60f },
    { "Jungle Tension",                3,  3,  12,  1,  4,  0,  2,  2,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.50f },
    { "Neuro Pressure",                3,  2,  12,  5,  5,  0,  3,  0,  2,   0.85f, 1.00f, 0.65f, 1.00f, 0.00f, 0.60f },
    { "Dark Sub Tension",              3,  4,  1,  5,  5,  0,  3,  3,  2,   0.90f, 1.00f, 0.80f, 1.00f, 0.00f, 0.65f },
    { "Hybrid Trap Siren",             3,  2,  1,  4,  4,  0,  4,  2,  2,   0.80f, 1.00f, 0.70f, 0.95f, 0.00f, 0.55f },
    { "Halftime Heavy",                3,  5,  1,  5,  5,  0,  3,  3,  2,   0.80f, 1.00f, 0.65f, 1.00f, 0.00f, 0.60f },
    { "Wobble Wind-Up",                3,  3,  1,  5,  5,  0,  3,  0,  2,   0.85f, 1.00f, 0.70f, 0.95f, 0.00f, 0.60f },
    { "Midtempo Stomp",                3,  2,  1,  5,  4,  0,  3,  0,  2,   0.80f, 1.00f, 0.60f, 0.95f, 0.00f, 0.60f },
    // ---- Melodic, Trance & Pop ----
    { "Trance Uplifter",               4,  3,  1,  1,  2,  0,  4,  3,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.60f },
    { "Euphoric Journey",              4,  1,  1,  1,  2,  0,  4,  3,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.60f },
    { "Future Bass Swell",             4,  4,  1,  2,  1,  0,  5,  3,  2,   0.85f, 1.00f, 0.60f, 0.70f, 0.00f, 0.60f },
    { "Pop EDM Pre-Chorus",            4,  1,  1,  2,  3,  0,  1,  3,  2,   0.60f, 1.00f, 0.40f, 0.65f, 0.00f, 0.50f },
    { "Dance Pop Break",               4,  5,  1,  2,  3,  0,  4,  3,  2,   0.70f, 1.00f, 0.50f, 0.65f, 0.00f, 0.50f },
    { "Moombahton Build",              4,  1,  1,  4,  2,  0,  4,  0,  2,   0.70f, 1.00f, 0.70f, 0.80f, 0.00f, 0.50f },
    { "Latin Club Pre-Drop",           4,  3,  1,  2,  2,  0,  1,  2,  2,   0.70f, 1.00f, 0.60f, 0.80f, 0.00f, 0.50f },
    { "Synthwave Rise",                4,  4,  1,  1,  1,  0,  5,  3,  2,   0.80f, 1.00f, 0.60f, 0.65f, 0.00f, 0.60f },
    { "Psytrance Hypnotic",            4,  3,  1,  1,  1,  0,  2,  3,  2,   0.80f, 1.00f, 0.50f, 0.65f, 0.00f, 0.60f },
    { "Cinematic Swell",               4,  3,  1,  5,  5,  0,  5,  3,  2,   0.80f, 1.00f, 0.75f, 1.00f, 0.00f, 0.75f },
    { "Lo-fi Tape Rise",               4,  4,  1,  2,  1,  0,  2,  3,  2,   0.60f, 1.00f, 0.30f, 0.55f, 0.00f, 0.50f },
    { "Melodic Bass Bloom",            4,  4,  1,  2,  5,  0,  5,  3,  2,   0.80f, 1.00f, 0.60f, 0.85f, 0.00f, 0.65f },
    { "Vocal Chop Lift",               4,  1,  1,  2,  3,  0,  4,  3,  2,   0.70f, 1.00f, 0.45f, 0.70f, 0.00f, 0.55f },
    { "Uplifting Trance Gate",         4,  3,  1,  1,  2,  0,  4,  3,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.60f },
    { "Radio Edit Lift",               4,  1,  1,  2,  3,  0,  1,  3,  2,   0.65f, 1.00f, 0.40f, 0.65f, 0.00f, 0.50f },
    { "Sunset Progressive",            4,  1,  1,  2,  1,  0,  5,  3,  2,   0.70f, 1.00f, 0.50f, 0.70f, 0.00f, 0.65f },
    // ---- Next-Gen ----
    { "Gravity Flip",                  5,  4,  1,  5,  5,  0,  3,  3,  2,   0.90f, 1.00f, 0.75f, 1.00f, 0.00f, 0.65f },
    { "Hyperdrive",                    5,  2,  1,  4,  4,  0,  4,  2,  2,   0.85f, 1.00f, 0.80f, 0.95f, 0.00f, 0.60f },
    { "Vacuum Seal",                   5,  5,  1,  1,  4,  0,  3,  0,  2,   0.85f, 1.00f, 0.65f, 1.00f, 0.00f, 0.90f },
    { "Prism Split",                   5,  3,  1,  4,  2,  0,  5,  3,  2,   0.80f, 1.00f, 0.70f, 0.85f, 0.00f, 0.70f },
    { "Time Warp",                     5,  2,  1,  2,  5,  0,  5,  3,  2,   0.85f, 1.00f, 0.65f, 0.95f, 0.00f, 0.70f },
    { "Quantum Stutter",               5,  1,  1,  3,  4,  0,  4,  2,  2,   0.80f, 1.00f, 0.65f, 0.95f, 0.00f, 0.60f },
    { "Black Hole",                    5,  4,  1,  5,  5,  0,  5,  3,  2,   1.00f, 1.00f, 0.80f, 1.00f, 0.00f, 0.80f },
    { "Neon Pulse",                    5,  1,  1,  4,  4,  0,  2,  0,  2,   0.80f, 1.00f, 0.70f, 0.90f, 0.00f, 0.60f },
    { "Echo Chamber Ascent",           5,  3,  1,  1,  2,  0,  5,  3,  2,   0.75f, 1.00f, 0.55f, 0.85f, 0.00f, 0.85f },
    { "Zero-G Float",                  5,  4,  1,  2,  1,  0,  1,  3,  2,   0.80f, 1.00f, 0.60f, 0.80f, 0.00f, 0.75f },
    { "Shockwave",                     5,  2,  1,  3,  4,  0,  3,  2,  2,   0.90f, 1.00f, 0.80f, 1.00f, 0.00f, 0.75f },
    { "Afterburner",                   5,  1,  1,  4,  2,  0,  4,  2,  2,   0.85f, 1.00f, 0.85f, 0.95f, 0.00f, 0.60f },
    { "Stereo Implosion",              5,  1,  1,  1,  4,  0,  3,  3,  2,   0.80f, 1.00f, 0.60f, 0.95f, 0.00f, 1.00f },
    { "Double-Time Illusion",          5,  2,  1,  1,  4,  0,  4,  0,  2,   0.80f, 1.00f, 0.60f, 0.95f, 0.00f, 0.60f },
    // ---- Tools ----
    { "Repeat + Filter",               6,  1,  1,  0,  0,  0,  0,  3,  2,   0.70f, 1.00f, 0.00f, 0.00f, 0.00f, 0.00f },
    { "Repeat + Impact",               6,  0,  1,  0,  2,  0,  0,  0,  2,   0.00f, 1.00f, 0.00f, 0.85f, 0.00f, 0.00f },
    { "Filter Sweep Only",             6,  1,  0,  0,  0,  0,  0,  3,  2,   0.65f, 0.00f, 0.00f, 0.00f, 0.00f, 0.00f },
    { "Stutter Only",                  6,  0,  1,  0,  0,  0,  0,  0,  2,   0.00f, 1.00f, 0.00f, 0.00f, 0.00f, 0.00f },
    { "Riser Only",                    6,  0,  0,  1,  0,  0,  1,  3,  2,   0.00f, 0.00f, 1.00f, 0.00f, 0.00f, 0.50f },
    { "Space Throw Only",              6,  0,  0,  0,  0,  0,  5,  3,  2,   0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 0.80f },
    { "Impact Only",                   6,  0,  0,  0,  2,  0,  0,  0,  2,   0.00f, 0.00f, 0.00f, 1.00f, 0.00f, 0.00f },
    { "Fake-Out (No Drop)",            6,  1,  1,  1,  0,  0,  4,  2,  2,   0.80f, 1.00f, 0.60f, 0.00f, 0.00f, 0.60f },
    { "Sub Boom Only",                 6,  0,  0,  0,  1,  0,  0,  0,  2,   0.00f, 0.00f, 0.00f, 1.00f, 0.00f, 0.00f },
    { "Mono Collapse Only",            6,  0,  0,  0,  0,  0,  3,  3,  2,   0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 0.90f },
};

inline constexpr int kNumPresets = (int) (sizeof (kPresets) / sizeof (kPresets[0]));
static_assert (kNumPresets == 100, "update the README and the preset ranges when adding presets");
