#pragma once

// Option lists for the dropdowns. The index of each name is the value stored in the parameter.
//   Filter:  0 Off, 1 High-pass, 2 High-pass resonant, 3 Band-pass sweep, 4 Low-pass close, 5 Squeeze
//   Repeat:  0 Off, 1 Accelerating, 2 Triplet accelerating, 3 Steady 1/8, 4 Steady 1/16, 5 Steady 1/32,
//            6 Late burst, 7 Accelerating + pitch up, 8 Half-bar accelerating
//   Swoosh:  0 Off, 1 Noise riser, 2 White wash, 3 Siren, 4 Dual siren, 5 Sub rise
//   Impact:  0 Off, 1 Sub boom, 2 Boom + crash, 3 Crash, 4 Punch, 5 Deep drop
//   Snare:   0 Off, 1 Classic roll, 2 Smooth roll, 3 Clap roll, 4 Trap roll, 5 Tight roll
//   Space:   0 Off, 1 Reverb rise, 2 Echo rise, 3 Narrow, 4 Reverb + narrow, 5 Echo + reverb wash
//   Curve:   0 Linear, 1 Slow start, 2 Fast start, 3 S-curve
//   Length:  0 1 bar, 1 2 bars, 2 4 bars, 3 8 bars, 4 16 bars, 5 32 bars
//
// Loading a preset sets every control (and Snap to Bar), so a preset is a complete, ready build:
// press AUTO BUILD with the song playing and it rises and drops on the bar by itself.
// Every preset is 4, 8 or 16 bars long. Every preset except the single-effect tools starts its
// beat repeat and snare roll with the build.

struct BuildPreset
{
    const char* name;
    int filt, rep, swoosh, impact, snare, space, curve, bars;
    float fAmt, rAmt, sAmt, iAmt, snAmt, spAmt;
};

