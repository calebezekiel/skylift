#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"
#include <limits>

namespace
{
    // Swoosh versions (0.9: built from the track itself). Each mixes:
    //  - noise through a rising filter, stereo, breathing with the track's own hits
    //  - SWELL: the track's own sound (the repeat) through a rising high-pass into a long, bright
    //    reverb, so the riser is made of the song's notes and grows into the drop
    //  - ENDLESS RISE: a Shepard tone (octaves gliding up forever, never topping out), pitched
    //    on the song's root as heard during the build
    //  - a rising sine (Sub rise only)
    struct SwooshDef { float noiseGain, noiseLo, noiseHi; bool noiseHp; float sineGain, sineLo, sineHi, sine2Gain;
                       float swellGain, shepGain; };
    const SwooshDef kSwoosh[6] =
    {
        //  noise  lo      hi      hp     sine  lo     hi      sine2  swell  shepard
        { 0.00f,  300.f,  9000.f, false, 0.00f, 300.f, 2400.f, 0.00f, 0.00f, 0.00f }, // Off
        { 0.45f,  400.f, 12000.f, false, 0.00f, 300.f, 2400.f, 0.00f, 0.55f, 0.00f }, // Noise riser (noise + swell)
        { 0.55f, 1500.f, 14000.f, true,  0.00f, 300.f, 2400.f, 0.00f, 0.75f, 0.00f }, // White wash (air + big swell)
        { 0.15f,  500.f, 10000.f, false, 0.00f, 250.f, 3000.f, 0.00f, 0.35f, 0.90f }, // Endless rise (Shepard)
        { 0.25f,  500.f, 12000.f, false, 0.00f, 250.f, 3000.f, 0.00f, 0.60f, 0.58f }, // Endless rise + swell
        { 0.25f,   80.f,  2500.f, false, 0.45f,  40.f,  400.f, 0.00f, 0.30f, 0.00f }, // Sub rise
    };

    // Impact versions. Each is a pitched boom (saturated so small speakers play it too), a click
    // on the 1, a bright crash tail, a reverb tail, and a short duck of the music under the hit.
    struct ImpactDef { float boom, f0, f1, fRate, envRate, drive, click, crash, crashRate, verb, duck; };
    const ImpactDef kImpact[6] =
    {
        // boom   f0     f1    fRate env   drive click crash crRate verb  duck
        { 0.00f, 140.f, 45.f, 10.f, 3.0f, 1.0f, 0.0f, 0.00f, 2.0f, 0.00f, 0.0f }, // Off
        { 0.70f, 120.f, 45.f, 10.f, 2.6f, 1.8f, 0.3f, 0.06f, 4.0f, 0.20f, 0.35f }, // Sub boom
        { 0.85f, 120.f, 45.f, 10.f, 2.8f, 1.6f, 0.3f, 0.18f, 1.8f, 0.25f, 0.35f }, // Boom + crash
        { 0.30f, 120.f, 55.f, 12.f, 5.0f, 1.5f, 0.35f, 0.40f, 1.3f, 0.30f, 0.3f }, // Crash
        { 0.95f, 140.f, 50.f, 28.f, 6.0f, 2.2f, 0.3f, 0.10f, 4.5f, 0.15f, 0.35f }, // Punch
        { 0.60f, 110.f, 30.f,  4.f, 1.3f, 1.8f, 0.5f, 0.18f, 2.5f, 0.30f, 0.35f }, // Deep drop
    };
    constexpr float kImpactLevel = 0.32f; // blends with the drop instead of burying it (IMPACT BLEND check)

    inline float shapeCurve (int c, float b)
    {
        switch (c)
        {
            case 1:  return b * b;                          // slow start
            case 2:  return 1.f - (1.f - b) * (1.f - b);    // fast start
            case 3:  return b * b * (3.f - 2.f * b);        // S-curve
            default: return b;                              // linear
        }
    }

    // ---- THE STEP PLAN (the beat repeat's schedule; the other effects rise with it) ----
    // Repeat steps of the plan styles: 1 = 1 bar, 2 = 1/2, 3 = 1/4, 4 = 1/8, 5 = 1/16, 6 = 1/32 note
    // (the same numbers as the Division choices). Every slice restarts the start of the build.
    // A LIFT build (the owner's demo, 2026-12-11, 120 BPM, 8 bars): half notes for the first half
    // (the first slice is just the track), quarter notes for the next quarter, eighth notes for
    // the next eighth, then the build's first bar once more straight through (one slice of up to a
    // bar), then the drop. The Build knob by hand: even quarters of 1/4, 1/8, 1/16, 1/32.
    // The last bar of a Lift build has nothing below 300 Hz; the repeat never stops before the drop.
    // A plan is a list of segments: segment k runs from e[k] to e[k + 1] beats into the build with
    // repeat step st[k].
    struct StepPlan { int n = 4; double e[9] {}; int st[8] { 3, 4, 5, 6 }; double cut = 1.0e9; };

    // the largest of bar / beat / half / quarter beat that fits in x
    inline double gridFor (double x, double barBeats)
    {
        for (double g : { barBeats, 1.0, 0.5, 0.25 })
            if (x >= g - 1.0e-9) return g;
        return 0.25;
    }
    inline double floorTo (double x, double g) { return std::floor (x / g + 1.0e-9) * g; }

    // beats per slice of a plan step (1..6)
    inline double stepBeats (int step, double barBeats)
    {
        static const double u[6] = { 0.0, 2.0, 1.0, 0.5, 0.25, 0.125 };
        const int i = juce::jlimit (1, 6, step);
        return i == 1 ? barBeats : u[i - 1];
    }

    // shape 0 = a Lift build; shape 2 = even quarters (the Build knob: each quarter of its travel
    // is one step); shape 1 = late burst (three quarters on 1/4 notes, then 1/8, 1/16, 1/32 a
    // twelfth each; manual only).
    // A Lift build of 8 bars or more (the owner, 2026-12-12): the base rate for 4 bars, then twice
    // as fast every 2 bars to the drop, last 2 bars included (Accelerating: 1/2, 1/4, 1/8, 1/16,
    // then 1/32 to the end; Accelerating x2 starts at 1/4). Shorter builds keep the 8-bar build's
    // proportions: the base rate for half, twice as fast for a quarter, 4x for the last quarter.
    inline StepPlan makePlan (int shape, double len, double barBeats, bool lowCutBar, int baseStep = 2)
    {
        StepPlan p;
        auto quarters = [&] (double a, double b, double c)
        {
            p.n = 4; p.e[0] = 0.0; p.e[1] = a; p.e[2] = b; p.e[3] = c; p.e[4] = len;
            p.st[0] = 3; p.st[1] = 4; p.st[2] = 5; p.st[3] = 6;
        };
        if (shape == 1)
        {
            const double g = gridFor (len / 12.0, barBeats);
            quarters (floorTo (len * 0.75, g), floorTo (len * (0.75 + 1.0 / 12.0), g), floorTo (len * (0.75 + 2.0 / 12.0), g));
        }
        else if (shape == 2)
        {
            const double g = gridFor (len / 4.0, barBeats);
            quarters (floorTo (len * 0.25, g), floorTo (len * 0.5, g), floorTo (len * 0.75, g));
        }
        else if (shape == 3 && len >= 8.0 * barBeats - 1.0e-9)
        {
            // "Classic (bar replay)", the 0.9 plan: half notes for 4 bars, twice as fast every 2 bars,
            // and the last bar replays the build's first bar straight
            const double last = len - barBeats;
            p.n = 0;
            double t = 0.0;
            auto add = [&] (double to, int step)
            {
                to = juce::jmin (to, last);
                if (to <= t + 1.0e-9) return;
                p.e[p.n] = t; p.st[p.n] = step; ++p.n; t = to;
            };
            add (4.0 * barBeats, 2); add (6.0 * barBeats, 3); add (8.0 * barBeats, 4); add (10.0 * barBeats, 5);
            add (last, 6);
            p.e[p.n] = last; p.st[p.n] = 1; ++p.n;
            p.e[p.n] = len;
        }
        else if (shape == 3)
        {
            const double g = gridFor (len / 8.0, barBeats);
            const double s4 = floorTo (len * 0.875, g);
            int last = 4;
            for (int k = 1; k <= 4; ++k)
                if (stepBeats (k, barBeats) <= len - s4 + 1.0e-9) { last = k; break; }
            p.n = 4; p.e[0] = 0.0; p.e[1] = floorTo (len * 0.5, g); p.e[2] = floorTo (len * 0.75, g); p.e[3] = s4; p.e[4] = len;
            p.st[0] = 2; p.st[1] = 3; p.st[2] = 4; p.st[3] = last;
        }
        else if (len >= 8.0 * barBeats - 1.0e-9)
        {
            // the owner (2026-12-12): the first 4 bars at the base rate, then twice as fast every
            // 2 bars to the drop (the last 2 bars included), up to 1/32
            p.n = 0;
            double t = 0.0;
            for (int step = baseStep; t < len - 1.0e-9; ++step)
            {
                p.e[p.n] = t; p.st[p.n] = step; ++p.n;
                if (step >= 6) break;                                   // 1/32 to the drop
                t = (t < 1.0e-9 ? 4.0 : t / barBeats + 2.0) * barBeats;
            }
            p.e[p.n] = len;
        }
        else
        {
            // shorter builds keep the 8-bar build's proportions: half, a quarter, a quarter
            const double g = gridFor (len / 8.0, barBeats);
            p.n = 3; p.e[0] = 0.0; p.e[1] = floorTo (len * 0.5, g); p.e[2] = floorTo (len * 0.75, g); p.e[3] = len;
            p.st[0] = baseStep; p.st[1] = juce::jmin (6, baseStep + 1); p.st[2] = juce::jmin (6, baseStep + 2);
        }
        const double lastBar = len >= 2.0 * barBeats - 1.0e-9 ? barBeats : len >= 2.0 - 1.0e-9 ? 1.0 : 0.0;
        p.cut = lowCutBar && lastBar > 0.0 ? len - lastBar : 1.0e9;
        return p;
    }

