#pragma once

// Option lists for the dropdowns. The index of each name is the value stored in the parameter.
//   Filter:  0 Off, 1 High-pass, 2 High-pass resonant, 3 Band-pass sweep, 4 Low-pass close, 5 Squeeze
//   Repeat:  0 Off, 1 Accelerating, 2 Triplet accelerating, 3 Steady 1/8, 4 Steady 1/16, 5 Steady 1/32, 6 Late burst
//   Swoosh:  0 Off, 1 Noise riser, 2 White wash, 3 Siren, 4 Dual siren, 5 Sub rise
//   Impact:  0 Off, 1 Sub boom, 2 Boom + crash, 3 Crash, 4 Punch, 5 Deep drop
//   Curve:   0 Linear, 1 Slow start, 2 Fast start, 3 S-curve
//   Length:  0 1 bar, 1 2 bars, 2 4 bars, 3 8 bars, 4 16 bars, 5 32 bars, 6 64 bars (presets only use 0-5)

struct BuildPreset
{
    const char* name;
    int filt, rep, swoosh, impact, curve, bars;
    float fAmt, rAmt, sAmt, iAmt;
};

inline const BuildPreset kPresets[50] =
{
    // 1-15: the essentials. These follow the classic structure used in most club and festival
    // builds: a snare-style roll that speeds up (quarters, 8ths, 16ths, 32nds), a resonant high-pass
    // rise, a noise riser, and an impact on the downbeat. Start here if you are new.
    { "Classic 8-Bar Riser",      1, 1, 1, 2, 0, 3, 0.8f, 1.0f, 0.6f, 0.6f },
    { "Festival 16-Bar Epic",     2, 1, 1, 2, 1, 4, 0.9f, 1.0f, 0.8f, 0.8f },
    { "Big Room Drop Prep",       1, 4, 2, 2, 0, 3, 0.8f, 0.9f, 0.7f, 0.8f },
    { "Main Stage Anthem",        2, 1, 4, 2, 3, 4, 0.9f, 0.9f, 0.7f, 0.8f },
    { "Trap 4-Bar Build",         1, 2, 1, 4, 2, 2, 0.7f, 1.0f, 0.6f, 0.8f },
    { "Future Bass Swell",        4, 0, 2, 1, 3, 2, 0.9f, 0.0f, 0.7f, 0.6f },
    { "Progressive Slow Burn",    1, 6, 1, 5, 1, 5, 0.7f, 0.8f, 0.5f, 0.7f },
    { "Trance Uplift",            3, 2, 3, 1, 3, 3, 0.8f, 0.8f, 0.6f, 0.6f },
    { "Tech House Roll",          1, 3, 1, 4, 0, 3, 0.7f, 0.7f, 0.4f, 0.6f },
    { "Electro House Scream",     2, 1, 3, 2, 0, 3, 0.9f, 0.9f, 0.9f, 0.8f },
    { "Drum and Bass Rollout",    1, 4, 1, 2, 1, 3, 0.8f, 0.8f, 0.6f, 0.7f },
    { "Pop-EDM Pre-Chorus",       1, 3, 2, 1, 3, 2, 0.6f, 0.5f, 0.5f, 0.5f },
    { "Radio Quick Lift",         1, 1, 1, 1, 0, 1, 0.7f, 0.8f, 0.5f, 0.5f },
    { "Two-Bar Quick Roll",       0, 1, 0, 4, 0, 1, 0.0f, 1.0f, 0.0f, 0.7f },
    { "Hardstyle Rave Build",     2, 4, 3, 2, 2, 3, 0.8f, 1.0f, 0.8f, 0.8f },
    // 16-50: genre flavours and single-effect tools
    { "Euphoric Trance Lift",     1, 2, 4, 5, 1, 4, 0.8f, 0.7f, 0.7f, 0.7f },
    { "Melodic Dubstep Rise",     5, 1, 2, 5, 1, 3, 0.8f, 0.8f, 0.6f, 0.9f },
    { "Riddim Tension",           2, 3, 5, 4, 0, 2, 0.7f, 1.0f, 0.5f, 0.9f },
    { "Brostep Snarl Build",      3, 1, 3, 2, 0, 2, 0.9f, 0.9f, 0.8f, 0.9f },
    { "Trap Triplet Roll",        0, 2, 0, 4, 0, 2, 0.0f, 1.0f, 0.0f, 0.8f },
    { "Hardcore Frenzy",          2, 5, 3, 2, 2, 2, 0.9f, 1.0f, 0.9f, 0.9f },
    { "Techno Tension Loop",      2, 4, 0, 0, 1, 4, 0.9f, 0.7f, 0.0f, 0.0f },
    { "Minimal Filter Sweep",     1, 0, 0, 0, 0, 3, 0.9f, 0.0f, 0.0f, 0.0f },
    { "Deep House Filter Lift",   5, 0, 1, 1, 1, 3, 0.7f, 0.0f, 0.3f, 0.4f },
    { "Dirty House Siren",        3, 4, 4, 2, 2, 2, 0.8f, 0.8f, 0.8f, 0.8f },
    { "Bass House Slam",          1, 5, 1, 4, 2, 2, 0.8f, 0.9f, 0.6f, 0.9f },
    { "Liquid DnB Lift",          4, 0, 2, 1, 3, 3, 0.7f, 0.0f, 0.5f, 0.5f },
    { "Jungle Tension",           3, 2, 1, 4, 2, 2, 0.8f, 0.8f, 0.6f, 0.7f },
    { "Underwater Rise",          4, 0, 5, 5, 3, 3, 1.0f, 0.0f, 0.6f, 0.7f },
    { "Lo-fi Tape Rise",          4, 3, 2, 1, 1, 2, 0.6f, 0.4f, 0.3f, 0.4f },
    { "Cinematic Swell",          3, 0, 5, 5, 1, 4, 0.8f, 0.0f, 0.8f, 1.0f },
    { "Dark Tension Sub Rise",    4, 6, 5, 5, 1, 3, 0.9f, 0.6f, 0.9f, 1.0f },
    { "Dark Phonk Tension",       2, 2, 5, 4, 0, 2, 0.7f, 0.8f, 0.6f, 0.9f },
    { "Moombahton Build",         1, 3, 4, 2, 0, 2, 0.7f, 0.8f, 0.7f, 0.7f },
    { "Latin Club Pre-Drop",      3, 2, 2, 2, 2, 2, 0.7f, 0.8f, 0.6f, 0.7f },
    { "Dance Pop Break Build",    5, 3, 2, 1, 3, 2, 0.7f, 0.6f, 0.5f, 0.6f },
    { "Disco House Lift",         1, 0, 2, 1, 3, 3, 0.7f, 0.0f, 0.4f, 0.4f },
    { "Synthwave Rise",           4, 0, 1, 1, 1, 3, 0.8f, 0.0f, 0.6f, 0.6f },
    { "Psytrance Hypnotic",       3, 4, 1, 1, 1, 4, 0.8f, 0.7f, 0.5f, 0.6f },
    { "Gabber Stomp Build",       2, 5, 3, 4, 2, 2, 1.0f, 1.0f, 0.8f, 1.0f },
    { "Breakbeat Rave Riser",     3, 2, 4, 2, 0, 3, 0.8f, 0.8f, 0.8f, 0.7f },
    { "UK Garage Skip",           5, 2, 2, 4, 3, 2, 0.6f, 0.7f, 0.4f, 0.6f },
    { "Afro House Lift",          1, 3, 2, 1, 3, 3, 0.6f, 0.5f, 0.4f, 0.5f },
    { "Hybrid Trap 1-Bar Hit",    2, 5, 1, 4, 2, 0, 0.8f, 1.0f, 0.6f, 1.0f },
    { "Last-Second Fake-Out",     1, 6, 1, 0, 2, 1, 0.8f, 1.0f, 0.6f, 0.0f },
    { "Instant Tension",          2, 5, 3, 4, 2, 0, 0.9f, 1.0f, 0.8f, 0.8f },
    { "Slow Sweep Only",          1, 0, 0, 0, 1, 4, 1.0f, 0.0f, 0.0f, 0.0f },
    { "Stutter Only",             0, 1, 0, 0, 0, 2, 0.0f, 1.0f, 0.0f, 0.0f },
    { "Riser Only",               0, 0, 1, 0, 1, 3, 0.0f, 0.0f, 1.0f, 0.0f },
    { "Boom Drop Only",           0, 0, 0, 5, 0, 2, 0.0f, 0.0f, 0.0f, 1.0f },
};