inline const BuildPreset kPresets[] =
{
    //  name                         filt rep sw  imp sn  sp  crv bars  filter repeat swoosh impact snare  space
    // 1-25: the go-to builds. Start here.
    { "Classic 8-Bar Build",          1,  1,  1,  2,  1,  4,  0,  3,   0.80f, 1.0f, 0.60f, 0.80f, 0.75f, 0.50f },
    { "Festival Main Stage 16",       2,  8,  1,  2,  1,  4,  1,  4,   0.90f, 1.0f, 0.70f, 0.90f, 0.80f, 0.60f },
    { "Big Room Snare Climb",         1,  1,  2,  4,  5,  3,  0,  3,   0.80f, 1.0f, 0.60f, 0.90f, 0.85f, 0.60f },
    { "Pitch-Up Stutter Rise",        2,  7,  1,  2,  1,  4,  3,  3,   0.85f, 1.0f, 0.60f, 0.80f, 0.70f, 0.50f },
    { "Progressive House Lift",       1,  8,  1,  3,  2,  1,  1,  4,   0.75f, 1.0f, 0.50f, 0.70f, 0.60f, 0.60f },
    { "Future Bass Swell",            4,  2,  2,  1,  3,  5,  3,  2,   0.85f, 1.0f, 0.60f, 0.70f, 0.60f, 0.60f },
    { "Trap 4-Bar Hype",              1,  2,  1,  4,  4,  2,  2,  2,   0.70f, 1.0f, 0.50f, 0.90f, 0.80f, 0.50f },
    { "Trance Uplifter",              3,  8,  1,  2,  2,  4,  1,  4,   0.80f, 1.0f, 0.60f, 0.80f, 0.75f, 0.60f },
    { "Dubstep Pre-Drop",             5,  1,  5,  5,  1,  3,  0,  3,   0.80f, 1.0f, 0.60f, 0.95f, 0.75f, 0.70f },
    { "Tech House Tension",           1,  8,  1,  4,  5,  2,  3,  3,   0.70f, 1.0f, 0.40f, 0.70f, 0.60f, 0.50f },
    { "Electro House Scream",         2,  7,  3,  2,  1,  4,  0,  3,   0.90f, 1.0f, 0.80f, 0.90f, 0.80f, 0.50f },
    { "Drum and Bass Rollout",        1,  1,  1,  2,  2,  2,  2,  3,   0.80f, 1.0f, 0.60f, 0.80f, 0.70f, 0.50f },
    { "Pop EDM Pre-Chorus",           1,  8,  2,  3,  3,  1,  3,  2,   0.60f, 1.0f, 0.40f, 0.60f, 0.60f, 0.50f },
    { "Quick 4-Bar Lift",             1,  1,  1,  2,  1,  3,  2,  2,   0.75f, 1.0f, 0.50f, 0.75f, 0.70f, 0.60f },
    { "Hardstyle Rave Build",         2,  1,  3,  4,  5,  4,  2,  3,   0.85f, 1.0f, 0.80f, 0.95f, 0.80f, 0.50f },
    { "Classic 4-Bar Build",          1,  1,  1,  2,  1,  4,  0,  2,   0.80f, 1.0f, 0.60f, 0.80f, 0.75f, 0.50f },
    { "Classic 16-Bar Build",         1,  8,  1,  2,  1,  4,  1,  4,   0.85f, 1.0f, 0.65f, 0.85f, 0.80f, 0.55f },
    { "Anthem Pitch Climb 16",        2,  7,  4,  2,  1,  4,  1,  4,   0.90f, 1.0f, 0.70f, 0.90f, 0.80f, 0.60f },
    { "Clap Roll Lift",               1,  1,  2,  3,  3,  1,  3,  3,   0.70f, 1.0f, 0.50f, 0.70f, 0.75f, 0.50f },
    { "Smooth Roll Swell",            4,  8,  2,  1,  2,  5,  3,  3,   0.80f, 1.0f, 0.60f, 0.70f, 0.70f, 0.60f },
    { "Wide-to-Mono Slam",            1,  1,  1,  4,  5,  3,  2,  3,   0.80f, 1.0f, 0.60f, 0.95f, 0.80f, 0.90f },
    { "Echo Throw Build",             1,  8,  1,  2,  1,  2,  3,  3,   0.75f, 1.0f, 0.50f, 0.80f, 0.70f, 0.70f },
    { "Siren Festival Rise",          2,  1,  4,  2,  5,  4,  0,  4,   0.90f, 1.0f, 0.75f, 0.90f, 0.80f, 0.60f },
    { "Deep Sub Build",               4,  1,  5,  5,  1,  3,  1,  3,   0.85f, 1.0f, 0.70f, 1.00f, 0.70f, 0.60f },
    { "Triplet Trap Climb",           1,  2,  1,  4,  4,  4,  2,  2,   0.70f, 1.0f, 0.50f, 0.90f, 0.80f, 0.50f },
    // 26-54: genre flavours
    { "Euphoric 16-Bar Journey",      1,  8,  1,  2,  2,  4,  1,  4,   0.80f, 1.0f, 0.60f, 0.80f, 0.70f, 0.60f },
    { "Melodic Dubstep Rise",         5,  2,  2,  5,  1,  5,  1,  3,   0.80f, 1.0f, 0.60f, 0.90f, 0.70f, 0.60f },
    { "Riddim Tension",               2,  1,  5,  4,  1,  3,  0,  2,   0.75f, 1.0f, 0.50f, 0.95f, 0.80f, 0.60f },
    { "Brostep Snarl",                3,  7,  3,  2,  5,  3,  0,  3,   0.90f, 1.0f, 0.70f, 0.90f, 0.80f, 0.60f },
    { "Trap Triplet Roll",            1,  2,  1,  4,  4,  2,  0,  2,   0.50f, 1.0f, 0.30f, 0.90f, 0.85f, 0.40f },
    { "Hardcore Frenzy",              2,  1,  3,  2,  5,  3,  2,  2,   0.90f, 1.0f, 0.85f, 0.95f, 0.85f, 0.60f },
    { "Techno Tension Loop",          2,  8,  1,  3,  2,  2,  1,  4,   0.85f, 1.0f, 0.40f, 0.60f, 0.50f, 0.60f },
    { "Deep House Filter Lift",       5,  8,  1,  1,  3,  1,  1,  3,   0.70f, 1.0f, 0.30f, 0.50f, 0.50f, 0.50f },
    { "Bass House Slam",              1,  1,  1,  4,  5,  3,  2,  2,   0.80f, 1.0f, 0.60f, 0.95f, 0.80f, 0.60f },
    { "Dirty House Siren",            3,  1,  4,  2,  3,  4,  2,  2,   0.80f, 1.0f, 0.75f, 0.80f, 0.70f, 0.50f },
    { "Liquid DnB Lift",              4,  8,  2,  1,  2,  5,  3,  3,   0.70f, 1.0f, 0.50f, 0.60f, 0.55f, 0.60f },
    { "Jungle Tension",               3,  2,  1,  4,  2,  2,  2,  2,   0.80f, 1.0f, 0.60f, 0.80f, 0.70f, 0.50f },
    { "Underwater Rise",              4,  1,  5,  5,  2,  1,  3,  3,   1.00f, 1.0f, 0.60f, 0.80f, 0.55f, 0.70f },
    { "Lo-fi Tape Rise",              4,  3,  2,  1,  3,  2,  1,  2,   0.60f, 1.0f, 0.30f, 0.50f, 0.50f, 0.50f },
    { "Cinematic Swell",              3,  8,  5,  5,  2,  5,  1,  4,   0.80f, 1.0f, 0.80f, 1.00f, 0.60f, 0.80f },
    { "Dark Sub Tension",             4,  7,  5,  5,  1,  3,  1,  3,   0.90f, 1.0f, 0.85f, 1.00f, 0.65f, 0.70f },
    { "Phonk Tension",                2,  2,  5,  4,  4,  2,  0,  2,   0.70f, 1.0f, 0.60f, 0.90f, 0.80f, 0.50f },
    { "Moombahton Build",             1,  8,  4,  2,  3,  4,  0,  2,   0.70f, 1.0f, 0.70f, 0.80f, 0.70f, 0.50f },
    { "Latin Club Pre-Drop",          3,  2,  2,  2,  3,  1,  2,  2,   0.70f, 1.0f, 0.60f, 0.80f, 0.70f, 0.50f },
    { "Dance Pop Break",              5,  8,  2,  3,  3,  4,  3,  2,   0.70f, 1.0f, 0.50f, 0.60f, 0.60f, 0.50f },
    { "Disco House Lift",             1,  8,  2,  3,  3,  1,  3,  3,   0.70f, 1.0f, 0.40f, 0.50f, 0.55f, 0.50f },
    { "Synthwave Rise",               4,  8,  1,  1,  2,  5,  1,  3,   0.80f, 1.0f, 0.60f, 0.60f, 0.55f, 0.60f },
    { "Psytrance Hypnotic",           3,  8,  1,  1,  2,  2,  1,  4,   0.80f, 1.0f, 0.50f, 0.60f, 0.60f, 0.60f },
    { "Gabber Stomp",                 2,  1,  3,  4,  5,  3,  2,  2,   1.00f, 1.0f, 0.80f, 1.00f, 0.85f, 0.60f },
    { "Breakbeat Rave Riser",         3,  2,  4,  2,  1,  4,  0,  3,   0.80f, 1.0f, 0.80f, 0.80f, 0.75f, 0.50f },
    { "UK Garage Skip",               5,  2,  2,  4,  3,  2,  3,  2,   0.60f, 1.0f, 0.40f, 0.70f, 0.60f, 0.50f },
    { "Afro House Lift",              1,  8,  2,  1,  3,  1,  3,  3,   0.60f, 1.0f, 0.40f, 0.50f, 0.50f, 0.50f },
    { "Short 4-Bar Hit",              2,  1,  1,  4,  5,  3,  2,  2,   0.80f, 1.0f, 0.60f, 1.00f, 0.80f, 0.60f },
    { "Fake-Out Silence",             1,  1,  1,  0,  1,  4,  2,  2,   0.80f, 1.0f, 0.60f, 0.00f, 0.75f, 0.60f },
    // 55-60: single-effect tools, to layer with your own sounds
    { "Snare Roll Only",              0,  0,  0,  0,  1,  0,  0,  3,   0.00f, 0.0f, 0.00f, 0.00f, 0.85f, 0.00f },
    { "Filter Sweep Only",            2,  0,  0,  0,  0,  0,  1,  3,   1.00f, 0.0f, 0.00f, 0.00f, 0.00f, 0.00f },
    { "Stutter Only",                 0,  1,  0,  0,  0,  0,  0,  2,   0.00f, 1.0f, 0.00f, 0.00f, 0.00f, 0.00f },
    { "Riser Only",                   0,  0,  1,  0,  0,  1,  1,  3,   0.00f, 0.0f, 1.00f, 0.00f, 0.00f, 0.50f },
    { "Space Throw Only",             0,  0,  0,  0,  0,  5,  1,  2,   0.00f, 0.0f, 0.00f, 0.00f, 0.00f, 0.80f },
    { "Impact Only",                  0,  0,  0,  2,  0,  0,  0,  2,   0.00f, 0.0f, 0.00f, 1.00f, 0.00f, 0.00f },
};

inline constexpr int kNumPresets = (int) (sizeof (kPresets) / sizeof (kPresets[0]));
static_assert (kNumPresets == 60, "update the README and the preset ranges when adding presets");