    // Step (1..6, see above) at `pos` beats into the build
    inline int planStep (const StepPlan& p, double pos)
    {
        pos += 1.0e-9;
        int k = 0;
        while (k + 1 < p.n && pos >= p.e[k + 1]) ++k;
        return p.st[k];
    }

    // How far the build has LIFTED (0..1) at `pos` beats of a `len`-beat Lift build: each repeat
    // step gets an equal share of the rise, so the filter, riser, space and the rest move with
    // the repeats: slow while they are half notes, faster with every step, steepest at the end.
    inline float planLift (const StepPlan& p, double pos, double /*len*/)
    {
        for (int k = 0; k < p.n; ++k)
            if (pos < p.e[k + 1] || k == p.n - 1)
            {
                const double w = juce::jmax (1.0e-9, p.e[k + 1] - p.e[k]);
                const double f = juce::jlimit (0.0, 1.0, (pos - p.e[k]) / w);
                // a 3-step plan (builds up to 9 bars) rises in quarters with the last step taking two,
                // the same curve as the 0.9 plan whose last quarter was two steps
                if (p.n == 3)
                    return (float) juce::jlimit (0.0, 1.0, (k < 2 ? k + f : 2.0 + 2.0 * f) / 4.0);
                return (float) juce::jlimit (0.0, 1.0, (k + f) / (double) p.n);
            }
        return 1.f;
    }

    // Repeat styles that follow the step plan
    inline bool planMode (int mode) { return mode == 1 || mode == 6 || (mode >= 7 && mode != 8 && mode <= 14); }

    // Rhythm patterns for a Lift build (0.10, the owner: "polyrhythms and patterns"). The slices of
    // a segment with unit u fall on the onsets of a repeating cell (in units of u), counted from the
    // segment start, so every slice is still on a straight 1/32 line. Past maxStep the pattern
    // dissolves into a straight roll.
    struct RepPattern { int n = 0; double cell = 1.0; double on[6] {}; double maxGap = 1.0; int maxStep = 6; };
    inline RepPattern patternFor (int mode)
    {
        RepPattern r;
        switch (mode)
        {
            case 10: r.n = 1; r.cell = 1.5; r.on[0] = 0.0; r.maxGap = 1.5; r.maxStep = 4; break;           // dotted: 3 against 4
            case 11: r.n = 3; r.cell = 2.0; r.on[0] = 0.0; r.on[1] = 0.75; r.on[2] = 1.5; r.maxGap = 0.75; r.maxStep = 4; break; // 3-3-2
            case 12: r.n = 5; r.cell = 4.0; r.on[0] = 0.0; r.on[1] = 1.0; r.on[2] = 1.5; r.on[3] = 2.5; r.on[4] = 3.0; r.maxGap = 1.0; r.maxStep = 5; break; // 5 of 8
            default: break;
        }
        return r;
    }
    // which slice of the pattern `x` (units of u since the segment start) is in
    inline long patternSlot (const RepPattern& r, double x)
    {
        const double k = std::floor (x / r.cell + 1.0e-9);
        const double f = x - k * r.cell;
        long c = 0;
        for (int i = 0; i < r.n; ++i) if (f >= r.on[i] - 1.0e-9) ++c;
        return (long) k * r.n + c;
    }
    // the base step of each plan style (2 = 1/2 notes): x2 starts at 1/4 notes, Slow burn at a bar
    inline int planBaseFor (int mode, double len, double barBeats) { return mode == 7 ? 3 : (mode == 14 && len >= 8.0 * barBeats - 1.0e-9) ? 1 : 2; } // Slow burn needs 8 bars
    // Octave arp: the slices alternate between the track and the track an octave up (a power of 2,
    // so every hit inside a slice stays on the grid)

    // Older styles (not used by presets): step for a position 0..1 of the repeat part
    inline int legacyStage (int mode, double f)
    {
        switch (mode)
        {
            case 2:  return f < 0.5 ? 1 : f < 0.75 ? 2 : f < 0.875 ? 3 : 4;
            case 8:  return f < 0.25 ? 1 : f < 0.5 ? 2 : f < 0.75 ? 3 : f < 0.875 ? 4 : 5;
            case 3: case 4: case 5: return 1;
            default: return 0;
        }
    }

    // Slice length in beats for that step (plan styles: see stepBeats).
    inline double beatsFor (int mode, int stage, double barBeats)
    {
        static const double triplet[4] = { 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 1.0 / 12.0 };
        static const double half[5]    = { 2.0, 1.0, 0.5, 0.25, 0.125 };
        const int i = juce::jlimit (0, 4, stage - 1);
        switch (mode)
        {
            case 1: case 6: case 7: case 9: case 10: case 11: case 12: case 13: case 14: return stepBeats (stage, barBeats);
            case 2:  return triplet[juce::jmin (i, 3)];
            case 3:  return 0.5;
            case 4:  return 0.25;
            case 5:  return 0.125;
            case 8:  return half[i];
            default: return 1.0;
        }
    }

    // 4th-order Butterworth high-pass at 300 Hz for the live bar: two 2nd-order stages
    constexpr float kLiveCut = 300.f;
    constexpr float kLiveQ1 = 0.5412f, kLiveQ2 = 1.3066f;

}

SkyliftProcessor::SkyliftProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    apvts.addParameterListener ("preset", this);
    static const char* const ids[kNumParams] = { "build", "filter", "repeat", "riser", "impact", "fType", "rMode", "sType", "iType", "curve", "snap", "autoBars", "autoStart", "drop", "snType", "snare", "spType", "space", "division" };
    for (int i = 0; i < kNumParams; ++i)
        prm[i] = apvts.getRawParameterValue (ids[i]);
}

SkyliftProcessor::~SkyliftProcessor()
{
    cancelPendingUpdate();
    apvts.removeParameterListener ("preset", this);
}

juce::AudioProcessorValueTreeState::ParameterLayout SkyliftProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;

    auto amount = [] (const char* id, const char* name, float def)
    {
        return std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name,
                                                      NormalisableRange<float> (0.f, 1.f, 0.001f), def);
    };

    StringArray presetNames { "Custom" };
    for (int i = 0; i < kNumPresets; ++i)
        presetNames.add (String (i + 1) + ". " + kPresets[i].name);

    // A fresh instance starts exactly on preset 1, so the defaults are its settings
    const auto& d = kPresets[0];

    // a meta parameter: loading a preset changes the other parameters (hosts and auval are told so)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "preset", 1 }, "Preset", presetNames, 1,
                                                   AudioParameterChoiceAttributes().withMeta (true)));

    l.add (amount ("build",  "Build",       0.0f));
    l.add (amount ("filter", "Filter Rise", d.fAmt));
    l.add (amount ("repeat", "Beat Repeat", d.rAmt));
    l.add (amount ("riser",  "Swoosh",      d.sAmt));
    l.add (amount ("impact", "Impact",      d.iAmt));

    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "fType", 1 }, "Filter Type",
        StringArray { "Off", "High-pass", "High-pass resonant", "Band-pass sweep", "Low-pass close", "Squeeze" }, d.filt));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "rMode", 1 }, "Repeat Style",
        StringArray { "Off", "Accelerating", "Triplet accelerating", "Steady 1/8", "Steady 1/16", "Steady 1/32",
                      "Late burst", "Accelerating x2", "Half-bar accelerating", "Classic (bar replay)",
                      "Dotted climb (3:4)", "Tresillo climb (3-3-2)", "Euclid climb (5 of 8)", "Octave arp", "Slow burn" }, d.rep));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sType", 1 }, "Swoosh Type",
        StringArray { "Off", "Noise riser", "White wash", "Endless rise", "Endless rise + swell", "Sub rise" }, d.swoosh));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "iType", 1 }, "Impact Type",
        StringArray { "Off", "Sub boom", "Boom + crash", "Crash", "Punch", "Deep drop" }, d.impact));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "curve", 1 }, "Curve",
        StringArray { "Linear", "Slow start", "Fast start", "S-curve" }, d.curve));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "autoBars", 1 }, "Auto Length",
        StringArray { "1 bar", "2 bars", "4 bars", "8 bars", "16 bars", "32 bars" }, 2)); // 4 bars; presets keep it
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "snap", 1 }, "Snap",
        StringArray { "Off", "Beat", "Bar" }, 2));

    l.add (std::make_unique<AudioParameterBool> (ParameterID { "autoStart", 1 }, "Lift", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "drop", 1 }, "Drop", false));

    // Added in 0.3: space (and the snare / pulse, since removed: their IDs stay so saved projects
    // still load, and they do nothing)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "snType", 1 }, "Unused 1",
        StringArray { "Off", "Off 1", "Off 2", "Off 3", "Off 4", "Off 5" }, 0));
    l.add (amount ("snare", "Unused 2", 0.f));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "spType", 1 }, "Space Type",
        StringArray { "Off", "Reverb rise", "Echo rise", "Narrow", "Reverb + narrow", "Echo + reverb wash" }, d.space));
    l.add (amount ("space", "Space", d.spAmt));

    // Added in 0.8: the repeat division. Auto follows the build (a Lift build: the step plan, 1/2,
    // 1/4, 1/8, then the first bar; the Build ring by hand: 1/4, 1/8, 1/16, 1/32, one per quarter). A fixed
    // division holds that one the whole time. Presets leave it as it is, like the Length.
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "division", 1 }, "Division",
        StringArray { "Auto", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32" }, 0));
    return l;
}

void SkyliftProcessor::setParam (const char* id, float plainValue)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
}

void SkyliftProcessor::applyPreset (int index)
{
    if (index < 0 || index >= kNumPresets) return;
    const auto& p = kPresets[index];
    setParam ("fType",    (float) p.filt);
    setParam ("rMode",    (float) p.rep);
    setParam ("sType",    (float) p.swoosh);
    setParam ("iType",    (float) p.impact);
    setParam ("curve",    (float) p.curve);
    // (not the Length: it stays as you set it when you change presets)
    setParam ("filter",   p.fAmt);
    setParam ("repeat",   p.rAmt);
    setParam ("riser",    p.sAmt);
    setParam ("impact",   p.iAmt);
    setParam ("snType",   (float) p.snare);
    setParam ("snare",    p.snAmt);
    setParam ("spType",   (float) p.space);
    setParam ("space",    p.spAmt);
    setParam ("snap",     2.f); // presets always land on the bar
}

void SkyliftProcessor::parameterChanged (const juce::String& parameterID, float)
{
    if (parameterID != "preset") return;
    // From the interface (message thread): load it right now. From the host's automation (maybe
    // the audio thread): load it on the message thread as soon as possible.
    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        cancelPendingUpdate();
        handleAsyncUpdate();
    }
    else
        triggerAsyncUpdate();
}

void SkyliftProcessor::handleAsyncUpdate()
{
    const int idx = (int) apvts.getRawParameterValue ("preset")->load();
    if (idx == appliedPreset)
        return;
    appliedPreset = idx;
    if (idx > 0)
        applyPreset (idx - 1);
}

void SkyliftProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    histSize = (int) (8.0 * sr); // room for a 1-bar phrase even at slow tempos
    echoSize = (int) (4.0 * sr);
    for (int c = 0; c < kMaxCh; ++c)
    {
        hist[c].assign ((size_t) histSize, 0.f);
        stut[c].assign ((size_t) histSize, 0.f);
        echo[c].assign ((size_t) echoSize, 0.f);
        echoLp[c] = 0.f;
    }
    echoPos = 0;
    writePos = 0; sliceLen = 0; stutPos = 0.0; stage = 0; lastRepeatMode = -1; captureLen = 0; sliceAge = 0; recPos = -1;
    repeatStage.store (0);

    // Space reverb: big bright room; its level is set per sample below
    juce::Reverb::Parameters rp;
    rp.roomSize = 0.88f; rp.damping = 0.35f; rp.wetLevel = 0.33f; rp.dryLevel = 0.f; rp.width = 1.f;
    reverb.setParameters (rp);
    reverb.setSampleRate (sr);
    reverb.reset();
    // Swell reverb (the riser made of the track): long and bright, wet only
    juce::Reverb::Parameters swp;
    swp.roomSize = 0.96f; swp.damping = 0.15f; swp.wetLevel = 1.f; swp.dryLevel = 0.f; swp.width = 1.f;
    swellVerb.setParameters (swp);
    swellVerb.setSampleRate (sr);
    swellVerb.reset();
    for (auto& ph : shepPh) ph = 0.0;
    shepPos = 0.0; shepRoot = -1; shepSemi = 9.0; hitEnv = 0.f; hitAvg = 1.0e-4f;
    // Impact reverb: a big hall for the tail after the hit
    juce::Reverb::Parameters ip;
    ip.roomSize = 0.92f; ip.damping = 0.45f; ip.wetLevel = 1.f; ip.dryLevel = 0.f; ip.width = 1.f;
    impactVerb.setParameters (ip);
    impactVerb.setSampleRate (sr);
    impactVerb.reset();
    crashA = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 2500.0 / sr));

    // Song root detection (see the header): decimate to about 6 kHz, 0.75 s Goertzel windows
    keyDecim = juce::jmax (1, (int) std::lround (sr / 6000.0));
    {
        const double fsd = sr / keyDecim;
        keyLpA = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 600.0 / sr));
        keyWin = (int) std::lround (0.75 * fsd);
        for (int k = 0; k < kKeyBins; ++k)
        {
            const double f = 440.0 * std::pow (2.0, (kKeyLo + k - 69) / 12.0);
            keyCoef[k] = (float) (2.0 * std::cos (juce::MathConstants<double>::twoPi * f / fsd));
        }
    }
    resetKeyDetect();

    releaseB = 0.f;
    lastBar = false;
    autoDropGap = false;
    autoDriving.store (false);

    juce::dsp::ProcessSpec spec { sr, (juce::uint32) samplesPerBlock, (juce::uint32) kMaxCh };
    hpf.prepare (spec);     hpf.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    lpf.prepare (spec);     lpf.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
    bpf.prepare (spec);     bpf.setType (juce::dsp::StateVariableTPTFilterType::bandpass);
    swellHp.prepare (spec); swellHp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    swellHp.setResonance (0.7f); swellHp.setCutoffFrequency (200.f); swellHp.reset();
    noiseF.prepare (spec);  noiseF.setType (juce::dsp::StateVariableTPTFilterType::bandpass);
    punchHp.prepare (spec); punchHp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    punchHp.setCutoffFrequency (90.f); punchHp.setResonance (0.7f); punchHp.reset();
    hpf.setCutoffFrequency (20.f);      hpf.setResonance (0.7f);
    lpf.setCutoffFrequency (18000.f);   lpf.setResonance (0.7f);
    bpf.setCutoffFrequency (1000.f);    bpf.setResonance (1.f);
    noiseF.setCutoffFrequency (300.f);  noiseF.setResonance (1.2f);
    hpf.reset(); lpf.reset(); bpf.reset(); noiseF.reset();

    lowCut1.prepare (spec); lowCut1.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    lowCut2.prepare (spec); lowCut2.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    lowCut1.setCutoffFrequency (kLiveCut); lowCut1.setResonance (kLiveQ1);
    lowCut2.setCutoffFrequency (kLiveCut); lowCut2.setResonance (kLiveQ2);
    lowCutM1.prepare (spec); lowCutM1.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    lowCutM2.prepare (spec); lowCutM2.setType (juce::dsp::StateVariableTPTFilterType::highpass);
    lowCutM1.setCutoffFrequency (kLiveCut); lowCutM1.setResonance (kLiveQ1);
    lowCutM2.setCutoffFrequency (kLiveCut); lowCutM2.setResonance (kLiveQ2);
    lowCut1.reset(); lowCut2.reset(); lowCutM1.reset(); lowCutM2.reset(); lowCutFresh = true;
    lowCutSm.reset (sr, 0.002);
    lowCutSm.setCurrentAndTargetValue (0.f);
    manualSm.reset (sr, 0.02);
    manualSm.setCurrentAndTargetValue (0.f);
    stutMixSm.reset (sr, 0.0015); // short: the slice takes over on its line before the next beat's hit can leak through
    dropSnapSm.reset (sr, 0.001);  // the drop: 1 ms from the build to the untouched track
    dropSnapSm.setCurrentAndTargetValue (0.f);
    dropped = false;
    spaceSendSm.reset (sr, 0.03); // the last bar stops feeding the echo / reverb over 30 ms
    spaceSendSm.setCurrentAndTargetValue (1.f);
    lastAutoVal = prm[P_autoStart]->load(); // a press made before the first block still counts
    lastDropVal = prm[P_drop]->load();
    paramsInit = true;

    // output stage: 1.5 ms lookahead limiter + bypass crossfade
    la = juce::jmax (1, (int) std::lround (0.0015 * sr));
    for (int c = 0; c < kMaxCh; ++c)
    {
        dDry[c].assign ((size_t) la, 0.f);
        dWet[c].assign ((size_t) la, 0.f);
    }
    dPos = 0;
    qVal.assign ((size_t) la + 2, 1.f);
    qIdx.assign ((size_t) la + 2, 0);
    boxBuf.assign ((size_t) la, 1.f);
    relCoef = 1.f - std::exp (-1.f / (0.08f * (float) sr)); // 80 ms release
    sampleIdx = 0;
    rng.setSeed (0x5ce1f7); // same output every time (renders match, and the check can compare runs)
    wasPlaying = false;
    guardIn = guardMus = guardX = guardOut = guardD = 0.f; guardG = 1.f; guardK = 0.f;
    guardA   = (float) (1.0 - std::exp (-1.0 / (0.05 * sr)));  // 50 ms level follower
    guardAtk = (float) (1.0 - std::exp (-1.0 / (0.005 * sr))); // boost comes in over 5 ms (a kick the filter removes is caught at once)
    guardFast = (float) (1.0 - std::exp (-1.0 / (0.003 * sr))); // the followers rise in 3 ms, fall over 50 ms
    guardO = (float) (1.0 - std::exp (-1.0 / (0.01 * sr)));     // 10 ms follower of the guard's own output
    guardRel = (float) (1.0 - std::exp (-1.0 / (0.15 * sr)));  // and backs off over 150 ms
    resetLimiter();
    activeSm.reset (sr, 0.01);
    activeSm.setCurrentAndTargetValue (0.f);
    bypassed.store (true);
    setLatencySamples (la);
    stutMixSm.setCurrentAndTargetValue (0.f);

    autoFrac = 0.0; autoActive = false; dropLatched = false;
    startPending = false; dropPending = false;
    gapRemaining = 0; impactActive = false; impactT = 0.0;
    impactPhase = 0.0; risePhase = 0.0; risePhase2 = 0.0; lastBuild = 0.f;
    freePpq = 0.0; havePrev = false; havePrevSample = false; lastSnapUnit = -1.0; lastStutUnit = -1.0;
    lowState = 0.f; slowPeak = 0.f; smLevel = smLow = smHigh = 0.f; sinceOnset = 0;
    autoState.store (0);
}

bool SkyliftProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return out == layouts.getMainInputChannelSet();
}

void SkyliftProcessor::resetLimiter()
{
    qHead = 0; qCount = 0;
    std::fill (boxBuf.begin(), boxBuf.end(), 1.f);
    boxPos = 0;
    boxSum = (double) la;
    limG = 1.f;
}

// Silence the dry signal for gapSamples, then fire the impact (immediately if gapSamples is 0)
void SkyliftProcessor::resetKeyDetect()
{
    keyLp1 = keyLp2 = 0.f;
    keyDecCount = keyCount = 0;
    for (int k = 0; k < kKeyBins; ++k) keyS1[k] = keyS2[k] = 0.f;
    for (auto& e : keyEnergy) e = 0.0;
}

// The pitch class with the most bass energy, if it clearly stands out; -1 if unsure.
int SkyliftProcessor::detectRoot() const
{
    double total = 0.0, best = 0.0;
    int root = -1;
    for (int i = 0; i < 12; ++i)
    {
        total += keyEnergy[i];
        if (keyEnergy[i] > best) { best = keyEnergy[i]; root = i; }
    }
    return (total > 1.0e-6 && best > 0.15 * total) ? root : -1;
}

void SkyliftProcessor::fireImpact()
{
    const auto& im = kImpact[impactIdx];
    // Tune the boom so its sweep ends on the song's root note (the nearest one from 0.8x to 1.6x
    // the usual end pitch, so it never gets too low to hear). Unsure: keep the usual pitch.
    const int root = detectRoot();
    songRoot.store (root);
    resetKeyDetect();
    double ratio = 1.0;
    if (root >= 0 && im.f1 > 0.f)
    {
        const double m1 = 69.0 + 12.0 * std::log2 (im.f1 / 440.0);
        double m = std::ceil ((m1 + 12.0 * std::log2 (0.8) - root) / 12.0) * 12.0 + root;
        ratio = 440.0 * std::pow (2.0, (m - 69.0) / 12.0) / im.f1;
    }
    impF1 = (float) (im.f1 * ratio);
    impF0 = (float) (im.f0 * ratio);
    impactActive = true;
    impactT = 0.0;
    impactPhase = 0.0;
    // runs until the slowest part has faded (to -60 dB), plus the reverb tail
    impactEnd = juce::jmin (6.0, std::log (1000.0) / juce::jmin (im.envRate, im.crash > 0.f ? im.crashRate : 100.f)
                + (im.verb > 0.f ? 2.5 : 0.0));
    crashLp[0] = crashLp[1] = crashLp2[0] = crashLp2[1] = 0.f;
    impactVerb.reset();
    dropSample.store (sampleIdx);
    dropCount.fetch_add (1);
}

void SkyliftProcessor::beginBuild (double startPpq, double lenBeats)
{
    startPending = false;
    autoActive = true;
    autoFrac = 0.0;
    buildStartPpq = startPpq;
    buildLen = juce::jmax (0.25, lenBeats);
    dropLatched = false;
    lastBar = false;
    dropped = false;
    dropSnapSm.setCurrentAndTargetValue (0.f);
    recPos = -1; // the build's start gets recorded afresh
    resetKeyDetect();
    shepRoot = -1; // the endless rise takes the new build's root
}

// LIFT pressed a second time: switch the build off. The effects glide back out (no click, no
// impact), and the next press starts a fresh build.
void SkyliftProcessor::stopBuild()
{
    if (autoActive)
    {
        releaseB = juce::jmax (releaseB, lastBuild);
        releaseStep = releaseB / (float) (0.25 * sr);
    }
    startPending = false;
    autoActive = false;
    autoFrac = 0.0;
    dropPending = false;
    lastBar = false;
    stage = 0;
}

// The transport stopped mid-build: forget it (pressing play again starts clean)
void SkyliftProcessor::cancelBuild()
{
    autoActive = false;
    autoFrac = 0.0;
    dropPending = false;
    lastBar = false;
    stage = 0;
    gapRemaining = 0;
    autoDropGap = false;
    stutMixSm.setCurrentAndTargetValue (0.f);
}

void SkyliftProcessor::startDrop (int iType, int gapSamples)
{
    landSample.store (sampleIdx);
    autoActive = false;
    autoFrac = 0.0;
    dropLatched = true; // ignore the manual Build knob until it is pulled back down
    manualSm.setCurrentAndTargetValue (0.f);
    stutMixSm.setCurrentAndTargetValue (0.f);
    stage = 0;
    lastBar = false;
    impactActive = false;
    impactIdx = iType;
    gapRemaining = gapSamples;
    // THE DROP: on the 1 the whole build lets go at once: the track comes back untouched (no
    // filter, no makeup gain, no echo or reverb tail, no repeat) within 1 ms, the impact on top
    dropped = true;
    dropSnapSm.setCurrentAndTargetValue (0.f);
    dropSnapSm.setTargetValue (1.f);
    if (gapSamples <= 0 && iType != 0)
    {
        fireImpact();
    }
}

// Host bypass (the device on/off switch): pass the audio through with the same latency as when
// active, so switching is seamless and the track stays in time.
void SkyliftProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = juce::jmin (kMaxCh, buffer.getNumChannels());
    for (int c = numCh; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, buffer.getNumSamples());
    if (la <= 0 || numCh == 0 || dDry[0].empty()) return;
    for (int s = 0; s < buffer.getNumSamples(); ++s)
    {
        for (int c = 0; c < numCh; ++c)
        {
            float* d = buffer.getWritePointer (c);
            const float in = d[s];
            d[s] = dDry[c][(size_t) dPos];
            dDry[c][(size_t) dPos] = in;
            dWet[c][(size_t) dPos] = in;
        }
        dPos = (dPos + 1) % la;
        ++sampleIdx;
    }
}

void SkyliftProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numCh = juce::jmin (kMaxCh, buffer.getNumChannels());
    const int n = buffer.getNumSamples();
    if (numCh == 0 || histSize == 0) return;

    // parameter values (pointers looked up once, in the constructor: no string lookups per block)
    auto get = [this] (int i) { return prm[i]->load (std::memory_order_relaxed); };
    const float manualParam = get (P_build);
    const float filterAmt   = get (P_filter);
    const float repeatAmt   = get (P_repeat);
    const float riserAmt    = get (P_riser);
    const float impactAmt   = get (P_impact);
    const int fType     = juce::jlimit (0, 5, (int) get (P_fType));
    const int rMode     = juce::jlimit (0, 14, (int) get (P_rMode));
    const int sType     = juce::jlimit (0, 5, (int) get (P_sType));
    const int iType     = juce::jlimit (0, 5, (int) get (P_iType));
    const int curveType = juce::jlimit (0, 3, (int) get (P_curve));
    const int snap      = juce::jlimit (0, 2, (int) get (P_snap)); // 0 off, 1 beat, 2 bar
    static const int kBars[6] = { 1, 2, 4, 8, 16, 32 };
    const int bars = kBars[juce::jlimit (0, 5, (int) get (P_autoBars))];
    const float autoVal = get (P_autoStart);
    const float dropVal = get (P_drop);
    const int spType    = juce::jlimit (0, 5, (int) get (P_spType));
    const float spaceAmt = get (P_space);
    const int division  = juce::jlimit (0, 6, (int) get (P_division)); // 0 Auto, 1..6 = 1 bar, 1/2 .. 1/32

    // ---- host timing: tempo, beat position, time signature, bar start ----
    double bpm = 128.0, hostPpq = 0.0, lastBarStart = 0.0;
    bool playing = false, havePpq = false, haveBar = false;
    int num = 4, den = 4;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto ts = pos->getTimeSignature()) { num = ts->numerator; den = ts->denominator; }
            playing = pos->getIsPlaying();
            if (auto p = pos->getPpqPosition()) { hostPpq = *p; havePpq = true; }
            if (auto lb = pos->getPpqPositionOfLastBarStart()) { lastBarStart = *lb; haveBar = true; }
        }
    bpm = juce::jlimit (30.0, 300.0, bpm);
    num = juce::jmax (1, num);
    den = juce::jmax (1, den);
    const bool synced = playing && havePpq;
    hostSynced.store (synced);
    // The host knows where it is but is not playing: builds wait for play (and a running one stops)
    const bool hostStopped = havePpq && ! playing;
    const bool justStarted = playing && ! wasPlaying;
    wasPlaying = playing;

    const double barBeats = num * 4.0 / den;            // length of a bar in quarter notes
    const double spb = juce::jmin (60.0 / bpm * sr, 2.5 * sr); // samples per quarter note
    const double pps = 1.0 / spb;                       // quarter notes per sample
    const double ppq0 = synced ? hostPpq : freePpq;     // beat position of sample 0
    // Bars and beats are counted from the song start (beat 0 = bar 1), the one value every DAW
    // reports the same way. The host's "last bar start" is not used: hosts differ in how they report
    // it (and some get it wrong), and any error there would move every hit off the beat.
    const double gridRef = 0.0;
    juce::ignoreUnused (lastBarStart, haveBar);

    // Detect a transport jump (relocate / loop) so we don't mistake it for a grid line
    const bool jumped = ! havePrev || justStarted || std::abs (ppq0 - expectedPpq) > 4.0 * pps * n + 1.0e-6;
    // A loop (the timeline jumped back) while building: move the build with it, so it keeps its
    // length and, for a loop of whole bars, still lands on a bar line. A jump forward (or time spent
    // bypassed) leaves it locked to the bars it was started on.
    if (havePrev && jumped && ! justStarted && synced)
    {
        const double delta = ppq0 - expectedPpq;
        if (delta < 0.0)
        {
            if (autoActive) buildStartPpq += delta;
            if (dropPending) dropTarget += delta;
        }
    }
    havePrev = true;
    if (hostStopped && (autoActive || dropPending))
        cancelBuild();

    auto gridIdx = [gridRef] (double p, double unit) -> int
    {
        const double off = std::fmod (gridRef, unit);
        return (int) std::floor ((p - off) / unit + 1.0e-9);
    };
    auto gridNext = [gridRef] (double p, double unit) -> double
    {
        const double off = std::fmod (gridRef, unit);
        return off + (std::floor ((p - off) / unit + 1.0e-9) + 1.0) * unit;
    };

    if (! paramsInit)
    {
        lastAutoVal = autoVal;
        lastDropVal = dropVal;
        paramsInit = true;
    }

    if (rMode != lastRepeatMode)
    {
        lastRepeatMode = rMode;
        stage = 0;
        lastBar = false;
        sliceLen = 0;
        lastStutUnit = -1.0;
    }

    const double snapUnit = snap == 2 ? barBeats : snap == 1 ? 1.0 : 0.0;

    // LIFT: each press (any change of the toggle) switches the build on or off. On: it starts on
    // the bar (see below) so it lands exactly on the grid. Off: it glides back out. (A MIDI pad
    // that sends press and release counts as two presses: map it in toggle mode.)
    if (autoVal != lastAutoVal)
    {
        lastAutoVal = autoVal;
        if (! autoActive && ! startPending && ! dropPending)
        {
            const double lenBeats = bars * barBeats;
            if (hostStopped)
                startPending = true; // armed: starts when you press play (on the first line it reaches)
            else if (snapUnit > 0.0)
            {
                // Pressed just after a line (within a quarter of it: the first beat of a bar)?
                // Then the build counts from that line, so a 2-bar build pressed on bar 1 lands
                // its impact on bar 3. Otherwise it starts on the next line.
                const double off = std::fmod (gridRef, snapUnit);
                const double lineBefore = off + std::floor ((ppq0 - off) / snapUnit + 1.0e-9) * snapUnit;
                if (ppq0 - lineBefore <= 0.25 * snapUnit + 1.0e-9)
                    beginBuild (lineBefore, lenBeats);
                else
                    startPending = true;
            }
            else
                beginBuild (ppq0, lenBeats);
        }
        else if (startPending || autoActive)
            stopBuild(); // pressed again while armed or building: off
    }

    // DROP: ignored if nothing is building, so press+release of a pad only fires once.
    // With Snap on, the dry signal cuts out a 1/16 note before the next line and the impact
    // hits exactly on it.
    if (dropVal != lastDropVal)
    {
        lastDropVal = dropVal;
        if (! dropPending && (autoActive || lastBuild > 0.02f))
        {
            startPending = false;
            if (snapUnit > 0.0)
            {
                dropPending = true;
                dropTarget = gridNext (ppq0, snapUnit);
            }
            else
                startDrop (iType, 0);
        }
    }

    if (dropLatched && manualParam < 0.02f)
        dropLatched = false;

    manualSm.setTargetValue (dropLatched ? 0.f : manualParam);

    const auto& sw = kSwoosh[sType];
    noiseF.setType (sw.noiseHp ? juce::dsp::StateVariableTPTFilterType::highpass
                               : juce::dsp::StateVariableTPTFilterType::bandpass);

    // The step plan for this block (a Lift build has its live bar; the Build knob does not)
    auto planShape = [rMode] (bool lift) { return rMode == 6 ? 1 : lift ? (rMode == 9 ? 3 : 0) : 2; };
    const double planLen = autoActive ? buildLen : bars * barBeats;
    const int planBase = planBaseFor (rMode, planLen, barBeats);
    StepPlan plan = makePlan (planShape (autoActive), planLen, barBeats, autoActive, planBase);
    bool planAuto = autoActive;
    const bool repeatOn = rMode != 0 && repeatAmt > 0.f;
    const double twoPi = juce::MathConstants<double>::twoPi;
    const float maxF = (float) (sr * 0.45);
    const float lowCoef = 1.f - std::exp (-juce::MathConstants<float>::twoPi * 200.f / (float) sr);

    float* d[kMaxCh] = { nullptr, nullptr };
    for (int c = 0; c < numCh; ++c)
        d[c] = buffer.getWritePointer (c);

    float b = lastBuild;
    float liftNow = lastBuild; // what the Build ring shows: a Lift build's rise (planLift), else the knob
    float filtAmt = 0.f, riserGain = 0.f, sweepFreq = 300.f;
    float revWet = 0.f, echoWet = 0.f, echoFb = 0.3f, width = 1.f, spaceDuck = 1.f;
    float blkMinG = 1.f;
    float blkPeak = 0.f, blkLow = 0.f, blkHigh = 0.f;

    for (int s = 0; s < n; ++s)
    {
        const double p = ppq0 + s * pps;
        // the beat position of the sample before this one: exact across blocks (a tempo change
        // between blocks must not make a line count twice), estimated after a jump
        const double pPrev = (s == 0 && (jumped || ! havePrevSample)) ? p - pps : lastSampleP;
        lastSampleP = p;
        havePrevSample = true;

        // ---- grid lines for Lift / Drop ----
        bool snapLine = false;
        double lineAt = p;
        if (hostStopped)
        {
            lastSnapIdx = std::numeric_limits<int>::min(); // when play starts on a line, that line counts
        }
        else if (snapUnit > 0.0)
        {
            const int idx = gridIdx (p, snapUnit);
            if (snapUnit != lastSnapUnit && lastSnapIdx != std::numeric_limits<int>::min())
                snapLine = false;
            else if (idx != lastSnapIdx)
            {
                if (s == 0 && jumped)
                {
                    // after a jump (or pressing play) only count it if we landed right on a line
                    const double off = std::fmod (gridRef, snapUnit);
                    const double frac = (p - off) / snapUnit - std::floor ((p - off) / snapUnit + 1.0e-9);
                    snapLine = frac < pps * 1.5 / snapUnit;
                }
                else
                    snapLine = true;
            }
            if (snapLine)
                lineAt = std::fmod (gridRef, snapUnit) + idx * snapUnit; // the exact line, not this sample
            lastSnapIdx = idx;
            lastSnapUnit = snapUnit;
        }
        else
            lastSnapUnit = -1.0;

        if (startPending && ! hostStopped && (snapUnit <= 0.0 || snapLine))
            beginBuild (snapUnit > 0.0 ? lineAt : p, bars * barBeats);

        const double halfSample = 0.5 * pps;
        if (dropPending && s == 0 && jumped && dropTarget - p < -halfSample)
            dropPending = false; // jumped past the drop line: no late impact
        if (dropPending && dropTarget - p <= halfSample)
        {
            // DROP pressed: the impact lands exactly on the line (no silence before it)
            dropPending = false;
            startDrop (iType, 0);
        }

        // ---- current build position (0..1), read from the host timeline ----
        if (autoActive && s == 0 && jumped && buildStartPpq + buildLen - p < -halfSample)
            stopBuild(); // jumped past the landing: switch off quietly rather than land late
        if (autoActive)
        {
            autoFrac = juce::jlimit (0.0, 1.0, (p - buildStartPpq) / buildLen);
            b = (float) autoFrac;

            const double remBeats = buildStartPpq + buildLen - p; // quarter notes to the landing
            // LANDING: the build ends on the line where it finishes (the 1 of the next bar with
            // Snap = Bar) and the impact hits right there, with no gap: the sound never drops out.
            if (remBeats <= halfSample)
            {
                dropPending = false;
                startDrop (iType, 0);
                autoDropGap = false;
            }
        }
        else
        {
            b = manualSm.getNextValue();
            if (releaseB > 0.f)
            {
                b = juce::jmax (b, releaseB);
                releaseB = juce::jmax (0.f, releaseB - releaseStep);
            }
        }
        // ---- where we are in the step plan ----
        if (autoActive != planAuto)
        {
            {
                const double l2 = autoActive ? buildLen : bars * barBeats;
                plan = makePlan (planShape (autoActive), l2, barBeats, autoActive, planBaseFor (rMode, l2, barBeats));
            }
            planAuto = autoActive;
        }
        // a Lift build rises with the repeat steps (planLift); the Build knob rises as turned
        const float lift = autoActive ? planLift (plan, p - buildStartPpq, buildLen) : b;
        liftNow = lift;
        const float bs = shapeCurve (curveType, juce::jlimit (0.f, 1.f, lift));

        // ---- record dry input ----
        float in[kMaxCh] = { 0.f, 0.f };
        for (int c = 0; c < numCh; ++c)
        {
            // a NaN or infinite input sample (a broken plugin before us) becomes silence, so it can
            // never get into the filters, the repeat or the limiter and latch there
            const float v = d[c][s];
            in[c] = std::isfinite (v) ? v : 0.f;
            hist[c][(size_t) writePos] = in[c];
        }
        writePos = (writePos + 1) % histSize;

        // ---- input analysis (for the visuals) ----
        {
            const float mono = numCh > 1 ? 0.5f * (in[0] + in[1]) : in[0];
            lowState += lowCoef * (mono - lowState);
            blkPeak = juce::jmax (blkPeak, std::abs (mono));
            blkLow  = juce::jmax (blkLow,  std::abs (lowState));
            blkHigh = juce::jmax (blkHigh, std::abs (mono - lowState));
        }

        // ---- idle? then true bypass, and skip all the effect processing (saves CPU) ----
        const bool busy = autoActive || b > 1.0e-6f || stage > 0 || stutMixSm.getCurrentValue() > 1.0e-5f
                          || gapRemaining > 0 || impactActive || lowCutSm.isSmoothing();
        activeSm.setTargetValue (busy ? 1.f : 0.f);
        if (! busy && ! activeSm.isSmoothing())
        {
            for (int c = 0; c < numCh; ++c)
            {
                const float delayed = dDry[c][(size_t) dPos];
                dDry[c][(size_t) dPos] = in[c];
                dWet[c][(size_t) dPos] = in[c]; // so a fade-in starts from the real signal
                d[c][s] = delayed;
            }
            dPos = (dPos + 1) % la;
            ++sampleIdx;
            if (! wasIdle) { resetLimiter(); guardG = 1.f; guardK = 0.f; guardIn = guardMus = guardX = guardOut = guardD = 0.f; wasIdle = true; }
            continue;
        }
        wasIdle = false;

        // ---- listen for the song's root note while a build plays (dry input, bass range) ----
        if (autoActive || b > 1.0e-6f)
        {
            const float mono = numCh > 1 ? 0.5f * (in[0] + in[1]) : in[0];
            keyLp1 += keyLpA * (mono - keyLp1);
            keyLp2 += keyLpA * (keyLp1 - keyLp2);
            if (++keyDecCount >= keyDecim)
            {
                keyDecCount = 0;
                for (int k = 0; k < kKeyBins; ++k)
                {
                    const float s0 = keyLp2 + keyCoef[k] * keyS1[k] - keyS2[k];
                    keyS2[k] = keyS1[k];
                    keyS1[k] = s0;
                }
                if (++keyCount >= keyWin)
                {
                    for (int k = 0; k < kKeyBins; ++k)
                    {
                        const double pw = (double) keyS1[k] * keyS1[k] + (double) keyS2[k] * keyS2[k]
                                          - (double) keyCoef[k] * keyS1[k] * keyS2[k];
                        keyEnergy[(kKeyLo + k) % 12] += pw;
                        keyS1[k] = keyS2[k] = 0.f;
                    }
                    keyCount = 0;
                }
            }
        }

        const double posBeats = autoActive ? p - buildStartPpq : (double) b * planLen;
        const int planNow = planStep (plan, posBeats);
        const bool cutNow = autoActive && posBeats >= plan.cut - 1.0e-9;
        lastBar = cutNow;

        // ---- beat repeat, locked to the grid ----
        // Every slice restarts the start of the build (see the step plan). Every step starts on a grid line.
        // A Lift build records its own start (up to a bar) into the repeat buffer as it plays, so
        // every slice, up to the whole first bar at the end, restarts the start of the build.
        const bool liftRec = autoActive && planMode (rMode);
        const int recLen = juce::jlimit (32, histSize - 2, (int) std::lround (barBeats * spb) + 2);
        if (liftRec && posBeats >= -1.0e-9)
        {
            if (recPos < 0)
            {
                // the first sample of the build seen (maybe a little after its line, when Lift was
                // pressed just after it): fill in what was already played from the history
                const int done = juce::jlimit (0, juce::jmin (recLen, histSize - 2), (int) std::floor (posBeats * spb + 1.0e-6));
                for (int c = 0; c < numCh; ++c)
                    for (int i = 0; i < done; ++i)
                        stut[c][(size_t) i] = hist[c][(size_t) ((((writePos - done + i) % histSize) + histSize) % histSize)];
                recPos = done;
            }
            if (recPos < recLen)
            {
                for (int c = 0; c < numCh; ++c)
                    stut[c][(size_t) recPos] = in[c];
                ++recPos;
            }
        }
        double entry = autoActive && planMode (rMode)
                           ? juce::jmax (1.0, stepBeats (division > 0 ? division : plan.st[0], barBeats)) : 1.0;
        const RepPattern pat = autoActive && division == 0 ? patternFor (rMode) : RepPattern();
        if (pat.n > 0)
        {
            // the first slice line at or after that point, across the plan's segments (a pattern
            // segment's onsets, or a straight segment's lines): the repeat takes over on a slice
            const double lenNow = plan.e[plan.n];
            double best = lenNow;
            for (int k = 0; k < plan.n && best >= lenNow; ++k)
            {
                const double a = plan.e[k], bnd = plan.e[k + 1], u = stepBeats (plan.st[k], barBeats);
                if (plan.st[k] <= pat.maxStep)
                {
                    for (double c = 0.0; a + c * u < bnd - 1.0e-9 && best >= lenNow; c += pat.cell)
                        for (int i = 0; i < pat.n; ++i)
                        {
                            const double t = a + (c + pat.on[i]) * u;
                            if (t >= entry - 1.0e-9 && t < bnd - 1.0e-9) { best = t; break; }
                        }
                }
                else
                {
                    const double t = juce::jmax (a, std::ceil (entry / u - 1.0e-9) * u);
                    if (t < bnd - 1.0e-9) best = t;
                }
            }
            entry = best;
        }
        int wantStage = 0;
        // (never on the landing sample: the repeat ends exactly on the 1 of the drop)
        if (repeatOn && (autoActive || b > 1.0e-6f) && posBeats >= entry - 1.0e-9
            && landSample.load (std::memory_order_relaxed) != sampleIdx)
            wantStage = planMode (rMode) ? (division > 0 ? division : planNow)
                                         : legacyStage (rMode, posBeats / juce::jmax (0.25, planLen));
        const int refStage = wantStage > 0 ? wantStage : stage;
        const double stutUnit = refStage > 0 ? beatsFor (rMode, refStage, barBeats) : 1.0;
        // a grid line falls on this sample if the previous sample was in an earlier slot
        // (a coarse line is also a fine line, so a step change never misses its downbeat)
        // (a Lift build counts its slices from its own start, so half notes sit on the bar in any meter)
        // (a pattern style: its onsets, counted from the start of the plan segment)
        const bool usePat = pat.n > 0 && refStage > 0 && refStage <= pat.maxStep;
        double segStart = 0.0;
        if (usePat)
            for (int k = 0; k < plan.n; ++k) if (posBeats >= plan.e[k] - 1.0e-9) segStart = plan.e[k];
        const bool stutLine = usePat
            ? patternSlot (pat, (p - buildStartPpq - segStart) / stutUnit) != patternSlot (pat, (pPrev - buildStartPpq - segStart) / stutUnit)
            : autoActive
            ? std::floor ((p - buildStartPpq) / stutUnit + 1.0e-9) != std::floor ((pPrev - buildStartPpq) / stutUnit + 1.0e-9)
            : gridIdx (p, stutUnit) != gridIdx (pPrev, stutUnit);
        // Octave arp: every other slice an octave up
        auto arpRate = [&]() -> double
        {
            if (rMode != 13 || ! autoActive) return 1.0;
            const long i = (long) std::floor ((p - buildStartPpq) / stutUnit + 1.0e-9);
            return (i & 1) != 0 ? 2.0 : 1.0;
        };

        if (wantStage == 0)
            stage = 0; // mix fades out below
        else if (wantStage != stage)
        {
            if (stutLine) // wait for the next slice boundary so the loop starts on the grid
            {
                const int want = juce::jlimit (32, histSize - 1, (int) std::lround (spb * stutUnit * (usePat ? pat.maxGap : 1.0)) + 2);
                if (liftRec)
                    captureLen = juce::jmax (32, recPos); // the build's own start, recorded above
                else if (stage == 0 || want > captureLen)
                {
                    // Grab the phrase once, when the repeats start. Take enough for the longest
                    // step of this style, so every later (shorter) step cuts up the SAME phrase
                    // from its start instead of grabbing new audio.
                    // The grab ends just before this sample (the first sample of the new slot), so
                    // slot[0] is the first sample of the beat that was just heard.
                    const int longest = (int) std::lround (spb * juce::jmax (1.0, beatsFor (rMode, planMode (rMode) ? 3 : 1, barBeats))) + 2;
                    captureLen = juce::jlimit (32, histSize - 2, juce::jmax (want, longest));
                    for (int c = 0; c < numCh; ++c)
                        for (int i = 0; i < captureLen; ++i)
                            stut[c][(size_t) i] =
                                hist[c][(size_t) ((((writePos - 1 - captureLen + i) % histSize) + histSize) % histSize)];
                }
                // first slice of a Lift build: the live track was already faded out just before
                // this line (below), so the repeat takes over at once and none of the next beat leaks
                if (stage == 0 && autoActive && repeatAmt >= 0.999f)
                    stutMixSm.setCurrentAndTargetValue (repeatAmt);
                stage = wantStage;
                sliceLen = juce::jmin (want, captureLen);
                stutPos = 0;
                sliceRate = arpRate();
                sliceLog[sliceCount.load() % 256] = sampleIdx;
                sliceCount.fetch_add (1);
                sliceAge = 0;
            }
        }
        else if (stutLine && sliceLen > 0)
        {
            stutPos = 0; // re-lock every slice so it can never drift off the grid
            sliceRate = arpRate();
            sliceLog[sliceCount.load() % 256] = sampleIdx;
            sliceCount.fetch_add (1);
            sliceAge = 0;
        }
        if (sliceAge < (1 << 30)) ++sliceAge;

        stutMixSm.setTargetValue (stage > 0 ? repeatAmt : 0.f);
        const float mixAmt = stutMixSm.getNextValue();
        const bool stutActive = sliceLen > 0 && (stage > 0 || mixAmt > 1.0e-4f);

        // The repeat of a Lift build starts on beat 2 (after hearing beat one). Over the last
        // 32 samples before that line the live track fades out, so the hand-over has no click and
        // the hit on beat 2 is never heard.
        float liveIn = 1.f;
        if (autoActive && stage == 0 && repeatOn && repeatAmt >= 0.999f)
        {
            const double toEntry = buildStartPpq + entry - p;
            if (toEntry > 0.0 && toEntry <= 32.0 * pps)
                liveIn = (float) (toEntry / (32.0 * pps));
        }

        float x[kMaxCh] = { 0.f, 0.f };
        float punch[kMaxCh] = { 0.f, 0.f };
        if (stutActive)
        {
            const int i0 = juce::jlimit (0, sliceLen - 1, (int) stutPos);
            const int i1 = i0 + 1 < sliceLen ? i0 + 1 : 0;
            const float fr = (float) (stutPos - (double) i0);
            const int fade = juce::jmax (1, juce::jmin (16, sliceLen / 8));
            const float stutGain = juce::jmin (1.f, (float) juce::jmin (i0, sliceLen - 1 - i0) / (float) fade);
            // Half of the repeat goes around the rising filter (through a gentle 90 Hz high-pass),
            // so the short late slices (mostly kick) stay punchy instead of being filtered away.
            const float pt = fType != 0 ? 0.5f : 0.f;
            for (int c = 0; c < numCh; ++c)
            {
                const float st = (stut[c][(size_t) i0] * (1.f - fr) + stut[c][(size_t) i1] * fr) * stutGain;
                // a clean repeat: the live track is replaced, not layered under it (two patterns at
                // once sound out of time)
                x[c] = in[c] * (1.f - mixAmt) + st * mixAmt * (1.f - pt);
                if (pt > 0.f)
                    punch[c] = punchHp.processSample (c, st * mixAmt * pt);
            }
            stutPos += sliceRate;
            if (stutPos >= (double) sliceLen)
                stutPos -= (double) sliceLen;
        }
        else
        {
            for (int c = 0; c < numCh; ++c)
                x[c] = in[c] * liveIn;
        }

        // ---- control-rate updates (every 32 samples) ----
        if ((s & 31) == 0)
        {
            // SLICE MOTION: every repeat slice kicks the other effects, so they pump with the
            // repeats (1, 2, 4, then 8 times a beat) instead of only rising: the filter opens a
            // little on each slice and settles, the riser ducks under the slice and swells back.
            // Grows with the build; also runs while the Build knob is parked on a division.
            const float sliceEnv = (stage > 0 && sliceLen > 0)
                                       ? std::exp (-(float) sliceAge / (0.35f * (float) sliceLen)) : 0.f;
            const float motion = sliceEnv * (0.25f + 0.75f * bs);
            const float bsF = juce::jmin (1.f, bs + 0.12f * motion);
            filtAmt = filterAmt * std::pow (bsF, 1.3f);
            switch (fType)
            {
                case 1:
                    hpf.setCutoffFrequency (juce::jmin (20.f * std::pow (50.f, filtAmt), maxF)); // up to 1 kHz: thins the mix, keeps it
                    hpf.setResonance (0.7f + 1.3f * filtAmt);
                    break;
                case 2:
                    hpf.setCutoffFrequency (juce::jmin (20.f * std::pow (50.f, filtAmt), maxF));
                    hpf.setResonance (1.2f + 2.5f * filtAmt);
                    break;
                case 3:
                    bpf.setCutoffFrequency (juce::jmin (150.f * std::pow (12.f, filtAmt), maxF)); // up to 1.8 kHz
                    bpf.setResonance (0.8f + 1.2f * filtAmt);
                    break;
                case 4:
                    lpf.setCutoffFrequency (juce::jmax (400.f, juce::jmin (20000.f * std::pow (0.02f, filtAmt), maxF))); // down to 400 Hz
                    lpf.setResonance (0.7f + 1.0f * filtAmt);
                    break;
                case 5:
                    hpf.setCutoffFrequency (juce::jmin (20.f * std::pow (25.f, filtAmt), maxF)); // up to 500 Hz
                    hpf.setResonance (0.8f + filtAmt);
                    lpf.setCutoffFrequency (juce::jmax (400.f, juce::jmin (20000.f * std::pow (0.35f, filtAmt), maxF)));
                    lpf.setResonance (0.8f + filtAmt);
                    break;
                default: break;
            }

            riserGain = riserAmt * bs * bs * (1.f - 0.45f * motion);
            noiseF.setCutoffFrequency (juce::jmin (sw.noiseLo * std::pow (sw.noiseHi / sw.noiseLo, bs), maxF));
            if (sw.swellGain > 0.f)
                swellHp.setCutoffFrequency (juce::jmin (150.f * std::pow (25.f, bs), maxF)); // 150 Hz .. 3.75 kHz
            if (sw.shepGain > 0.f && shepRoot < 0 && riserGain > 0.f)
            {
                const int r = detectRoot();
                if (r >= 0) shepRoot = r;
            }
            sweepFreq = sw.sineLo * std::pow (sw.sineHi / sw.sineLo, bs);

            // Space grows with the build: more reverb / echo, narrower stereo
            const float sp = spaceAmt * std::pow (bs, 1.5f);
            revWet  = (spType == 1 || spType == 4 || spType == 5) ? sp * (spType == 5 ? 0.6f : 0.7f) : 0.f;
            echoWet = (spType == 2 || spType == 5) ? sp * (spType == 5 ? 0.45f : 0.6f) : 0.f;
            // the music steps back as the wash grows, so the space replaces level instead of adding it
            spaceDuck = 1.f - 0.35f * juce::jmin (1.f, revWet + echoWet);
            echoFb  = 0.25f + 0.25f * bs;
            width   = (spType == 3 || spType == 4) ? 1.f - 0.9f * spaceAmt * bs : 1.f;
        }

        // ---- swoosh tones ----
        risePhase  += twoPi * (double) sweepFreq / sr;
        risePhase2 += twoPi * (double) sweepFreq * 1.5 / sr;
        if (risePhase  > twoPi) risePhase  -= twoPi;
        if (risePhase2 > twoPi) risePhase2 -= twoPi;
        const float tones = (std::sin ((float) risePhase) * sw.sineGain
                             + std::sin ((float) risePhase2) * sw.sine2Gain) * riserGain;

        // ---- the riser made of the track (0.9) ----
        float swellOut[kMaxCh] = { 0.f, 0.f }, shep[kMaxCh] = { 0.f, 0.f };
        float noiseBreath = 1.f;
        if (riserGain > 0.f && (sw.swellGain > 0.f || sw.noiseGain > 0.f))
        {
            // the track's top end, rising: feeds the swell, and its hits make the noise breathe
            float hp[kMaxCh] = { 0.f, 0.f };
            for (int c = 0; c < numCh; ++c) hp[c] = swellHp.processSample (c, x[c]);
            const float a = std::abs (hp[0]) + (numCh > 1 ? std::abs (hp[1]) : 0.f);
            hitEnv += (a > hitEnv ? 0.05f : 0.0015f) * (a - hitEnv);
            hitAvg += 0.00005f * (hitEnv - hitAvg);
            noiseBreath = 0.8f + 0.2f * juce::jlimit (0.f, 2.f, hitEnv / (hitAvg + 1.0e-6f));
            if (sw.swellGain > 0.f)
            {
                float l = hp[0], r = numCh > 1 ? hp[1] : hp[0];
                swellVerb.processStereo (&l, &r, 1);
                const float g = riserGain * sw.swellGain;
                swellOut[0] = l * g;
                if (numCh > 1) swellOut[1] = r * g;
            }
        }
        if (riserGain > 0.f && sw.shepGain > 0.f)
        {
            // ENDLESS RISE: 7 octave-spaced partials glide up together; a bell curve over pitch fades
            // them in at the bottom and out at the top, so the rise never ends. It speeds up with
            // the build (an octave every 2 bars at the start, 4x faster at the end).
            const double spbNow = juce::jmax (1.0, spb);
            shepPos += (1.0 + 3.0 * bs) / (8.0 * spbNow);
            if (shepPos >= 1.0)
            {
                shepPos -= 1.0;
                // every partial has climbed an octave: it becomes the next one up (same pitch, same
                // phase), the top one (silent, far up the bell) drops off and a new one starts at the bottom
                for (int k = kShep - 1; k > 0; --k) shepPh[k] = shepPh[k - 1];
                shepPh[0] = 0.0;
            }
            // glide (never jump) to the detected root, the short way round, over about half a second,
            // so finding the key mid-build makes no audible hit
            const int root = shepRoot >= 0 ? shepRoot : 9;
            double to = (double) root;
            while (to - shepSemi > 6.0) to -= 12.0;
            while (shepSemi - to > 6.0) to += 12.0;
            shepSemi += (to - shepSemi) * (1.0 - std::exp (-1.0 / (0.5 * sr)));
            const double base = 440.0 * std::pow (2.0, (24.0 + shepSemi - 69.0) / 12.0); // the root, low octave
            float sum = 0.f, sumR = 0.f;
            for (int k = 0; k < kShep; ++k)
            {
                const double oct = k + shepPos;                       // octaves above base
                const double f = base * std::pow (2.0, oct);
                shepPh[k] += f / sr;
                if (shepPh[k] >= 1.0) shepPh[k] -= 1.0;
                const float d = (float) (oct - 3.5 - 1.5 * bs);       // bell centre climbs with the build (~0.4 kHz -> ~1.5 kHz)
                const float w = std::exp (-0.5f * d * d / (1.3f * 1.3f));
                const float ph = (float) shepPh[k] * juce::MathConstants<float>::twoPi;
                sum  += w * std::sin (ph);
                sumR += w * std::sin (ph + 0.9f);                     // a little width
            }
            const float g = riserGain * sw.shepGain * 0.45f;
            shep[0] = std::tanh (1.4f * sum * 0.5f) * g;
            if (numCh > 1) shep[1] = std::tanh (1.4f * sumR * 0.5f) * g;
        }

        float out[kMaxCh] = { 0.f, 0.f };
        float music[kMaxCh] = { 0.f, 0.f };
        for (int c = 0; c < numCh; ++c)
        {
            float y = x[c];
            switch (fType)
            {
                case 1: case 2: y = hpf.processSample (c, x[c]); break;
                case 3:
                {
                    const float bp = bpf.processSample (c, x[c]);
                    y = x[c] * (1.f - filtAmt) + bp * filtAmt * 2.f;
                    break;
                }
                case 4: y = lpf.processSample (c, x[c]); break;
                case 5: y = lpf.processSample (c, hpf.processSample (c, x[c])); break;
                default: break;
            }
            const float noise = (riserGain > 0.f && sw.noiseGain > 0.f)
                ? noiseF.processSample (c, rng.nextFloat() * 2.f - 1.f) * riserGain * sw.noiseGain * noiseBreath : 0.f;
            music[c] = y + punch[c];
            out[c] = noise + tones + swellOut[c] + shep[c];
        }

        // ---- last bar: nothing below 300 Hz (24 dB/octave), faded in over 2 ms on its line and out
        // over 2 ms at the drop. The music is cut here, before the level makeup, so the repeat is
        // turned up to stay in the mix; everything else is cut again after the space (below). ----
        lowCutSm.setTargetValue (cutNow ? 1.f : 0.f);
        const float lc = lowCutSm.getNextValue();
        const bool lcRun = lc > 0.f || lowCutSm.isSmoothing();
        if (lcRun)
            for (int c = 0; c < numCh; ++c)
            {
                const float h = lowCutM2.processSample (c, lowCutM1.processSample (c, music[c]));
                music[c] += (h - music[c]) * lc;
            }

        // ---- level makeup: if the rising filter takes the music more than 6 dB under the dry track,
        // it is turned up (by up to 6 dB). Only the build's own sound is turned up: the dry track is
        // never mixed back in (that layered the original drums over the repeat, out of time) ----
        {
            float eIn = 0.f, eMus = 0.f;
            for (int c = 0; c < numCh; ++c)
            {
                eIn  += in[c] * in[c];
                eMus += music[c] * music[c];
            }
            guardIn  += (eIn  > guardIn  ? guardFast : guardA) * (eIn  - guardIn);
            guardMus += (eMus > guardMus ? guardFast : guardA) * (eMus - guardMus);
            float wantG = 1.f;
            const float target = 0.25f * guardIn; // (-6 dB)^2 of the dry level
            if (b > 1.0e-6f && guardIn > 1.0e-10f && guardMus < target)
                wantG = guardMus > 1.0e-12f ? juce::jlimit (1.f, 2.f, std::sqrt (target / guardMus)) : 1.f;
            guardG += (wantG > guardG ? guardAtk : guardRel) * (wantG - guardG);
            for (int c = 0; c < numCh; ++c)
                out[c] += music[c] * guardG;
        }

        // ---- space: ping-pong echo, reverb, stereo narrowing ----
        if (spType > 0)
        {
            // what feeds the echo and reverb. The last bar stops feeding them, so the 1/32 repeats
            // are tight and dry on top of a wash that is already fading: a clean run into the drop
            spaceSendSm.setTargetValue (lastBar ? 0.f : 1.f);
            const float send = spaceSendSm.getNextValue();
            const float pre[kMaxCh] = { out[0] * send, (numCh > 1 ? out[1] : out[0]) * send };
            for (int c = 0; c < numCh; ++c)
                out[c] *= spaceDuck;
            if (spType == 2 || spType == 5)
            {
                // quarter-note ping-pong echo (every repeat lands on a beat), darkened in the feedback path
                const int D = juce::jlimit (1, echoSize - 1, (int) std::lround (spb));
                const int rd = (echoPos - D + echoSize) % echoSize;
                const float lpC = 0.35f;
                float rdv[kMaxCh] = { 0.f, 0.f };
                for (int c = 0; c < numCh; ++c)
                {
                    echoLp[c] += lpC * (echo[c][(size_t) rd] - echoLp[c]);
                    rdv[c] = echoLp[c];
                }
                if (numCh > 1)
                {
                    const float mono = 0.5f * (pre[0] + pre[1]);
                    echo[0][(size_t) echoPos] = mono + echoFb * rdv[1];
                    echo[1][(size_t) echoPos] = echoFb * rdv[0];
                }
                else
                    echo[0][(size_t) echoPos] = pre[0] + echoFb * rdv[0];
                echoPos = (echoPos + 1) % echoSize;
                for (int c = 0; c < numCh; ++c)
                    out[c] += rdv[c] * echoWet;
            }
            if (spType == 1 || spType == 4 || spType == 5)
            {
                float rl = pre[0], rr = pre[1];
                if (numCh > 1) reverb.processStereo (&rl, &rr, 1);
                else           reverb.processMono (&rl, 1);
                out[0] += rl * revWet;
                if (numCh > 1) out[1] += rr * revWet;
            }
            if (numCh > 1 && width < 0.999f)
            {
                const float mid = 0.5f * (out[0] + out[1]);
                const float side = 0.5f * (out[0] - out[1]) * width;
                out[0] = mid + side;
                out[1] = mid - side;
            }
        }

        // ---- last bar, everything else (swoosh, space): nothing below 300 Hz. The pulse is added
        // after this (it sits far above 300 Hz). ----
        if (lcRun)
        {
            for (int c = 0; c < numCh; ++c)
            {
                const float h = lowCut2.processSample (c, lowCut1.processSample (c, out[c]));
                out[c] += (h - out[c]) * lc;
            }
            lowCutFresh = false;
        }
        else if (! lowCutFresh)
        {
            lowCut1.reset(); lowCut2.reset(); lowCutM1.reset(); lowCutM2.reset();
            lowCutFresh = true;
        }

        // ---- drop: silent gap, then the impact ----
        if (gapRemaining > 0)
        {
            for (int c = 0; c < numCh; ++c) out[c] = 0.f;
            if (--gapRemaining == 0 && impactIdx != 0)
            {
                fireImpact();
            }
        }
        // ---- the drop: the untouched track replaces the build (see startDrop) ----
        {
            if (dropped && (autoActive || manualSm.getTargetValue() > 0.f || startPending || dropPending))
            {
                dropped = false; // a new build (or the Build knob) takes over again
                dropSnapSm.setCurrentAndTargetValue (0.f);
            }
            const float ds = dropSnapSm.getNextValue();
            if (ds > 0.f)
                for (int c = 0; c < numCh; ++c)
                    out[c] += (in[c] - out[c]) * ds;
        }

        if (impactActive)
        {
            const auto& im = kImpact[impactIdx];
            const float t = (float) impactT;
            const float a = impactAmt * kImpactLevel;

            // (no dip of the music under the hit: the first kick of the drop keeps all its punch)

            // boom: falling sine, saturated (adds harmonics that small speakers can play)
            const float f = impF1 + (impF0 - impF1) * std::exp (-t * im.fRate);
            impactPhase += twoPi * (double) f / sr;
            if (impactPhase > twoPi) impactPhase -= twoPi;
            const float env = std::exp (-t * im.envRate);
            const float boom = std::tanh (im.drive * std::sin ((float) impactPhase)) / std::tanh (im.drive)
                               * env * im.boom;

            // click on the 1: a few milliseconds of bright noise
            const float clickEnv = im.click * std::exp (-t * 400.f);
            // crash: high-passed noise, different in each ear for width
            const float crEnv = im.crash * std::exp (-t * im.crashRate) * juce::jmin (1.f, t * 500.f);

            // the bright part (click + crash); two high-pass stages keep its noise out of the bass
            float top[kMaxCh] = { 0.f, 0.f };
            for (int c = 0; c < numCh; ++c)
            {
                const float n = rng.nextFloat() * 2.f - 1.f;
                crashLp[c] += crashA * (n - crashLp[c]);
                const float h1 = n - crashLp[c];
                crashLp2[c] += crashA * (h1 - crashLp2[c]);
                const float crash = (h1 - crashLp2[c]) * crEnv;
                top[c] = ((rng.nextFloat() * 2.f - 1.f) * clickEnv + crash) * a;
            }

            // reverb tail on the bright part only: the boom stays dry and in tune (a clean low end)
            float vl = 0.f, vr = 0.f;
            if (im.verb > 0.f)
            {
                vl = top[0] * im.verb;
                vr = (numCh > 1 ? top[1] : top[0]) * im.verb;
                impactVerb.processStereo (&vl, &vr, 1);
            }
            out[0] += boom * a + top[0] + vl;
            if (numCh > 1) out[1] += boom * a + top[1] + vr;

            impactT += 1.0 / sr;
            if (impactT > impactEnd)
                impactActive = false;
        }

        // ---- output stage: lookahead peak limiter, then crossfade with the untouched input ----
        // The gain needed for this sample goes into a sliding minimum over the lookahead window,
        // which is then averaged over the same window. That gain is always at or below what the
        // delayed sample needs, so the output never passes the ceiling, and it moves smoothly
        // (no clipping, no clicks). Release is 80 ms.
        {
            float pk = 0.f;
            for (int c = 0; c < numCh; ++c)
                pk = juce::jmax (pk, std::abs (out[c]));
            const float req = pk > kCeiling ? kCeiling / pk : 1.f;

            const int cap = (int) qVal.size();
            while (qCount > 0 && qVal[(size_t) ((qHead + qCount - 1) % cap)] >= req)
                --qCount;
            const int back = (qHead + qCount) % cap;
            qVal[(size_t) back] = req;
            qIdx[(size_t) back] = sampleIdx;
            ++qCount;
            while (qIdx[(size_t) qHead] < sampleIdx - la)
            {
                qHead = (qHead + 1) % cap;
                --qCount;
            }
            const float hold = qVal[(size_t) qHead];

            boxSum += (double) hold - (double) boxBuf[(size_t) boxPos];
            boxBuf[(size_t) boxPos] = hold;
            boxPos = (boxPos + 1) % la;
            const float box = juce::jmin (1.f, (float) (boxSum / (double) la));
            limG = juce::jmin (box, limG + (1.f - limG) * relCoef);
            blkMinG = juce::jmin (blkMinG, limG);

            const float m = activeSm.getNextValue();
            for (int c = 0; c < numCh; ++c)
            {
                const float dryD = dDry[c][(size_t) dPos];
                const float wetD = juce::jlimit (-kCeiling, kCeiling, dWet[c][(size_t) dPos] * limG);
                dDry[c][(size_t) dPos] = in[c];
                dWet[c][(size_t) dPos] = out[c];
                d[c][s] = m >= 1.f ? wetD : dryD + (wetD - dryD) * m;
            }
            dPos = (dPos + 1) % la;
            ++sampleIdx;
        }
    }
    limiterMinGain.store (blkMinG);
    bypassed.store (! activeSm.isSmoothing() && activeSm.getCurrentValue() <= 0.f);

    lastBuild = b;
    expectedPpq = ppq0 + n * pps;
    freePpq = expectedPpq;
    if (gapRemaining == 0)
        autoDropGap = false;
    buildLevel.store (autoDropGap ? 1.f : liftNow);
    autoDriving.store (autoActive || autoDropGap);
    repeatStage.store (stage);
    repeatUnitNow.store (stage > 0 ? (float) beatsFor (rMode, stage, barBeats) : 0.f);
    lastBarOn.store (lastBar);

    // status for the display
    int st = 0;
    if (dropPending) st = 4;
    else if (startPending) st = 1;
    else if (autoActive) st = autoFrac >= 1.0 ? 3 : 2;
    else if (b > 0.02f) st = b >= 0.98f ? 3 : 2;
    autoState.store (st);

    // input level / onset detection for the visuals (block-rate)
    const float rel = std::pow (0.5f, (float) n / (float) (0.12 * sr)); // ~120 ms release
    smLevel = juce::jmax (blkPeak, smLevel * rel);
    smLow   = juce::jmax (blkLow,  smLow * rel);
    smHigh  = juce::jmax (blkHigh, smHigh * rel);
    inLevel.store (smLevel);
    inLow.store (smLow);
    inHigh.store (smHigh);

    sinceOnset += n;
    if (blkPeak > 0.03f && blkPeak > slowPeak * 1.7f && sinceOnset > (int) (0.07 * sr))
    {
        onsetCount.fetch_add (1);
        sinceOnset = 0;
    }
    slowPeak += (blkPeak - slowPeak) * juce::jmin (1.f, (float) n / (float) (0.25 * sr));
}

juce::AudioProcessorEditor* SkyliftProcessor::createEditor()
{
    return new SkyliftEditor (*this);
}

void SkyliftProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void SkyliftProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            // restoring a session must not re-apply the preset over the saved tweaks
            appliedPreset = (int) apvts.getRawParameterValue ("preset")->load();
        }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SkyliftProcessor();
}
