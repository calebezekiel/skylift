// Headless check for Skylift, run on GitHub (see the "check" job in .github/workflows/build.yml).
//
// For every preset it plays a test drum loop at 128 BPM through the plugin, presses LIFT
// in the first bar, and checks that:
//   - the build starts on the next bar line and drops by itself exactly where it ends
//   - the beat repeat starts on the first beat of the build (presets that use one)
//   - the beat repeat starts on beat 3 of the build: half notes, quarter notes, eighth notes, then the first bar again
//   - the output never clips past the limiter and never goes NaN / infinite
// It also writes WAV previews of the first 15 presets and a screenshot of the interface mid-build.
// Exit code 0 = every check passed.

#include <juce_audio_utils/juce_audio_utils.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/Presets.h"
#include "../Source/Themes.h"
#include <cstdio>
#include <cstring>
#include <limits>

namespace
{
    // sample rate and tempo of the current test (the matrix changes them; most checks use 48 kHz, 128 BPM)
    double kRate = 48000.0;
    double kBpm = 128.0;
    constexpr int kBlock = 512;
    double kSpb = 60.0 / 128.0 * 48000.0; // samples per beat
    void setRate (double sr, double bpm) { kRate = sr; kBpm = bpm; kSpb = 60.0 / bpm * sr; }
    float gInputGain = 0.5f;               // test-loop level: 0.5 = a mix at about -7 dBFS
    double gLoopShift = 0.0;               // semitones: transposes the test loop's bass and chord (0 = A minor)
    int gLoopKind = 0;                     // 0 = club loop (kick on every beat); 1 = breakdown: no drums, pads ducked
                                           //     on every beat (sidechain), so the start of each beat is nearly silent

    struct TestHead : juce::AudioPlayHead
    {
        double ppq = 0.0, bpm = -1.0; // bpm < 0: the test's tempo
        int num = 4, den = 4;
        bool playing = true;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo i;
            i.setBpm (bpm > 0.0 ? bpm : kBpm);
            i.setTimeSignature (TimeSignature { num, den });
            i.setIsPlaying (playing);
            i.setPpqPosition (ppq);
            const double barBeats = num * 4.0 / den;
            i.setPpqPositionOfLastBarStart (std::floor (ppq / barBeats + 1.0e-9) * barBeats);
            return i;
        }
    };

    // ---- "real-sounding" test song (gLoopKind 2), used for the renders and part of the matrix ----
    // Four-on-the-floor kick, clap on 2 and 4, 16th hats with an open hat on the off-beats, a sub bass
    // and a supersaw chord progression (Am - F - C - G, one chord per bar) pumped by a sidechain,
    // and a 16th pluck arp. Every sample is computed from its absolute position, so it is the same
    // whatever the block size.
    inline float hashNoise (juce::int64 i, int salt)
    {
        juce::uint64 x = (juce::uint64) i * 0x9E3779B97F4A7C15ull + (juce::uint64) salt * 0xBF58476D1CE4E5B9ull;
        x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 27; x *= 0x94D049BB133111EBull; x ^= x >> 31;
        return (float) ((double) (x >> 11) / 9007199254740992.0 * 2.0 - 1.0);
    }

    inline double polyBlepSaw (double t, double f, double phase0)
    {
        const double dt = f / kRate;
        double ph = f * t + phase0;
        ph -= std::floor (ph);
        double v = 2.0 * ph - 1.0;
        if (ph < dt)            { const double x = ph / dt;             v -= x + x - x * x - 1.0; }
        else if (ph > 1.0 - dt) { const double x = (ph - 1.0) / dt;     v -= x * x + x + x + 1.0; }
        return v;
    }

    float songSample (juce::int64 idx, int ch)
    {
        const double twoPi = juce::MathConstants<double>::twoPi;
        const double t = (double) idx / kRate;
        const double beatPos = (double) idx / kSpb;
        const int beat = (int) std::floor (beatPos);
        const double inBeat = (beatPos - beat) * kSpb / kRate;                 // seconds since the beat
        const double six = beatPos * 4.0;
        const int sixIdx = (int) std::floor (six);
        const double inSix = (six - sixIdx) * kSpb / 4.0 / kRate;              // seconds since the 16th
        const int bar = (beat / 4) % 4;
        static const int roots[4]  = { 57, 53, 48, 55 };                       // A, F, C, G
        static const int thirds[4] = { 3, 4, 4, 4 };                           // Am, F, C, G
        auto mtof = [] (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); };

        double v = 0.0;
        // kick
        const double kf = 48.0 + 110.0 * std::exp (-inBeat * 35.0);
        v += std::sin (twoPi * kf * inBeat) * std::exp (-inBeat * 7.0) * 0.55;
        v += hashNoise (idx, 1) * std::exp (-inBeat * 400.0) * 0.15;           // click
        // clap on 2 and 4
        if (beat % 2 == 1)
        {
            double e = 0.0;
            for (double tk : { 0.0, 0.008, 0.016 })
                if (inBeat >= tk) e = std::max (e, std::exp (-(inBeat - tk) * 140.0));
            e = std::max (e, inBeat >= 0.016 ? 0.5 * std::exp (-(inBeat - 0.016) * 22.0) : 0.0);
            v += hashNoise (idx, 2 + ch) * e * 0.22;
        }
        // hats: closed 16ths, open hat on the off-beat 8ths
        v += hashNoise (idx, 4 + ch) * std::exp (-inSix * 90.0) * (sixIdx % 2 == 1 ? 0.06 : 0.035);
        if (sixIdx % 4 == 2)
            v += hashNoise (idx, 6 + ch) * std::exp (-inSix * 14.0) * 0.045;
        // sidechain pump for the tonal parts
        const double pump = 0.2 + 0.8 * (1.0 - std::exp (-inBeat * 9.0));
        // sub bass on the root
        v += std::sin (twoPi * mtof (roots[bar] - 24) * t) * 0.16 * pump;
        // supersaw chord: root, third, fifth, three detuned voices each, spread left/right
        double saw = 0.0;
        for (int n = 0; n < 3; ++n)
        {
            const double m = roots[bar] + (n == 0 ? 0 : n == 1 ? thirds[bar] : 7);
            const double f = mtof (m);
            for (int d = -1; d <= 1; ++d)
            {
                const double det = 1.0 + d * (ch == 0 ? 0.0035 : 0.0042);
                saw += polyBlepSaw (t, f * det, 0.13 * (n * 3 + d + 1));
            }
        }
        v += saw * 0.022 * pump;
        // pluck arp on 16ths through the chord, an octave up
        const int step = sixIdx % 4;
        const double am = roots[bar] + 12 + (step == 0 ? 0 : step == 1 ? thirds[bar] : step == 2 ? 7 : 12);
        v += polyBlepSaw (t, mtof (am), 0.5) * std::exp (-inSix * 22.0) * 0.05;
        return (float) v;
    }

    // A simple club loop: kick on every beat, clap on 2 and 4, off-beat hats, sustained chord + bass
    void makeLoop (juce::AudioBuffer<float>& buf, int startSample)
    {
        juce::Random r (1234 + startSample);
        for (int s = 0; s < buf.getNumSamples(); ++s)
        {
            const double abs = (double) (startSample + s);
            const double beatPos = abs / kSpb;
            const double inBeat = (beatPos - std::floor (beatPos)) * kSpb / kRate; // seconds since beat
            const int beat = (int) std::floor (beatPos);
            const double tHalf = std::fmod (beatPos + 0.5, 1.0) * kSpb / kRate;    // seconds since off-beat
            const double t = abs / kRate;

            float v = 0.f;
            if (gLoopKind == 0 || gLoopKind == 3)
            {
                const double kf = 50.0 + 100.0 * std::exp (-inBeat * 30.0);
                v += (float) (std::sin (juce::MathConstants<double>::twoPi * kf * inBeat) * std::exp (-inBeat * 9.0) * 0.6);
                if (gLoopKind == 3) // a click on the kick (as most real kicks have), so its timing can be heard and measured
                    v += (r.nextFloat() * 2.f - 1.f) * (float) std::exp (-inBeat * 1500.0) * 0.5f;
                if (beat % 2 == 1)
                    v += (r.nextFloat() * 2.f - 1.f) * (float) std::exp (-inBeat * 25.0) * 0.25f;
                v += (r.nextFloat() * 2.f - 1.f) * (float) std::exp (-tHalf * 60.0) * 0.08f;
            }
            if (gLoopKind == 2)
            {
                buf.setSample (0, s, songSample (startSample + s, 0) * gInputGain);
                buf.setSample (1, s, songSample (startSample + s, 1) * gInputGain);
                continue;
            }
            // breakdown: louder pads, pumped by a sidechain that pulls them nearly silent on every beat
            const float padGain = (gLoopKind == 0 || gLoopKind == 3) ? 1.f : 2.5f * (float) (0.03 + 0.97 * (1.0 - std::exp (-inBeat * 10.0)));
            for (double f0 : { 55.0, 220.0, 261.6, 329.6 })
            {
                const double f = f0 * std::pow (2.0, gLoopShift / 12.0);
                v += (float) std::sin (juce::MathConstants<double>::twoPi * f * t) * (f0 < 100.0 ? 0.12f : 0.05f) * padGain;
            }

            v *= gInputGain;
            buf.setSample (0, s, v);
            buf.setSample (1, s, v * 0.97f);
        }
    }

    struct Result
    {
        bool ok = true;
        juce::String notes;
        void fail (const juce::String& why) { ok = false; notes << why << "; "; }
    };

    const int kBarsFor[6] = { 1, 2, 4, 8, 16, 32 };

    // ---- THE SPEC of a Lift build, written out here independently of the plugin ----
    // (the owner's demo, 2026-12-11, measured from his audio: an 8-bar build at 120 BPM is 4 bars
    // of half-note slices, 2 of quarter notes, 1 of eighth notes, then the first bar once more
    // straight through, then the drop; every slice restarts the start of the build. The owner,
    // later the same day: in longer builds, after the first 4 bars the rate doubles every 2 bars.)
    // So a build of 8 bars or more: half notes for 4 bars, 1/4 for 2, 1/8 for 2, 1/16 for 2, then
    // 1/32 to the last bar, which replays the first bar straight (each part ends early if the last
    // bar comes first). Shorter builds: the 8-bar proportions (half, a quarter, an eighth, rounded
    // down to a bar, beat, half or quarter beat: the largest that fits in an eighth of the build),
    // then the longest of a bar, 1/2, 1/4, 1/8 that fits the last eighth. The repeat's first slice
    // is on beat 3. The last bar (the last beat of a 1-bar build) has nothing below 300 Hz.
    struct SpecPlan { std::vector<double> from, unit; double cut, len; int rep = 1; };
    // the owner's plan (2026-12-12): the base rate (1/2 notes, or 1/4 for Accelerating x2 = style 7)
    // for 4 bars, then twice as fast every 2 bars to the drop, down to 1/32. Builds under 8 bars:
    // base for half, 2x for a quarter, 4x for the last quarter. The first slice is one base slice in
    // (but at least a beat). The last bar (the last beat of a 1-bar build) has nothing below 300 Hz.
    SpecPlan specPlan (int rep, double len, double barBeats)
    {
        SpecPlan sp;
        sp.len = len; sp.rep = rep;
        const double lastBar = len >= 2.0 * barBeats - 1.0e-9 ? barBeats : len >= 2.0 - 1.0e-9 ? 1.0 : 0.0;
        sp.cut = len - lastBar;
        const double base = rep == 7 ? 1.0 : (rep == 14 && len >= 8.0 * barBeats - 1.0e-9) ? barBeats : 2.0; // x2 from 1/4 notes, Slow burn (8+ bars) from a bar
        if (rep == 9 && len >= 8.0 * barBeats - 1.0e-9) // Classic (bar replay), the 0.9 plan
        {
            const double end = len - barBeats;
            const double starts[5] = { 0.0, 4.0 * barBeats, 6.0 * barBeats, 8.0 * barBeats, 10.0 * barBeats };
            const double units[5] = { 2.0, 1.0, 0.5, 0.25, 0.125 };
            for (int k = 0; k < 5; ++k)
                if (starts[k] < end - 1.0e-9) { sp.from.push_back (starts[k]); sp.unit.push_back (units[k]); }
            sp.from.push_back (end); sp.unit.push_back (barBeats);
            return sp;
        }
        if (rep == 9)
        {
            double g = 0.25;
            for (double c : { barBeats, 1.0, 0.5, 0.25 }) if (len / 8.0 >= c - 1.0e-9) { g = c; break; }
            auto fl = [g] (double x) { return std::floor (x / g + 1.0e-9) * g; };
            const double s4 = fl (len * 0.875);
            double last = 0.5;
            for (double u : { barBeats, 2.0, 1.0, 0.5 }) if (u <= len - s4 + 1.0e-9) { last = u; break; }
            sp.from = { 0.0, fl (len * 0.5), fl (len * 0.75), s4 };
            sp.unit = { 2.0, 1.0, 0.5, last };
            return sp;
        }
        if (len >= 8.0 * barBeats - 1.0e-9)
        {
            double t = 0.0, u = base;
            while (t < len - 1.0e-9)
            {
                sp.from.push_back (t); sp.unit.push_back (u);
                if (u <= 0.125 + 1.0e-9) break;
                t = t < 1.0e-9 ? 4.0 * barBeats : t + 2.0 * barBeats;
                u = u >= barBeats - 1.0e-9 && base >= barBeats - 1.0e-9 && barBeats != 4.0 ? 2.0 : u * 0.5; // a bar, then 1/2 notes
            }
            return sp;
        }
        double g = 0.25;
        for (double c : { barBeats, 1.0, 0.5, 0.25 }) if (len / 8.0 >= c - 1.0e-9) { g = c; break; }
        auto fl = [g] (double x) { return std::floor (x / g + 1.0e-9) * g; };
        sp.from = { 0.0, fl (len * 0.5), fl (len * 0.75) };
        sp.unit = { base, std::max (0.125, base / 2.0), std::max (0.125, base / 4.0) };
        if (base >= barBeats - 1.0e-9) sp.unit = { base, 2.0, 1.0 }; // Slow burn: a bar, then 1/2, 1/4
        return sp;
    }
    // the rhythm patterns (owner, 2026-12-12), written out independently of the plugin: onsets in
    // a cell, in units of the segment's slice length, counted from the segment start; a pattern
    // holds down to its smallest unit, then the segment is a straight roll
    struct SpecPat { double cell; std::vector<double> on; double minUnit; };
    bool specPattern (int rep, SpecPat& p)
    {
        if (rep == 10) { p = { 1.5, { 0.0 }, 0.5 }; return true; }                     // dotted, 3 against 4
        if (rep == 11) { p = { 2.0, { 0.0, 0.75, 1.5 }, 0.5 }; return true; }          // 3-3-2
        if (rep == 12) { p = { 4.0, { 0.0, 1.0, 1.5, 2.5, 3.0 }, 0.25 }; return true; } // 5 of 8
        return false;
    }
    std::vector<double> specAllLines (const SpecPlan& sp)
    {
        std::vector<double> v;
        SpecPat pt;
        const bool hasPat = specPattern (sp.rep, pt);
        for (size_t k = 0; k < sp.from.size(); ++k)
        {
            const double a = sp.from[k], b = k + 1 < sp.from.size() ? sp.from[k + 1] : sp.len, u = sp.unit[k];
            if (hasPat && u >= pt.minUnit - 1.0e-9)
            {
                for (double c = 0.0; a + c * u < b - 1.0e-9; c += pt.cell)
                    for (double o : pt.on)
                        if (a + (c + o) * u < b - 1.0e-9) v.push_back (a + (c + o) * u);
            }
            else
                for (double t = std::ceil (a / u - 1.0e-9) * u; t < b - 1.0e-9; t += u) v.push_back (t);
        }
        return v;
    }
    double specEntry (const SpecPlan& sp)
    {
        const double e = std::max (1.0, sp.unit[0]);
        for (double t : specAllLines (sp)) if (t >= e - 1.0e-9) return t;
        return e;
    }
    // every beat (relative to the build start) where a repeat slice must start: from beat 3, on
    // every line of the part's own division counted from the build start, to the drop
    std::vector<double> specSliceLines (const SpecPlan& sp)
    {
        std::vector<double> v;
        const double e = specEntry (sp);
        for (double t : specAllLines (sp)) if (t >= e - 1.0e-9) v.push_back (t);
        return v;
    }
    double specUnitAt (const SpecPlan& sp, double pos)
    {
        pos += 1.0e-9;
        size_t k = 0;
        while (k + 1 < sp.from.size() && pos >= sp.from[k + 1]) ++k;
        return sp.unit[k];
    }

    // test-side 4th-order Butterworth filters (RBJ biquads), independent of the plugin's
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set (bool highPass, double f, double q, double sr)
        {
            const double w = juce::MathConstants<double>::twoPi * f / sr, cw = std::cos (w), al = std::sin (w) / (2.0 * q);
            const double a0 = 1.0 + al;
            if (highPass) { b0 = (1.0 + cw) / 2.0; b1 = -(1.0 + cw); b2 = (1.0 + cw) / 2.0; }
            else          { b0 = (1.0 - cw) / 2.0; b1 = 1.0 - cw;    b2 = (1.0 - cw) / 2.0; }
            b0 /= a0; b1 /= a0; b2 /= a0; a1 = -2.0 * cw / a0; a2 = (1.0 - al) / a0;
        }
        double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    struct Filter4
    {
        Biquad a, b;
        Filter4 (bool hp, double f, double sr) { a.set (hp, f, 0.5412, sr); b.set (hp, f, 1.3066, sr); }
        double run (double x) { return b.run (a.run (x)); }
    };

    void setChoice (SkyliftProcessor& p, const char* id, float plain)
    {
        auto* prm = p.apvts.getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
    }

    Result runPreset (int index, juce::AudioBuffer<float>* capture, SkyliftProcessor* keepForEditor = nullptr,
                      double stopAtFraction = 2.0)
    {
        Result res;
        std::unique_ptr<SkyliftProcessor> owned;
        SkyliftProcessor* proc = keepForEditor;
        if (proc == nullptr) { owned = std::make_unique<SkyliftProcessor>(); proc = owned.get(); }

        TestHead head;
        proc->setPlayHead (&head);
        proc->setPlayConfigDetails (2, 2, kRate, kBlock);
        setChoice (*proc, "preset", (float) (index + 1));
        proc->handleUpdateNowIfNeeded();
        proc->prepareToPlay (kRate, kBlock);

        const auto& pr = kPresets[index];
        const int bars = kBarsFor[pr.bars];
        if (bars < 4 || bars > 16) res.fail ("length " + juce::String (bars) + " bars is outside 4-16");
        const double startPpq = 4.0;                          // LIFT pressed in bar 1, starts at bar 2
        const double dropPpq = startPpq + bars * 4.0;         // where the build ends
        const double endPpq = stopAtFraction <= 1.0 ? startPpq + bars * 4.0 * stopAtFraction : dropPpq + 8.0;
        const int total = (int) std::ceil (endPpq * kSpb);

        if (capture != nullptr) capture->setSize (2, total);

        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        bool pressed = false;
        int drops0 = proc->dropCount.load();
        double firstStage = -1.0, dropAt = -1.0;
        float peak = 0.f, maxShown = 0.f, dryPeak = 0.f, buildPeak = 0.f;
        float minGain = 1.f;
        double cpuSeconds = 0.0;
        bool bad = false;
        const bool hasRepeat = pr.rep != 0 && pr.rAmt > 0.f;
        const bool planRepeat = hasRepeat && (pr.rep == 1 || pr.rep == 6 || pr.rep == 7 || (pr.rep >= 9 && pr.rep <= 14));
        const SpecPlan sp = specPlan (pr.rep, bars * 4.0, 4.0);
        const double finalStart = startPpq + sp.cut;                   // the last bar (no lows)
        double firstFinal = -1.0, dryEnergy = 0.0, lateEnergy = 0.0;
        int stepMismatch = 0, liveRepeatBlocks = 0;
        juce::String firstMismatch;
        Filter4 lowIn (false, 120.0, kRate), lowOut (false, 120.0, kRate);
        double liveLowIn = 0.0, liveLowOut = 0.0;
        long dryN = 0, lateN = 0;
        int stageLate = 0;
        double hitIn = 0.0, hitOut = 0.0; // bright energy just after the drop: input vs output
        // dropout check: level of every 1/16 note from the start of the build to a bar after the landing,
        // output vs the same 1/16 of the dry track (the output is compared after the plugin's latency)
        const int lat = proc->getLatencySamples();
        const double win = kSpb / 4.0;
        const int startS = (int) std::lround (startPpq * kSpb);
        const int nWin = (int) ((dropPpq + 4.0 - startPpq) * 4.0);
        std::vector<double> wIn ((size_t) nWin, 0.0), wOut ((size_t) nWin, 0.0), wInHp ((size_t) nWin, 0.0);
        Filter4 hpL (true, 300.0, kRate), hpR (true, 300.0, kRate); // the live bar is compared with the track above 300 Hz
        auto addWin = [&] (std::vector<double>& w, int firstSample)
        {
            for (int s = 0; s < buf.getNumSamples(); ++s)
            {
                const int k = (int) std::floor ((firstSample + s - startS) / win);
                if (k >= 0 && k < nWin)
                    for (int c = 0; c < 2; ++c) w[(size_t) k] += (double) buf.getSample (c, s) * buf.getSample (c, s);
            }
        };

        for (int pos = 0; pos < total; pos += kBlock)
        {
            const int n = std::min (kBlock, total - pos);
            buf.setSize (2, n, false, false, true);
            makeLoop (buf, pos);
            head.ppq = pos / kSpb;
            if (! pressed && head.ppq >= 2.0)
            {
                auto* a = proc->apvts.getParameter ("autoStart");
                a->setValueNotifyingHost (a->getValue() > 0.5f ? 0.f : 1.f);
                pressed = true;
            }
            const bool inBuild = head.ppq >= startPpq && head.ppq < dropPpq;
            if (head.ppq < startPpq)
                dryPeak = std::max (dryPeak, buf.getMagnitude (0, n));
            if (head.ppq < startPpq)
                for (int s = 0; s < n; ++s) { dryEnergy += buf.getSample (0, s) * buf.getSample (0, s); ++dryN; }
            const bool lateWindow = head.ppq >= juce::jmin (startPpq + 0.75 * sp.len, finalStart - 4.0) && (pos + n) / kSpb <= finalStart; // (the last bar is cut below 300 Hz on purpose)
            // bright energy in the half beat from the drop, sample-exact (the output is compared
            // after the plugin's latency, so the click on the 1 is always inside the window)
            auto bright = [&] (juce::int64 offset)
            {
                double e = 0.0;
                for (int c = 0; c < 2; ++c)
                    for (int s = 1; s < n; ++s)
                    {
                        const double bp = (double) (pos + s - offset) / kSpb;
                        if (bp < dropPpq - 1.0e-9 || bp >= dropPpq + 0.5) continue;
                        const double d = buf.getSample (c, s) - buf.getSample (c, s - 1);
                        e += d * d;
                    }
                return e;
            };
            hitIn += bright (0);
            addWin (wIn, pos);
            for (int s = 0; s < n; ++s)
            {
                const int k = (int) std::floor ((pos + s - startS) / win);
                const double l = hpL.run (buf.getSample (0, s)), r = hpR.run (buf.getSample (1, s));
                if (k >= 0 && k < nWin) wInHp[(size_t) k] += l * l + r * r;
            }
            // low end (under 120 Hz) of the input in the live bar (from 1/32 note after its line)
            for (int s = 0; s < n; ++s)
            {
                const double lo = lowIn.run (buf.getSample (0, s));
                const double bp = (pos + s) / kSpb;
                if (bp >= finalStart + 0.125 && bp < dropPpq) liveLowIn += lo * lo;
            }
            const auto t0 = juce::Time::getHighResolutionTicks();
            proc->processBlock (buf, midi);
            hitOut += bright (lat);
            addWin (wOut, pos - lat);
            for (int s = 0; s < n; ++s)
            {
                const double lo = lowOut.run (buf.getSample (0, s));
                const double bp = (pos + s - lat) / kSpb;
                if (bp >= finalStart + 0.125 && bp < dropPpq) liveLowOut += lo * lo;
            }
            // the repeat's step (at the block's last sample) must be the spec's step: 1/4, 1/8, 1/16, 1/32
            {
                const double at = (pos + n - 1) / kSpb - startPpq;
                const float ru = proc->repeatUnitNow.load();
                if (planRepeat && at >= specEntry (sp) && at < dropPpq - startPpq - 1.0e-9)
                {
                    const double want = specUnitAt (sp, at);
                    if (std::abs (ru - want) > 1.0e-6)
                    {
                        if (stepMismatch++ == 0) firstMismatch = "repeat at 1/" + juce::String (ru > 0.f ? 4.0 / ru : 0.0, 0) + " instead of 1/"
                                                                 + juce::String (4.0 / want, 0) + " at beat " + juce::String (at, 3);
                    }
                }
                // the repeat must stay in the mix from its first slice (beat 3) to the drop
                if (hasRepeat && (pos / kSpb) - startPpq > (planRepeat ? specEntry (sp) : 2.0) + 1.0e-9 && at < dropPpq - startPpq - 1.0e-9 && proc->repeatStage.load() == 0) ++liveRepeatBlocks;
            }
            cpuSeconds += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
            minGain = std::min (minGain, proc->limiterMinGain.load());

            const double blkEnd = (pos + n) / kSpb;
            for (int c = 0; c < 2; ++c)
                for (int s = 0; s < n; ++s)
                {
                    const float v = buf.getSample (c, s);
                    if (! std::isfinite (v)) bad = true;
                    peak = std::max (peak, std::abs (v));
                    if (inBuild)
                    {
                        buildPeak = std::max (buildPeak, std::abs (v));
                    }
                }
            if (capture != nullptr)
                for (int c = 0; c < 2; ++c)
                    capture->copyFrom (c, pos, buf, c, 0, n);

            if (firstStage < 0 && proc->repeatStage.load() > 0) firstStage = blkEnd;
            if (firstFinal < 0 && proc->lastBarOn.load()) firstFinal = head.ppq;
            if (lateWindow)
            {
                for (int s = 0; s < n; ++s) { lateEnergy += buf.getSample (0, s) * buf.getSample (0, s); ++lateN; }
                stageLate = proc->repeatStage.load();
            }
            if (dropAt < 0 && proc->dropCount.load() != drops0) dropAt = head.ppq;
            if (dropAt < 0) maxShown = std::max (maxShown, proc->buildLevel.load());
        }

        proc->setPlayHead (nullptr);
        const double blockBeats = kBlock / kSpb + 1.0e-6;

        if (bad) res.fail ("NaN/inf in output");
        if (stopAtFraction > 1.0)
        {
            double lowest = 1.0e9; int lowestAt = -1;
            for (int k = 0; k < nWin; ++k)
                if (wIn[(size_t) k] > 1.0e-6)
                {
                    const double kp = startPpq + k / 4.0;
                    const double ref = (kp >= finalStart - 1.0e-9 && kp < dropPpq) ? wInHp[(size_t) k] : wIn[(size_t) k];
                    if (ref <= 1.0e-6) continue;
                    const double db = 10.0 * std::log10 ((wOut[(size_t) k] + 1.0e-12) / ref);
                    if (db < lowest) { lowest = db; lowestAt = k; }
                }
            const double pct = 100.0 * (lowestAt / 4.0) / (dropPpq - startPpq);
            const juce::String where = pct <= 100.0 ? juce::String (pct, 0) + "% of the build" : "after the landing";
            if (lowest < -12.0)
                res.fail ("sound drops out: a 1/16 note " + juce::String (lowest, 1) + " dB below the track at " + where);
            res.notes << "quietest 1/16 " << juce::String (lowest, 1) << " dB (" << where << "); ";
        }
        if (gInputGain > 0.8f && -juce::Decibels::gainToDecibels (minGain) > 6.0f)
            res.fail ("limiter takes off " + juce::String (-juce::Decibels::gainToDecibels (minGain), 1) + " dB (max 6)");
        if (peak > SkyliftProcessor::kCeiling + 1.0e-5f)
            res.fail ("output peaked at " + juce::String (juce::Decibels::gainToDecibels (peak), 2) + " dBFS (ceiling -0.3)");

        if (stopAtFraction > 1.0)
        {
            if (pr.impact != 0)
            {
                if (dropAt < 0) res.fail ("no drop");
                else if (! (dropAt <= dropPpq + 1.0e-6 && dropPpq < dropAt + blockBeats))
                    res.fail ("drop at beat " + juce::String (dropAt, 3) + ", expected " + juce::String (dropPpq));
            }
            if (pr.impact != 0 && pr.iAmt > 0.f)
            {
                const double hitDb = 10.0 * std::log10 ((hitOut + 1.0e-12) / (hitIn + 1.0e-12));
                if (hitDb < 3.0) res.fail ("impact not clearly heard: only " + juce::String (hitDb, 1) + " dB above the track (need 3)");
                res.notes << "impact +" << juce::String (hitDb, 1) << " dB on the 1; ";
            }
            if (maxShown < 0.99f) res.fail ("display only reached " + juce::String (maxShown * 100.f, 1) + "%");
        }

        // beat repeat: the first loop starts one slice into the build (it has to hear the phrase first)
        if (pr.rep != 0 && pr.rAmt > 0.f)
        {
            const double expect = startPpq + (planRepeat ? specEntry (sp) : 2.0); // it plays the build's start, then repeats it
            if (firstStage < 0) res.fail ("repeat never started");
            else if (firstStage > expect + 2.0 * blockBeats)
                res.fail ("repeat started late at beat " + juce::String (firstStage, 2) + " (expected " + juce::String (expect, 2) + ")");
        }

        // the repeat stays in the mix to the drop; the last bar has nothing under 120 Hz (24 dB under
        // the dry track at least); the last quarter stays audible
        if (stopAtFraction > 1.0)
        {
            if (hasRepeat && stageLate <= 0) res.fail ("repeat stopped before the drop");
            if (firstFinal < 0) res.fail ("no low cut in the last bar");
            else if (! (firstFinal <= finalStart + 1.0e-6 && finalStart < firstFinal + blockBeats))
                res.fail ("last-bar low cut at beat " + juce::String (firstFinal, 3) + ", expected " + juce::String (finalStart));
            if (liveRepeatBlocks > 0) res.fail ("beat repeat left the mix in " + juce::String (liveRepeatBlocks) + " blocks before the drop");
            const double lowDb = 10.0 * std::log10 ((liveLowOut + 1.0e-12) / (liveLowIn + 1.0e-12));
            if (lowDb > -24.0) res.fail ("last bar low end only " + juce::String (lowDb, 1) + " dB under the track (need 24)");
            if (hasRepeat)
            {
                const double rel = 10.0 * std::log10 ((lateEnergy / juce::jmax (1L, lateN) + 1.0e-12) / (dryEnergy / juce::jmax (1L, dryN) + 1.0e-12));
                if (rel < -12.0) res.fail ("the bar before the last bar is " + juce::String (rel, 1) + " dB below the dry track");
                res.notes << "late level " << juce::String (rel, 1) << " dB vs dry; ";
            }
            res.notes << "low cut from bar " << juce::String (firstFinal / 4.0 + 1.0, 2) << ", lows " << juce::String (lowDb, 0) << " dB; ";
        }
        if (stepMismatch > 0) res.fail ("repeat not on the step plan in " + juce::String (stepMismatch) + " blocks (" + firstMismatch + ")");

        res.notes << "dry peak " << juce::String (dryPeak, 2) << ", build peak " << juce::String (buildPeak, 2)
                  << " (" << juce::String (juce::Decibels::gainToDecibels (buildPeak / juce::jmax (1.0e-6f, dryPeak)), 1) << " dB)"
                  << ", limiter max " << juce::String (-juce::Decibels::gainToDecibels (minGain), 1) << " dB"
                  << ", CPU " << juce::String (100.0 * cpuSeconds / (total / kRate), 2) << "%";
        if (firstStage >= 0) res.notes << ", repeat from beat " << juce::String (firstStage - startPpq, 2);
        if (dropAt >= 0) res.notes << ", drop at bar " << juce::String (dropAt / 4.0 + 1.0, 2);
        return res;
    }

    // Idle on a loud master: with nothing pressed, the output must be the input, bit for bit,
    // delayed only by the latency the plugin reports to the host. Also measures idle CPU.
    // Then it runs a build and checks that once the drop has rung out, it is bit-exact again.
    // Timing: where does the impact land? LIFT is pressed at different moments (on bar 1, a hair
    // after a bar line, late in the first beat, after the first beat, mid-bar, while the transport is
    // stopped) and through a loop jump, for every length 1-16 bars and for both endings (beat-repeat
    // final phrase, and no repeat). The rule: the build covers its bars and the impact lands on the 1
    // of the next bar (a 2-bar build started on bar 1 lands on bar 3). It is measured two ways:
    // the plugin's own report of the impact sample, and the audio itself (the same run with the
    // impact turned down to 0: the first output sample that differs is where the impact starts).
    struct TimingRun { juce::int64 dropSample = -1; std::vector<float> out; int lat = 0; };

    TimingRun runTiming (int preset, int barsIdx, double pressPpq, int stopSamples, double loopAtPpq,
                         bool impactOn, int total)
    {
        TimingRun tr;
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        setChoice (proc, "preset", (float) (preset + 1));
        proc.handleUpdateNowIfNeeded();
        proc.prepareToPlay (kRate, kBlock);
        setChoice (proc, "autoBars", (float) barsIdx);
        if (! impactOn) proc.apvts.getParameter ("impact")->setValueNotifyingHost (0.f);
        tr.lat = proc.getLatencySamples();

        tr.out.assign ((size_t) total, 0.f);
        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        // one empty block first, as in a DAW where the plugin is already running before you press LIFT
        head.playing = stopSamples == 0;
        head.ppq = 0.0;
        buf.setSize (2, 0, false, false, true);
        proc.processBlock (buf, midi);
        bool pressed = false;
        double offset = 0.0; // host ppq = (sample - stopSamples) / kSpb + offset (the loop moves it back)
        for (int pos = 0; pos < total; pos += kBlock)
        {
            const int n = std::min (kBlock, total - pos);
            buf.setSize (2, n, false, false, true);
            makeLoop (buf, pos);
            head.playing = pos >= stopSamples;
            if (! head.playing)
                head.ppq = 0.0;
            else
            {
                const double straight = (pos - stopSamples) / kSpb;
                if (loopAtPpq > 0.0 && offset == 0.0 && straight >= loopAtPpq)
                    offset = -8.0; // the host loops back exactly 2 bars
                head.ppq = straight + offset;
            }
            const bool pressNow = stopSamples > 0 ? pos == 0 : (! head.playing ? false : head.ppq >= pressPpq);
            if (! pressed && pressNow)
            {
                auto* a = proc.apvts.getParameter ("autoStart");
                a->setValueNotifyingHost (1.f);
                pressed = true;
            }
            proc.processBlock (buf, midi);
            for (int s = 0; s < n; ++s)
                tr.out[(size_t) (pos + s)] = buf.getSample (0, s);
        }
        proc.setPlayHead (nullptr);
        tr.dropSample = proc.dropSample.load();
        return tr;
    }

    Result checkTiming()
    {
        Result res;
        int repPreset = 0, plainPreset = -1;
        for (int i = 0; i < kNumPresets; ++i)
            if (juce::String (kPresets[i].name) == "Impact Only") plainPreset = i;
        if (plainPreset < 0) { res.fail ("no Impact Only preset"); return res; }

        struct Case { const char* name; double press; int stopBeats; double loopAt; };
        const Case cases[] = {
            { "on bar 1",              0.0, 0, 0.0 },   // pressed right on the first bar line
            { "a hair after bar 2",    4.0, 0, 0.0 },   // first block after the line (0.005 beats late)
            { "late in the 1st beat",  4.9, 0, 0.0 },   // still counts from bar 2
            { "after the 1st beat",    5.3, 0, 0.0 },   // too late: waits for bar 3
            { "mid-bar",               2.0, 0, 0.0 },   // waits for bar 2
            { "while stopped",         0.0, 2, 0.0 },   // armed while stopped, then play from bar 1
            { "through a loop",        2.0, 0, 12.0 },  // a 2-bar loop jump back during the build
        };
        static const int kBarsN[5] = { 1, 2, 4, 8, 16 };
        int passed = 0, total = 0;
        int worstSamples = 0;

        for (int which = 0; which < 2; ++which)
        {
            const int preset = which == 0 ? repPreset : plainPreset;
            for (int bi = 0; bi < 5; ++bi)
                for (const auto& cs : cases)
                {
                    const int bars = kBarsN[bi];
                    if (cs.loopAt > 0.0 && bars < 4) continue; // the loop needs a build that is still running at beat 12
                    ++total;
                    const int stopSamples = (int) std::ceil (cs.stopBeats * kSpb / kBlock) * kBlock; // play starts on a block

                    // where LIFT was actually pressed (the first block at or after the press point)
                    double start;
                    if (stopSamples > 0) start = 0.0;
                    else
                    {
                        const int pressBlock = (int) std::ceil (cs.press * kSpb / kBlock - 1.0e-9) * kBlock;
                        const double pressAt = pressBlock / kSpb;
                        const double lineBefore = std::floor (pressAt / 4.0 + 1.0e-9) * 4.0;
                        start = pressAt - lineBefore <= 1.0 + 1.0e-9 ? lineBefore : lineBefore + 4.0;
                    }
                    const double land = start + bars * 4.0; // host beat where the impact must hit
                    const juce::int64 expect = (juce::int64) std::lround (land * kSpb) + stopSamples;
                    const int totalSamples = (int) expect + (int) kRate;

                    const auto on  = runTiming (preset, bi, cs.press, stopSamples, cs.loopAt, true,  totalSamples);
                    const auto off = runTiming (preset, bi, cs.press, stopSamples, cs.loopAt, false, totalSamples);

                    // audio: first sample where the impact changes the output
                    juce::int64 firstDiff = -1;
                    for (size_t i = 0; i < on.out.size(); ++i)
                        if (std::abs (on.out[i] - off.out[i]) > 1.0e-6f) { firstDiff = (juce::int64) i; break; }
                    double hitEnergy = 0.0;
                    for (juce::int64 i = expect + on.lat; i < expect + on.lat + 480 && i < (juce::int64) on.out.size(); ++i)
                    {
                        const double dlt = on.out[(size_t) i] - off.out[(size_t) i];
                        hitEnergy += dlt * dlt;
                    }

                    const bool reportOk = std::llabs (on.dropSample - expect) <= 1;
                    const bool audioOk = firstDiff >= expect - 1 && firstDiff <= expect + on.lat + 1 && hitEnergy > 1.0e-3;
                    if (reportOk && audioOk) ++passed;
                    else
                        res.fail (juce::String (which == 0 ? "beat repeat" : "no repeat") + ", " + juce::String (bars) + " bars, "
                                  + cs.name + ": impact at sample " + juce::String (on.dropSample) + " (audio "
                                  + juce::String (firstDiff) + "), expected " + juce::String (expect) + " = beat "
                                  + juce::String (land, 2) + " (bar " + juce::String ((int) (land / 4.0) + 1) + ")");
                    if (on.dropSample >= 0)
                        worstSamples = std::max (worstSamples, (int) std::llabs (on.dropSample - expect));
                }
        }
        res.notes << passed << "/" << total << " land on the 1 after the build (worst " << worstSamples << " samples off)"
                  << "; e.g. a 2-bar build pressed on bar 1 lands on bar 3";
        return res;
    }

    // Song key: the test loop in all 12 keys, through every impact type. After the drop the input goes
    // silent so only the impact sounds; the plugin must find the root, and the boom's measured pitch
    // must sit on that note (within 15 cents).
    Result checkKeys()
    {
        Result res;
        static const char* names[12] = { "C", "C#/Db", "D", "D#/Eb", "E", "F", "F#/Gb", "G", "G#/Ab", "A", "A#/Bb", "B" };
        static const char* impNames[6] = { "", "Sub boom", "Boom + crash", "Crash", "Punch", "Deep drop" };
        static const double impF1[6]   = { 0, 45.0, 45.0, 55.0, 50.0, 30.0 };  // usual end pitch of each boom
        static const double impRate[6] = { 1, 10.0, 10.0, 12.0, 28.0, 4.0 };   // how fast each sweep settles
        const double dropPpq = 4.0 + 16.0;                                      // 4-bar build from beat 4
        const int dropSample = (int) std::lround (dropPpq * kSpb);
        const double winLen = 0.4;
        int passed = 0, cases = 0;

        for (int imp = 1; imp <= 5; ++imp)
        {
            double worst = 0.0;
            const double t0 = std::max (0.3, 6.0 / impRate[imp]);          // after the sweep has settled
            const int a = dropSample + (int) (t0 * kRate), len = (int) (winLen * kRate);
            const int total = a + len + kBlock;

            for (int key = 0; key < 12; ++key)
            {
                ++cases;
                gLoopShift = (double) (((key - 9 + 6) % 12 + 12) % 12 - 6); // the loop is in A; move it to this key
                SkyliftProcessor proc;
                TestHead head;
                proc.setPlayHead (&head);
                proc.setPlayConfigDetails (2, 2, kRate, kBlock);
                proc.prepareToPlay (kRate, kBlock);
                proc.apvts.getParameter ("space")->setValueNotifyingHost (0.f); // no build reverb tail over the measurement
                setChoice (proc, "autoBars", 2.f); // a 4-bar build, as dropPpq above expects
                auto* it = proc.apvts.getParameter ("iType");
                it->setValueNotifyingHost (it->convertTo0to1 ((float) imp));

                std::vector<float> outMono ((size_t) total, 0.f);
                juce::AudioBuffer<float> buf (2, kBlock);
                juce::MidiBuffer midi;
                bool pressed = false;
                for (int pos = 0; pos < total; pos += kBlock)
                {
                    const int n = std::min (kBlock, total - pos);
                    buf.setSize (2, n, false, false, true);
                    makeLoop (buf, pos);
                    for (int s = 0; s < n; ++s)
                        if (pos + s >= dropSample) // the song goes silent at the drop: only the impact sounds
                            for (int c = 0; c < 2; ++c) buf.setSample (c, s, 0.f);
                    head.ppq = pos / kSpb;
                    if (! pressed && head.ppq >= 2.0)
                    {
                        auto* p = proc.apvts.getParameter ("autoStart");
                        p->setValueNotifyingHost (1.f);
                        pressed = true;
                    }
                    proc.processBlock (buf, midi);
                    for (int s = 0; s < n; ++s)
                        outMono[(size_t) (pos + s)] = 0.5f * (buf.getSample (0, s) + buf.getSample (1, s));
                }
                proc.setPlayHead (nullptr);

                // where the boom should end: the song's root, nearest from 0.8x to 1.6x its usual pitch
                const double m1 = 69.0 + 12.0 * std::log2 (impF1[imp] / 440.0);
                const double m = std::ceil ((m1 + 12.0 * std::log2 (0.8) - key) / 12.0) * 12.0 + key;
                const double fe = 440.0 * std::pow (2.0, (m - 69.0) / 12.0);

                // measured pitch: Hann-windowed scan from -60 to +60 cents around that note, 1-cent steps
                double bestP = -1.0, bestC = 0.0;
                for (int cents = -60; cents <= 60; ++cents)
                {
                    const double f = fe * std::pow (2.0, cents / 1200.0);
                    double re = 0.0, im = 0.0;
                    for (int i = 0; i < len; ++i)
                    {
                        const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / (len - 1));
                        const double ph = juce::MathConstants<double>::twoPi * f * i / kRate;
                        const double v = w * outMono[(size_t) (a + i)];
                        re += v * std::cos (ph);
                        im -= v * std::sin (ph);
                    }
                    const double pw = re * re + im * im;
                    if (pw > bestP) { bestP = pw; bestC = cents; }
                }

                const int got = proc.songRoot.load();
                const bool ok = got == key && std::abs (bestC) <= 15.0;
                worst = std::max (worst, std::abs (bestC));
                if (ok) ++passed;
                else res.fail (juce::String (impNames[imp]) + " in " + names[key] + ": heard "
                               + (got >= 0 ? names[got] : "unsure") + ", boom " + juce::String (fe, 1) + " Hz "
                               + (bestC >= 0 ? "+" : "") + juce::String ((int) bestC) + " cents");
            }
            res.notes << impNames[imp] << " worst " << juce::String ((int) worst) << " cents; ";
        }
        gLoopShift = 0.0;
        res.notes << passed << "/" << cases << " in tune (all 12 keys x 5 impact types)";
        return res;
    }

    Result checkTransparency()
    {
        Result res;
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        proc.prepareToPlay (kRate, kBlock);
        const int lat = proc.getLatencySamples();

        gInputGain = 0.9f;
        const int total = (int) (24.0 * 4.0 * kSpb); // 24 bars: 8 idle, the default build, then the rest after
        juce::AudioBuffer<float> in (2, total), out (2, total);
        makeLoop (in, 0);
        gInputGain = 0.5f;
        out.makeCopyOf (in);

        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        double idleCpu = 0.0;
        int idleSamples = 0;
        for (int pos = 0; pos < total; pos += kBlock)
        {
            const int n = std::min (kBlock, total - pos);
            buf.setSize (2, n, false, false, true);
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, out, c, pos, n);
            head.ppq = pos / kSpb;
            if (pos <= (int) (30.0 * kSpb) && pos + n > (int) (30.0 * kSpb)) // press in bar 8, builds bars 9-16
            {
                auto* a = proc.apvts.getParameter ("autoStart");
                a->setValueNotifyingHost (1.f);
            }
            const auto t0 = juce::Time::getHighResolutionTicks();
            proc.processBlock (buf, midi);
            if (head.ppq < 28.0)
            {
                idleCpu += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
                idleSamples += n;
            }
            for (int c = 0; c < 2; ++c) out.copyFrom (c, pos, buf, c, 0, n);
        }
        proc.setPlayHead (nullptr);

        auto maxDiff = [&] (int from, int to)
        {
            float m = 0.f;
            for (int c = 0; c < 2; ++c)
                for (int s = juce::jmax (lat, from); s < to; ++s)
                    m = std::max (m, std::abs (out.getSample (c, s) - in.getSample (c, s - lat)));
            return m;
        };
        const float before = maxDiff (0, (int) (32.0 * kSpb));                    // bars 1-8, idle
        const float after  = maxDiff ((int) (80.0 * kSpb), total);                // bars 21-24, after the drop rang out
        if (before != 0.f) res.fail ("idle output differs from input by " + juce::String (before, 8));
        if (after != 0.f)  res.fail ("output after the drop differs from input by " + juce::String (after, 8));
        res.notes << "latency " << lat << " samples (" << juce::String (1000.0 * lat / kRate, 2) << " ms)"
                  << ", idle diff " << juce::String (before, 8) << ", after-drop diff " << juce::String (after, 8)
                  << ", idle CPU " << juce::String (100.0 * idleCpu / juce::jmax (1.0, idleSamples / kRate), 3) << "%";
        return res;
    }

    void writeWav (const juce::File& f, const juce::AudioBuffer<float>& b)
    {
        f.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), kRate,
                                                                         (unsigned int) b.getNumChannels(), 16, {}, 0));
        if (w != nullptr)
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
}

namespace
{
    // ======================= extended verification =======================
    // One general scenario runner simulates a DAW: any sample rate, fixed or random block sizes,
    // tempo (and a tempo change mid-build), time signature, and host events during the build
    // (pressing LIFT again, a preset change, host bypass, the transport stopping, the timeline
    // jumping back or forward). It records every input and output sample with its host beat
    // position, then checks:
    //   - the build lands exactly on the sample of the 1 after the build (or, after LIFT pressed
    //     again / stop / jump past the end, never lands); the impact (when the preset has one) is there
    //   - every repeat slice starts on the host grid (the first sample at or after a straight 1/32 line),
    //     inside the build, and the roll starts on the build's first sample
    //   - no 1/16 note of the build (and the bar after) is more than 12 dB below the dry track
    //   - never above -0.3 dBFS, at most 6 dB of limiting, no NaN / inf
    //   - output identical to the input (delayed by the reported latency) while idle before the
    //     build and again once everything has rung out; and while host-bypassed
    juce::uint64 gDigest = 1469598103934665603ull;   // hash of every output sample of every run
    void digestBuf (const juce::AudioBuffer<float>& b, int n)
    {
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            const float* d = b.getReadPointer (c);
            for (int s = 0; s < n; ++s)
            {
                juce::uint32 u;
                std::memcpy (&u, d + s, 4);
                gDigest = (gDigest ^ u) * 1099511628211ull;
            }
        }
    }

    struct Sc
    {
        juce::String name;
        double sr = 48000.0, bpm = 128.0, bpm2 = 0.0, tempoFrac = 0.5;
        int num = 4, den = 4, preset = 0, barsIdx = 2, block = 512, loopKind = 0;
        float gain = 0.5f;
        double pressPpq = 2.0;
        bool splitAtPress = false;      // a block starts exactly on the press beat (automation on the line)
        double press2Frac = -1.0;       // press LIFT again at this fraction of the build
        double presetFrac = -1.0; int presetTo = 0;
        double bypassFrac = -1.0;       // host bypass for one beat from this fraction
        double stopFrac = -1.0;         // transport stops here
        double jumpFrac = -1.0, jumpBy = 0.0;
        bool render = false;            // stop 2 bars after the landing and keep the audio
        juce::uint32 seed = 1;
    };

    struct ScOut
    {
        bool ok = true;
        juce::String why;
        double maxLimitDb = 0.0, quietest = 1.0e9;
        int slices = 0;
        juce::AudioBuffer<float> audio;  // for renders
        void fail (const juce::String& s) { if (ok) why = s; else if (why.length() < 300) why << "; " << s; ok = false; }
    };

    ScOut runScenario (const Sc& sc)
    {
        ScOut res;
        setRate (sc.sr, sc.bpm);
        gLoopKind = sc.loopKind;
        gInputGain = sc.gain;

        SkyliftProcessor proc;
        TestHead head;
        head.bpm = sc.bpm; head.num = sc.num; head.den = sc.den;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, sc.sr, 2048);
        setChoice (proc, "preset", (float) (sc.preset + 1));
        proc.handleUpdateNowIfNeeded();
        proc.prepareToPlay (sc.sr, 2048);
        setChoice (proc, "autoBars", (float) sc.barsIdx);
        const int lat = proc.getLatencySamples();
        const double barBeats = sc.num * 4.0 / sc.den;
        const double len = kBarsFor[sc.barsIdx] * barBeats;
        juce::Random rnd ((juce::int64) sc.seed);

        juce::AudioBuffer<float> buf (2, 2048);
        juce::MidiBuffer midi;
        buf.setSize (2, 0, false, false, true);
        proc.processBlock (buf, midi); // the plugin is already running before LIFT is pressed

        std::vector<float> inL, inR, outL, outR;
        std::vector<double> ppqS;   // host beat of each sample (NaN while stopped)
        double ppq = 0.0, bpm = sc.bpm;
        juce::int64 pos = 0, pressSample = -1, expectSample = -1, doneAt = -1, eventSample = -1;
        bool pressed = false, playing = true, tempoDone = false, press2Done = false, presetDone = false,
             jumpDone = false, stopDone = false, expectLand = true, retro = false;
        double start = -1.0, land = -1.0, eventPpq = -1.0;
        int hitsSeen = 0;
        double limitAtBeat = 0.0;
        std::vector<juce::int64> hits;
        std::vector<std::pair<juce::int64, juce::int64>> bypassRanges;
        int landPreset = sc.preset;
        const juce::int64 cap = (juce::int64) (sc.sr * 400.0);

        while (pos < cap)
        {
            // ---- host events at this block start ----
            if (! pressed && playing && ppq >= sc.pressPpq - 1.0e-9)
            {
                auto* a = proc.apvts.getParameter ("autoStart");
                a->setValueNotifyingHost (a->getValue() > 0.5f ? 0.f : 1.f);
                pressed = true;
                pressSample = pos;
                const double lineBefore = std::floor (ppq / barBeats + 1.0e-9) * barBeats;
                retro = ppq - lineBefore > 1.0e-9 && ppq - lineBefore <= 0.25 * barBeats + 1.0e-9;
                start = ppq - lineBefore <= 0.25 * barBeats + 1.0e-9 ? lineBefore : lineBefore + barBeats;
                land = start + len;
            }
            if (pressed)
            {
                auto at = [&] (double frac) { return frac >= 0.0 && ppq >= start + frac * len - 1.0e-9; };
                if (sc.bpm2 > 0.0 && ! tempoDone && at (sc.tempoFrac)) { bpm = sc.bpm2; tempoDone = true; }
                if (! press2Done && at (sc.press2Frac))
                {
                    auto* a = proc.apvts.getParameter ("autoStart");
                    a->setValueNotifyingHost (a->getValue() > 0.5f ? 0.f : 1.f);
                    press2Done = true; expectLand = false; eventPpq = ppq; eventSample = pos;
                }
                if (! presetDone && at (sc.presetFrac))
                {
                    setChoice (proc, "preset", (float) (sc.presetTo + 1));
                    proc.handleUpdateNowIfNeeded();
                    presetDone = true; landPreset = sc.presetTo;
                }
                if (! stopDone && playing && at (sc.stopFrac))
                {
                    playing = false; stopDone = true; expectLand = false; eventPpq = ppq; eventSample = pos;
                }
                if (! jumpDone && at (sc.jumpFrac))
                {
                    ppq += sc.jumpBy;
                    jumpDone = true;
                    if (sc.jumpBy < 0.0) land += sc.jumpBy;              // a loop: the build moves with it
                    else if (ppq > land) { expectLand = false; eventPpq = ppq; eventSample = pos; } // past the end
                }
            }
            const bool bypass = pressed && sc.bypassFrac >= 0.0 && ppq >= start + sc.bypassFrac * len - 1.0e-9
                                && ppq < start + sc.bypassFrac * len + 1.0 - 1.0e-9;

            // ---- block size ----
            int n = sc.block > 0 ? sc.block : 1 + rnd.nextInt (2048);
            if (sc.splitAtPress && ! pressed)
            {
                const juce::int64 pressAt = (juce::int64) std::llround (sc.pressPpq * 60.0 / bpm * sc.sr);
                if (pos < pressAt) n = (int) std::min<juce::int64> (n, pressAt - pos);
            }
            const double pps = playing ? bpm / 60.0 / sc.sr : 0.0;

            // where the build must land (same rule the host-locked plugin follows)
            if (expectLand && expectSample < 0 && pressed && playing && ! bypass
                && ppq + (n - 1) * pps >= land - 0.5 * pps)
            {
                const double sx = std::ceil ((land - 0.5 * pps - ppq) / pps - 1.0e-9);
                expectSample = pos + (juce::int64) std::max (0.0, sx);
            }
            if (bypass && expectLand && pressed && ppq + n * pps >= land) expectLand = false; // landing skipped

            // ---- render the block ----
            buf.setSize (2, n, false, false, true);
            makeLoop (buf, (int) pos);
            for (int s = 0; s < n; ++s)
            {
                inL.push_back (buf.getSample (0, s));
                inR.push_back (buf.getSample (1, s));
                ppqS.push_back (playing ? ppq + s * pps : std::numeric_limits<double>::quiet_NaN());
            }
            head.ppq = ppq; head.bpm = bpm; head.playing = playing;
            if (bypass) { proc.processBlockBypassed (buf, midi); bypassRanges.push_back ({ pos, pos + n }); }
            else          proc.processBlock (buf, midi);
            digestBuf (buf, n);
            {
                const double ld = -juce::Decibels::gainToDecibels (proc.limiterMinGain.load());
                if (ld > res.maxLimitDb) { res.maxLimitDb = ld; limitAtBeat = ppq - land; }
            }
            for (int s = 0; s < n; ++s)
            {
                outL.push_back (buf.getSample (0, s));
                outR.push_back (buf.getSample (1, s));
            }
            const int h = proc.sliceCount.load();
            for (; hitsSeen < h; ++hitsSeen) hits.push_back (proc.sliceLog[hitsSeen % 256]);

            pos += n;
            ppq += n * pps;

            // finish: after the landing / the event, plus time for every tail to ring out
            if (doneAt < 0 && pressed && (! expectLand ? eventSample >= 0 || stopDone : ppq >= land))
                doneAt = pos;
            if (doneAt >= 0 && pos >= doneAt + (juce::int64) (sc.sr * (sc.render ? 0.0 : 7.5))
                && (! sc.render || ppq >= land + 2.0 * barBeats))
                break;
        }
        proc.setPlayHead (nullptr);
        const juce::int64 total = (juce::int64) outL.size();

        // ---- landing and impact ----
        const juce::int64 landed = proc.landSample.load(), dropped = proc.dropSample.load();
        const auto& lp = kPresets[landPreset];
        if (expectLand)
        {
            if (expectSample < 0) res.fail ("the build never reached its landing");
            else if (std::llabs (landed - expectSample) > 1)
                res.fail ("landed at sample " + juce::String (landed) + ", expected " + juce::String (expectSample)
                          + " (beat " + juce::String (land, 3) + ")");
            if (lp.impact != 0 && lp.iAmt > 0.f && std::llabs (dropped - expectSample) > 1)
                res.fail ("impact at sample " + juce::String (dropped) + ", expected " + juce::String (expectSample));
        }
        else if (landed >= 0)
            res.fail ("landed although the build was switched off / stopped / jumped past (sample " + juce::String (landed) + ")");

        // ---- level, NaN, limiter ----
        float peak = 0.f;
        bool bad = false;
        for (juce::int64 i = 0; i < total; ++i)
        {
            const float a = outL[(size_t) i], b = outR[(size_t) i];
            if (! std::isfinite (a) || ! std::isfinite (b)) bad = true;
            peak = std::max (peak, std::max (std::abs (a), std::abs (b)));
        }
        if (bad) res.fail ("NaN/inf in the output");
        if (peak > SkyliftProcessor::kCeiling + 1.0e-5f)
            res.fail ("peaked at " + juce::String (juce::Decibels::gainToDecibels (peak), 2) + " dBFS");
        if (res.maxLimitDb > 6.0)
            res.fail ("limiter took off " + juce::String (res.maxLimitDb, 1) + " dB at beat " + juce::String (limitAtBeat, 2) + " from the landing");

        // ---- identical to the input while idle (before the press, and at the very end) ----
        auto diffMax = [&] (juce::int64 a, juce::int64 b)
        {
            float m = 0.f;
            for (juce::int64 i = std::max<juce::int64> (a, lat); i < b && i < total; ++i)
                m = std::max (m, std::max (std::abs (outL[(size_t) i] - inL[(size_t) (i - lat)]),
                                           std::abs (outR[(size_t) i] - inR[(size_t) (i - lat)])));
            return m;
        };
        if (pressSample > 0 && diffMax (0, pressSample) != 0.f)
            res.fail ("not identical to the input while idle before LIFT");
        if (! sc.render && diffMax (total - (juce::int64) (0.5 * sc.sr), total) != 0.f)
            res.fail ("not identical to the input after everything rang out");
        // while host-bypassed: the dry track, delayed by the same latency (seamless switching)
        for (const auto& r : bypassRanges)
            if (diffMax (r.first, r.second) != 0.f) { res.fail ("host bypass is not the dry track in time"); break; }

        // ---- beat repeat: every slice starts on the grid, inside the build, the first one base slice in ----
        const auto& pr0 = kPresets[sc.preset];
        const double entryB = specEntry (specPlan (pr0.rep, len, barBeats));
        const bool hasRep = pr0.rep != 0 && pr0.rAmt > 0.f;
        res.slices = (int) hits.size();
        bool firstChecked = false;
        for (juce::int64 hs : hits)
        {
            if (hs < 0 || hs >= total) { res.fail ("repeat slice outside the run"); break; }
            const double hp = ppqS[(size_t) hs];
            if (std::isnan (hp)) { res.fail ("repeat slice while the transport was stopped"); break; }
            const double ppsH = (hs + 1 < total && ! std::isnan (ppqS[(size_t) hs + 1])) ? ppqS[(size_t) hs + 1] - hp
                                                                                          : bpm / 60.0 / sc.sr;
            auto onGrid = [&] (double u)
            {
                const double d = hp - std::floor (hp / u + 1.0e-6) * u;
                return d >= -1.0e-7 && d <= std::abs (ppsH) * 1.0001 + 1.0e-9;
            };
            if (! onGrid (0.125))
            { res.fail ("repeat slice off the grid at beat " + juce::String (hp, 5)); break; }
            const double endPpq = expectLand ? land : (eventPpq >= 0.0 ? eventPpq : land);
            if (hp < start - 1.0e-6 || (hp > endPpq + 1.0e-6 && ! jumpDone))
            { res.fail ("repeat slice outside the build at beat " + juce::String (hp, 4)); break; }
            if (! firstChecked)
            {
                firstChecked = true;
                if (! retro && hasRep && sc.bypassFrac < 0.0 && ! (hp >= start + entryB - 1.0e-9 && hp - (start + entryB) <= std::abs (ppsH) * 1.0001))
                    res.fail ("repeat did not start " + juce::String (entryB, 0) + " beat(s) into the build (first slice at beat " + juce::String (hp - start, 4) + ")");
            }
        }
        if (hasRep && expectLand && hits.empty() && ! jumpDone)
            res.fail ("repeat never played");

        // ---- the repeat pattern is exactly the spec: half notes, quarter notes, eighth notes, then
        // the last long slice, from beat 3 to the drop, nothing else ----
        const SpecPlan sp = specPlan (pr0.rep, len, barBeats);
        const bool cleanRun = expectLand && ! retro && ! jumpDone && sc.presetFrac < 0.0 && sc.bypassFrac < 0.0;
        if (cleanRun && hasRep && ! hits.empty())
        {
            const auto lines = specSliceLines (sp);
            size_t hi = 0; int matched = 0;
            juce::String firstBad;
            for (double l : lines)
            {
                const double want = start + l;
                while (hi < hits.size() && ppqS[(size_t) hits[hi]] < want - 1.0e-7) { if (firstBad.isEmpty()) firstBad = "extra slice at beat " + juce::String (ppqS[(size_t) hits[hi]] - start, 4); ++hi; }
                if (hi < hits.size())
                {
                    const double hp = ppqS[(size_t) hits[hi]];
                    if (hp <= want + bpm / 60.0 / sc.sr * 1.0001 + 1.0e-9) { ++matched; ++hi; continue; }
                }
                if (firstBad.isEmpty()) firstBad = "missing slice at beat " + juce::String (l, 4);
            }
            if (matched != (int) lines.size() || hits.size() != lines.size())
                res.fail ("repeat pattern is not 1/2-1/4-1/8-then the first bar on the steps: " + juce::String (matched) + "/" + juce::String ((int) lines.size())
                          + " slices where expected, " + juce::String ((int) hits.size()) + " played (" + firstBad + ")");
        }

        // ---- dropouts: every 1/16 note from the start of the build to a bar after the landing ----
        {
            const double endPpq = (expectLand ? land : (eventPpq >= 0.0 ? eventPpq : land)) + barBeats;
            const int nWin = std::max (1, (int) std::ceil ((endPpq - start) * 4.0));
            std::vector<double> wIn ((size_t) nWin, 0.0), wOut ((size_t) nWin, 0.0);
            std::vector<int> wN ((size_t) nWin, 0); // playing samples in each 1/16 (a stop can leave a sliver)
            Filter4 hpL (true, 300.0, sc.sr), hpR (true, 300.0, sc.sr);
            const bool liveRef = expectLand && ! jumpDone; // every Lift build cuts its last bar, whatever the preset
            for (juce::int64 i = 0; i < total; ++i)
            {
                const double pi = ppqS[(size_t) i];
                const double hl = hpL.run (inL[(size_t) i]), hr = hpR.run (inR[(size_t) i]);
                if (! std::isnan (pi))
                {
                    const int k = (int) std::floor ((pi - start) * 4.0);
                    // the live bar is compared with the track above 300 Hz (its lows are meant to go)
                    const bool inLive = liveRef && pi >= start + sp.cut - 1.0e-9 && pi < land;
                    if (k >= 0 && k < nWin) wIn[(size_t) k] += inLive ? hl * hl + hr * hr
                                                                       : inL[(size_t) i] * inL[(size_t) i] + inR[(size_t) i] * inR[(size_t) i];
                    if (k >= 0 && k < nWin) ++wN[(size_t) k];
                }
                if (i >= lat)
                {
                    const double po = ppqS[(size_t) (i - lat)];
                    if (! std::isnan (po))
                    {
                        const int k = (int) std::floor ((po - start) * 4.0);
                        if (k >= 0 && k < nWin) wOut[(size_t) k] += outL[(size_t) i] * outL[(size_t) i] + outR[(size_t) i] * outR[(size_t) i];
                    }
                }
            }
            int qk = 0;
            const int minN = (int) (0.25 * 60.0 / bpm * sc.sr / 4.0); // a quarter of a 1/16 note
            for (int k = 0; k < nWin; ++k)
                if (wIn[(size_t) k] > 1.0e-6 && wN[(size_t) k] >= minN)
                {
                    const double r = 10.0 * std::log10 ((wOut[(size_t) k] + 1.0e-12) / wIn[(size_t) k]);
                    if (r < res.quietest) { res.quietest = r; qk = k; }
                }
            if (! jumpDone && res.quietest < -12.0)
                res.fail ("sound dropped out: a 1/16 note " + juce::String (res.quietest, 1) + " dB below the track (16th " + juce::String (qk + 1) + " of " + juce::String (nWin) + ")");
        }

        if (sc.render)
        {
            res.audio.setSize (2, (int) total);
            for (juce::int64 i = 0; i < total; ++i)
            {
                res.audio.setSample (0, (int) i, outL[(size_t) i]);
                res.audio.setSample (1, (int) i, outR[(size_t) i]);
            }
        }
        setRate (48000.0, 128.0);
        gLoopKind = 0;
        gInputGain = 0.5f;
        return res;
    }

    struct MatrixStats
    {
        int runs = 0, passed = 0;
        double worstLimit = 0.0, quietest = 1.0e9;
        long slices = 0;
        juce::StringArray failures;
        void add (const Sc& sc, const ScOut& o)
        {
            ++runs;
            worstLimit = std::max (worstLimit, o.maxLimitDb);
            quietest = std::min (quietest, o.quietest);
            slices += o.slices;
            if (o.ok) ++passed;
            else if (failures.size() < 120) failures.add (sc.name + ": " + o.why);
        }
        juce::String line (const juce::String& title) const
        {
            juce::String s = title.paddedRight (' ', 34) + (passed == runs ? "OK    " : "FAIL  ")
                             + juce::String (passed) + "/" + juce::String (runs) + " pass; "
                             + juce::String (slices) + " repeat slices all on the grid" + (passed == runs ? "" : " (see failures)")
                             + "; quietest 1/16 " + juce::String (quietest, 1) + " dB; most limiting "
                             + juce::String (worstLimit, 1) + " dB";
            for (auto& f : failures) s << "\n      - " << f;
            return s;
        }
    };

    juce::String condName (const Sc& sc)
    {
        return juce::String (kPresets[sc.preset].name) + ", " + juce::String (kBarsFor[sc.barsIdx]) + " bars, "
               + juce::String (sc.sr / 1000.0, 1) + " kHz, block " + (sc.block > 0 ? juce::String (sc.block) : juce::String ("random"))
               + ", " + juce::String (sc.bpm, 0) + (sc.bpm2 > 0.0 ? "->" + juce::String (sc.bpm2, 0) : juce::String()) + " BPM, "
               + juce::String (sc.num) + "/" + juce::String (sc.den) + ", "
               + (sc.loopKind == 0 ? "club loop" : sc.loopKind == 1 ? "breakdown" : "song") + (sc.gain > 0.7f ? ", loud" : "");
    }

    // A: every preset at every length (1-32 bars), 48 kHz, 512, 128 BPM, 4/4
    MatrixStats matrixPresetsLengths()
    {
        MatrixStats st;
        for (int i = 0; i < kNumPresets; ++i)
            for (int li = 0; li < 6; ++li)
            {
                Sc sc;
                sc.preset = i; sc.barsIdx = li; sc.loopKind = (i + li) % 3; sc.seed = (juce::uint32) (i * 7 + li);
                sc.name = condName (sc);
                st.add (sc, runScenario (sc));
            }
        return st;
    }

    // B: every combination of sample rate x block size x tempo x time signature (576), each with a
    // different preset and length, alternating club / breakdown / song input and normal / loud level
    MatrixStats matrixConditions()
    {
        MatrixStats st;
        const double rates[4] = { 44100.0, 48000.0, 88200.0, 96000.0 };
        const int blocks[8] = { 32, 64, 128, 256, 512, 1024, 2048, 0 };
        const double tempos[6][2] = { { 60, 0 }, { 100, 0 }, { 128, 0 }, { 150, 0 }, { 174, 0 }, { 128, 174 } };
        const int sigs[3][2] = { { 4, 4 }, { 3, 4 }, { 6, 8 } };
        int k = 0;
        for (auto sr : rates)
            for (auto bl : blocks)
                for (auto& tp : tempos)
                    for (auto& sg : sigs)
                    {
                        Sc sc;
                        sc.sr = sr; sc.block = bl; sc.bpm = tp[0]; sc.bpm2 = tp[1];
                        sc.num = sg[0]; sc.den = sg[1];
                        sc.preset = (k * 37) % kNumPresets;
                        sc.barsIdx = (k + k / kNumPresets) % 4;          // 1, 2, 4 or 8 bars
                        sc.loopKind = k % 3;
                        sc.gain = (k / 3) % 2 == 0 ? 0.5f : 0.9f;
                        sc.seed = (juce::uint32) (1000 + k);
                        sc.name = condName (sc);
                        if (const char* only = std::getenv ("SKYLIFT_ONLY")) // a quick local look at some runs
                            if (! sc.name.contains (only) || ! juce::String (kPresets[sc.preset].name).contains (std::getenv ("SKYLIFT_PRESET") ? std::getenv ("SKYLIFT_PRESET") : ""))
                            { ++k; continue; }
                        st.add (sc, runScenario (sc));
                        ++k;
                    }
        return st;
    }

    // C: host behaviour during a build, for 1, 2, 4 and 8 bars, a beat-repeat preset and a plain one,
    // at 48 kHz / 512 and at 44.1 kHz with random blocks
    MatrixStats matrixBehaviour()
    {
        MatrixStats st;
        int plain = 0;
        for (int i = 0; i < kNumPresets; ++i)
            if (juce::String (kPresets[i].name) == "Impact Only") plain = i;
        struct B { const char* what; void (*set) (Sc&); };
        const B cases[] = {
            { "LIFT automated exactly on a bar line", [] (Sc& s) { s.pressPpq = 8.0; s.splitAtPress = true; } },
            { "LIFT pressed twice (on, then off mid-build)", [] (Sc& s) { s.press2Frac = 0.5; } },
            { "preset changed mid-build", [] (Sc& s) { s.presetFrac = 0.5; s.presetTo = 16; } },
            { "host bypass on/off mid-build", [] (Sc& s) { s.bypassFrac = 0.25; } },
            { "transport stopped mid-build", [] (Sc& s) { s.stopFrac = 0.5; } },
            { "loop: timeline jumps back 2 bars mid-build", [] (Sc& s) { s.jumpFrac = 0.6; s.jumpBy = -8.0; } },
            { "timeline jumps forward 2 beats mid-build", [] (Sc& s) { s.jumpFrac = 0.4; s.jumpBy = 2.0; } },
            { "timeline jumps past the landing", [] (Sc& s) { s.jumpFrac = 0.5; s.jumpBy = 64.0; } },
            { "LIFT pressed late in the first beat", [] (Sc& s) { s.pressPpq = 4.9; } },
        };
        int k = 0;
        for (const auto& c : cases)
            for (int pi = 0; pi < 2; ++pi)
                for (int li = 0; li < 4; ++li)
                    for (int cond = 0; cond < 2; ++cond)
                    {
                        Sc sc;
                        sc.preset = pi == 0 ? 0 : plain;
                        sc.barsIdx = li;
                        if (cond == 1) { sc.sr = 44100.0; sc.block = 0; }
                        c.set (sc);
                        if (sc.jumpBy < 0.0 && kBarsFor[li] < 4) continue;   // a 2-bar loop needs a build that long
                        sc.seed = (juce::uint32) (5000 + k++);
                        sc.name = juce::String (c.what) + " (" + condName (sc) + ")";
                        st.add (sc, runScenario (sc));
                    }
        return st;
    }

    juce::String stripCpu (juce::String s)
    {
        for (;;)
        {
            const int i = s.indexOf ("CPU ");
            if (i < 0) return s;
            const int j = s.indexOfChar (i, '%');
            if (j < 0) return s;
            s = s.substring (0, i) + s.substring (j + 1);
        }
    }

    // ON THE GRID (what you hear): play each preset on the club loop (kick on every beat, clap on
    // 2 and 4, off-beat hats: every hit exactly on the grid), press LIFT, and look at the actual output.
    // Every sharp hit in the output (a jump in high-frequency energy, 1.3 ms frames) must sit on a
    // straight 1/32 line (+ the plugin's latency), within 3.3 ms. A triplet or sped-up repeat, an
    // echo off the beat, or a snare out of time would put hits between the lines.
    struct OnsetResult { int onsets = 0, off = 0; double firstOffBeat = -1.0, firstOffDb = 0.0; };
    OnsetResult onsetsFor (int preset, int forceRepeat)
    {
        OnsetResult r;
        setRate (48000.0, 128.0);
        gLoopKind = 3; gInputGain = 0.5f; // club loop with a clicky kick: every hit exactly on a beat or off-beat
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        setChoice (proc, "preset", (float) (preset + 1));
        proc.handleUpdateNowIfNeeded();
        proc.prepareToPlay (kRate, kBlock);
        setChoice (proc, "autoBars", 2.f); // 4 bars
        if (forceRepeat >= 0) { setChoice (proc, "rMode", (float) forceRepeat); setChoice (proc, "repeat", 1.f); }
        const int lat = proc.getLatencySamples();
        const juce::int64 total = (juce::int64) std::llround (24.0 * kSpb) + lat;
        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        buf.setSize (2, 0, false, false, true);
        proc.processBlock (buf, midi);
        std::vector<float> out;
        bool pressed = false;
        for (juce::int64 pos = 0; pos < total; pos += kBlock)
        {
            const double ppq = (double) pos / kSpb;
            if (! pressed && ppq >= 4.0)
            {
                auto* a = proc.apvts.getParameter ("autoStart");
                a->setValueNotifyingHost (a->getValue() > 0.5f ? 0.f : 1.f);
                pressed = true;
            }
            buf.setSize (2, kBlock, false, false, true);
            makeLoop (buf, (int) pos);
            head.ppq = ppq; head.playing = true;
            proc.processBlock (buf, midi);
            for (int s = 0; s < kBlock; ++s) out.push_back (buf.getSample (0, s) + buf.getSample (1, s));
        }
        // energy per 64-sample frame of the output, and of the dry song as the level reference
        // (a swoosh or the impact must not hide the drums: the threshold follows the song)
        const int F = 16; // 0.33 ms frames
        std::vector<double> e (out.size() / F, 0.0);
        for (size_t k = 0; k < e.size(); ++k)
            for (int i = 0; i < F; ++i)
            {
                // second difference: a steep high-pass, so only the attacks count (a kick's low
                // sine rises and falls every cycle and would look like many hits)
                const size_t j = k * F + (size_t) i;
                const double v = j >= 2 ? (double) out[j] - 2.0 * out[j - 1] + out[j - 2] : 0.0;
                e[k] += v * v;
            }
        double eMax = 0.0;
        {
            juce::AudioBuffer<float> ref (2, F);
            double p1 = 0.0, p2 = 0.0;
            gLoopKind = 3;
            for (juce::int64 pos = 0; pos + F <= (juce::int64) (8.0 * kSpb); pos += F)
            {
                makeLoop (ref, (int) pos);
                double en = 0.0;
                for (int i = 0; i < F; ++i)
                {
                    const double v = ref.getSample (0, i) + ref.getSample (1, i);
                    const double hp = v - 2.0 * p1 + p2;
                    p2 = p1; p1 = v;
                    en += hp * hp;
                }
                eMax = std::max (eMax, en);
            }
            gLoopKind = 0;
        }
        const size_t k0 = (size_t) (2.0 * kSpb / F), k1 = e.size();
        const double unit = 0.125 * kSpb; // samples per 1/32 note
        for (size_t k = std::max<size_t> (k0, 17); k < k1; ++k)
        {
            double prev = 0.0;
            for (size_t q = k - 16; q < k; ++q) prev = std::max (prev, e[q]);
            if (e[k] < 0.02 * eMax / 4.0 || e[k] < 4.0 * prev) continue; // only clear, sharp hits (kick, clap, snare)
            ++r.onsets;
            const double c = (double) (k * F) + 0.5 * F - lat;
            const double dist = std::abs (c - std::round (c / unit) * unit);
            if (dist > 0.001 * kRate + 0.5 * F) // 1 ms (+ the frame)
            {
                if (r.off == 0) { r.firstOffBeat = c / kSpb; r.firstOffDb = 10.0 * std::log10 (e[k] / eMax); }
                ++r.off;
            }
        }
        return r;
    }

    Result checkOnsets()
    {
        Result res;
        int onsets = 0, failed = 0;
        for (int i = 0; i < kNumPresets; ++i)
        {
            const auto r = onsetsFor (i, -1);
            onsets += r.onsets;
            if (r.onsets == 0) { res.fail (juce::String (kPresets[i].name) + ": no hits found"); ++failed; }
            else if (r.off > 0)
            {
                ++failed;
                res.fail (juce::String (kPresets[i].name) + ": " + juce::String (r.off) + " of " + juce::String (r.onsets)
                          + " hits off the grid (first at beat " + juce::String (r.firstOffBeat, 3) + ", "
                          + juce::String (r.firstOffDb, 1) + " dB)");
            }
        }
        // the detector must catch the problem it is there for: a triplet repeat is off a straight grid
        const auto bad = onsetsFor (0, 2);
        gLoopKind = 0;
        if (bad.off == 0) res.fail ("detector did not flag a triplet repeat");
        res.notes << (kNumPresets - failed) << "/" << kNumPresets << " presets: all " << onsets
                  << " hits in the output on a straight 1/32 line (within 1 ms); detector check: a triplet repeat shows "
                  << bad.off << " off-grid hits of " << bad.onsets;
        return res;
    }

    // BUILD START HELD (what you hear, the owner's demo): with only the repeat on, every slice must
    // be the start of the build itself, sample for sample: the output at t equals the input at
    // (build start + time since the slice started), from the repeat's entry to the last bar
    // (residual under -30 dB). The last bar (with its 300 Hz cut) must replay the build's first
    // bar: it must match the same reconstruction high-passed at 300 Hz (correlation over 0.9).
    Result checkBeatOne()
    {
        Result res;
        int runs = 0;
        double worstRes = -999.0, worstCorr = 1.0;
        for (double sr : { 44100.0, 96000.0 })
            for (double bpm : { 128.0, 95.0 })
                for (int li : { 0, 1, 2, 3, 4 }) // 1, 2, 4, 8, 16 bars
                {
                    ++runs;
                    setRate (sr, bpm);
                    gLoopKind = 0; gInputGain = 0.5f;
                    SkyliftProcessor proc;
                    TestHead head;
                    proc.setPlayHead (&head);
                    proc.setPlayConfigDetails (2, 2, kRate, kBlock);
                    setChoice (proc, "preset", 1.f);
                    proc.handleUpdateNowIfNeeded();
                    proc.prepareToPlay (kRate, kBlock);
                    setChoice (proc, "autoBars", (float) li);
                    for (auto* id : { "sType", "spType", "iType", "fType" }) setChoice (proc, id, 0.f);
                    setChoice (proc, "repeat", 1.f); setChoice (proc, "rMode", 1.f);
                    const int lat = proc.getLatencySamples();
                    const double startPpq = 4.0, len = kBarsFor[li] * 4.0, land = startPpq + len;
                    const SpecPlan sp = specPlan (1, len, 4.0);
                    const auto lines = specSliceLines (sp);
                    const juce::int64 total = (juce::int64) std::llround ((land + 0.5) * kSpb) + lat + kBlock;
                    std::vector<float> in, out;
                    juce::AudioBuffer<float> buf (2, kBlock);
                    juce::MidiBuffer midi;
                    bool pressed = false;
                    for (juce::int64 pos = 0; pos < total; pos += kBlock)
                    {
                        const double ppq = (double) pos / kSpb;
                        if (! pressed && ppq >= 2.0) { proc.apvts.getParameter ("autoStart")->setValueNotifyingHost (1.f); pressed = true; }
                        makeLoop (buf, (int) pos);
                        for (int k = 0; k < kBlock; ++k) in.push_back (buf.getSample (0, k));
                        head.ppq = ppq; head.playing = true;
                        proc.processBlock (buf, midi);
                        for (int k = 0; k < kBlock; ++k) out.push_back (buf.getSample (0, k));
                    }
                    // (the first sample on or after a line: where the plugin sees the line)
                    auto lineSample = [&] (double ppq) { return (juce::int64) std::ceil (ppq * kSpb - 1.0e-6); };
                    const juce::int64 s0 = lineSample (startPpq);
                    auto expectAt = [&] (juce::int64 t) -> double // t in samples (input time)
                    {
                        const double tb = (double) t / kSpb - startPpq;
                        double ls = -1.0;
                        for (double l : lines) if (l <= tb + 1.0e-9) ls = l;
                        if (ls < 0.0) return in[(size_t) t];
                        return in[(size_t) (s0 + (t - lineSample (startPpq + ls)))];
                    };
                    const juce::int64 a = s0, cut = (juce::int64) std::llround ((startPpq + sp.cut) * kSpb),
                                      e = (juce::int64) std::llround (land * kSpb);
                    double r = 0.0, d = 0.0;
                    for (juce::int64 t = a; t < std::min (cut, e); ++t)
                    {
                        const double x = expectAt (t), y = out[(size_t) (t + lat)];
                        r += (x - y) * (x - y); d += x * x;
                    }
                    const double rdb = d > 0.0 ? 10.0 * std::log10 ((r + 1.0e-20) / d) : -999.0;
                    worstRes = std::max (worstRes, rdb);
                    const juce::String nm = juce::String (kRate / 1000.0, 1) + " kHz, " + juce::String ((int) bpm) + " BPM, "
                                            + juce::String (kBarsFor[li]) + " bars: ";
                    if (rdb > -30.0) res.fail (nm + "the slices are not the start of the build (residual " + juce::String (rdb, 1) + " dB)");
                    if (cut < e)
                    {
                        // (the music is cut at 300 Hz before the level makeup and the whole output again)
                        Filter4 hp (true, 300.0, kRate), hp2 (true, 300.0, kRate);
                        for (juce::int64 t = cut - (juce::int64) kSpb; t < cut; ++t) hp2.run (hp.run (expectAt (t))); // settle
                        double xy = 0.0, xx = 0.0, yy = 0.0;
                        for (juce::int64 t = cut; t < e; ++t)
                        {
                            const double x = hp2.run (hp.run (expectAt (t))), y = out[(size_t) (t + lat)];
                            if (t < cut + (juce::int64) (0.01 * kRate)) continue; // the cut's 2 ms fade
                            xy += x * y; xx += x * x; yy += y * y;
                        }
                        const double corr = xy / std::sqrt (xx * yy + 1.0e-30);
                        worstCorr = std::min (worstCorr, corr);
                        if (corr < 0.9) res.fail (nm + "the last bar is not the build's start (correlation " + juce::String (corr, 3) + ")");
                    }
                }
        setRate (48000.0, 128.0);
        gLoopKind = 0;
        res.notes << runs << " runs (2 rates x 2 tempos x 1-16 bars): every slice is the start of the build (worst residual "
                  << juce::String (worstRes, 1) << " dB), the last bar replays it (worst correlation " << juce::String (worstCorr, 3) << ")";
        return res;
    }

    // NaN / INF IN: a broken plugin before Skylift sends NaN and infinite samples mid-build. The
    // output must stay finite, the build must still land on its sample, and once it has rung out
    // the output must be the input again, bit for bit.
    // CLEAN DROP: on the 1 the build lets go at once. With the impact off, the output from 1 ms after
    // the drop must be the untouched track (no filter, makeup, echo or reverb tail, repeat or
    // limiter release left over): residual at least 40 dB under the track over the next half beat.
    // Every preset, on a normal and a hot master.
    Result checkCleanDrop()
    {
        Result res;
        double worst = -999.0; juce::String worstName;
        int runs = 0;
        for (int i = 0; i < kNumPresets; ++i)
        {
            // (every preset lands, with or without an impact)
            for (float gain : { 0.5f, 0.9f })
            {
                setRate (48000.0, 128.0);
                gLoopKind = 2; gInputGain = gain;
                SkyliftProcessor proc;
                TestHead head;
                proc.setPlayHead (&head);
                proc.setPlayConfigDetails (2, 2, kRate, kBlock);
                setChoice (proc, "preset", (float) (i + 1));
                proc.handleUpdateNowIfNeeded();
                proc.prepareToPlay (kRate, kBlock);
                setChoice (proc, "impact", 0.f);
                const int lat = proc.getLatencySamples();
                const double land = 4.0 + 16.0; // pressed in bar 1, 4-bar build from bar 2
                const juce::int64 a = (juce::int64) std::llround (land * kSpb) + (juce::int64) (0.001 * kRate),
                                  e = (juce::int64) std::llround ((land + 0.5) * kSpb);
                std::vector<float> inL, inR, outL, outR;
                juce::AudioBuffer<float> buf (2, kBlock);
                juce::MidiBuffer midi;
                bool pressed = false;
                for (juce::int64 pos = 0; pos < e + lat + kBlock; pos += kBlock)
                {
                    const double ppq = (double) pos / kSpb;
                    if (! pressed && ppq >= 2.0) { proc.apvts.getParameter ("autoStart")->setValueNotifyingHost (1.f); pressed = true; }
                    makeLoop (buf, (int) pos);
                    for (int s = 0; s < kBlock; ++s) { inL.push_back (buf.getSample (0, s)); inR.push_back (buf.getSample (1, s)); }
                    head.ppq = ppq; head.playing = true;
                    proc.processBlock (buf, midi);
                    for (int s = 0; s < kBlock; ++s) { outL.push_back (buf.getSample (0, s)); outR.push_back (buf.getSample (1, s)); }
                }
                double dry = 0.0, resid = 0.0;
                for (juce::int64 k = a; k < e; ++k)
                {
                    const double dl = inL[(size_t) k] - outL[(size_t) (k + lat)], dr = inR[(size_t) k] - outR[(size_t) (k + lat)];
                    resid += dl * dl + dr * dr;
                    dry += (double) inL[(size_t) k] * inL[(size_t) k] + (double) inR[(size_t) k] * inR[(size_t) k];
                }
                const double db = 10.0 * std::log10 ((resid + 1.0e-20) / (dry + 1.0e-20));
                ++runs;
                if (db > worst) { worst = db; worstName = juce::String (kPresets[i].name) + (gain > 0.8f ? " (hot)" : ""); }
                if (db > -40.0) res.fail (juce::String (kPresets[i].name) + (gain > 0.8f ? " (hot)" : "") + ": build left over the drop, "
                                          + juce::String (db, 1) + " dB");
            }
        }
        gLoopKind = 0; gInputGain = 0.5f;
        res.notes << runs << " drops: the track is back untouched 1 ms after the 1 (worst residual " << juce::String (worst, 1)
                  << " dB, " << worstName << ")";
        return res;
    }

    // PRESETS AFTER LIFTS: lift several times in a row (each build lands), then change presets:
    // every preset change must still load its settings (the owner saw presets stop changing).
    Result checkPresetsAfterLifts()
    {
        Result res;
        setRate (48000.0, 128.0);
        gLoopKind = 0; gInputGain = 0.5f;
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        setChoice (proc, "preset", 1.f);
        proc.handleUpdateNowIfNeeded();
        proc.prepareToPlay (kRate, kBlock);
        if ((int) proc.apvts.getRawParameterValue ("autoBars")->load() != 2) res.fail ("the default Length is not 4 bars");
        setChoice (proc, "autoBars", 3.f); // 8 bars: it must stay through every preset change
        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        auto* lift = proc.apvts.getParameter ("autoStart");
        double ppq = 0.0;
        int lands = 0, wrong = 0, checked = 0, lengthLost = 0;
        const int drops0 = proc.dropCount.load();
        for (int cycle = 0; cycle < 6; ++cycle)
        {
            lift->beginChangeGesture();
            lift->setValueNotifyingHost (lift->getValue() > 0.5f ? 0.f : 1.f);
            lift->endChangeGesture();
            const int before = proc.dropCount.load();
            for (int b = 0; b < (int) (40.0 * kSpb / kBlock); ++b) // long enough for any length to land
            {
                makeLoop (buf, (int) std::lround (ppq * kSpb));
                head.ppq = ppq; head.playing = true;
                proc.processBlock (buf, midi);
                ppq += kBlock / kSpb;
                if (proc.dropCount.load() != before) break;
            }
            if (proc.dropCount.load() != before) ++lands;
            else res.fail ("Lift " + juce::String (cycle + 1) + " did not land");
            // change preset mid-song, the way the dropdown does it, and check it loaded
            const int target = 1 + (cycle * 17 + 5) % kNumPresets;
            auto* pp = proc.apvts.getParameter ("preset");
            pp->beginChangeGesture();
            pp->setValueNotifyingHost (pp->convertTo0to1 ((float) target));
            pp->endChangeGesture();
            proc.handleUpdateNowIfNeeded();
            const auto& pr = kPresets[target - 1];
            ++checked;
            auto val = [&] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };
            if ((int) val ("fType") != pr.filt || (int) val ("rMode") != pr.rep || (int) val ("iType") != pr.impact
                || std::abs (val ("filter") - pr.fAmt) > 1.0e-4f || std::abs (val ("space") - pr.spAmt) > 1.0e-4f)
                ++wrong;
            if ((int) val ("autoBars") != 3) ++lengthLost;
            for (int b = 0; b < (int) (4.0 * kSpb / kBlock); ++b)
            {
                makeLoop (buf, (int) std::lround (ppq * kSpb));
                head.ppq = ppq; head.playing = true;
                proc.processBlock (buf, midi);
                ppq += kBlock / kSpb;
            }
        }
        if (lands != 6) res.fail ("only " + juce::String (lands) + " of 6 lifts landed");
        if (wrong > 0) res.fail (juce::String (wrong) + " of " + juce::String (checked) + " preset changes did not load");
        if (lengthLost > 0) res.fail ("a preset change reset the Length " + juce::String (lengthLost) + " times");
        res.notes << "default Length 4 bars; 6 lifts in a row (" << (proc.dropCount.load() - drops0) << " drops), then " << checked
                  << " preset changes: all loaded and the Length (8 bars) kept";
        return res;
    }

    // KNOB DIVISIONS: the Build knob picks the repeat division by where it sits (each quarter of
    // its travel is one step: 1/4, 1/8, 1/16, 1/32, as the ring is labelled), and a parked knob
    // holds that division for as long as it is left there: 32 bars here, repeat running all the way.
    Result checkKnobDivisions()
    {
        Result res;
        const float at[4] = { 0.15f, 0.40f, 0.62f, 0.90f };
        const double want[4] = { 1.0, 0.5, 0.25, 0.125 };
        long slicesAll = 0;
        for (int k = 0; k < 4; ++k)
        {
            setRate (48000.0, 128.0);
            gLoopKind = 0; gInputGain = 0.5f;
            SkyliftProcessor proc;
            TestHead head;
            proc.setPlayHead (&head);
            proc.setPlayConfigDetails (2, 2, kRate, kBlock);
            setChoice (proc, "preset", 1.f);
            proc.handleUpdateNowIfNeeded();
            proc.prepareToPlay (kRate, kBlock);
            proc.apvts.getParameter ("build")->setValueNotifyingHost (at[k]);
            juce::AudioBuffer<float> buf (2, kBlock);
            juce::MidiBuffer midi;
            const juce::int64 total = (juce::int64) (128.0 * kSpb);
            int wrong = 0, off = 0, slices0 = -1;
            bool bad = false;
            for (juce::int64 pos = 0; pos < total; pos += kBlock)
            {
                makeLoop (buf, (int) pos);
                head.ppq = (double) pos / kSpb; head.playing = true;
                proc.processBlock (buf, midi);
                for (int c = 0; c < 2; ++c)
                    for (int s = 0; s < kBlock; ++s)
                        if (! std::isfinite (buf.getSample (c, s)) || std::abs (buf.getSample (c, s)) > SkyliftProcessor::kCeiling + 1.0e-5f) bad = true;
                if (head.ppq < 8.0) continue; // the knob's ramp has settled
                if (slices0 < 0) slices0 = proc.sliceCount.load();
                if (std::abs (proc.repeatUnitNow.load() - want[k]) > 1.0e-6) ++wrong;
                if (proc.repeatStage.load() == 0) ++off;
            }
            const int slices = proc.sliceCount.load() - juce::jmax (0, slices0);
            const int expected = (int) ((128.0 - 8.0) / want[k]);
            slicesAll += slices;
            const juce::String name = "knob " + juce::String (juce::roundToInt (at[k] * 100.f)) + "%";
            if (bad) res.fail (name + ": NaN or over the ceiling");
            if (wrong > 0) res.fail (name + ": not 1/" + juce::String (4.0 / want[k], 0) + " in " + juce::String (wrong) + " blocks");
            if (off > 0) res.fail (name + ": the repeat stopped in " + juce::String (off) + " blocks");
            if (std::abs (slices - expected) > 2) res.fail (name + ": " + juce::String (slices) + " slices in 30 bars, expected " + juce::String (expected));
            res.notes << name << " = 1/" << juce::String (4.0 / want[k], 0) << " (" << slices << " slices); ";
        }
        // a fixed Division overrides Auto: 1/16 with the ring at 15% (Auto would be 1/4)
        {
            setRate (48000.0, 128.0);
            SkyliftProcessor proc;
            TestHead head;
            proc.setPlayHead (&head);
            proc.setPlayConfigDetails (2, 2, kRate, kBlock);
            setChoice (proc, "preset", 1.f);
            proc.handleUpdateNowIfNeeded();
            proc.prepareToPlay (kRate, kBlock);
            setChoice (proc, "division", 5.f); // 1/16
            proc.apvts.getParameter ("build")->setValueNotifyingHost (0.15f);
            juce::AudioBuffer<float> buf (2, kBlock);
            juce::MidiBuffer midi;
            int wrong = 0;
            for (juce::int64 pos = 0; pos < (juce::int64) (32.0 * kSpb); pos += kBlock)
            {
                makeLoop (buf, (int) pos);
                head.ppq = (double) pos / kSpb; head.playing = true;
                proc.processBlock (buf, midi);
                if (head.ppq >= 8.0 && std::abs (proc.repeatUnitNow.load() - 0.25f) > 1.0e-6f) ++wrong;
            }
            if (wrong > 0) res.fail ("Division 1/16 not held in " + juce::String (wrong) + " blocks");
            res.notes << "Division 1/16 at 15% = 1/16; ";
        }
        res.notes << "each division held for 30 bars with the repeat running throughout";
        return res;
    }

    // EVERY KNOB x EVERY SETTING (owner's rule, 2026-12-12): every knob must work at every combination
    // of settings. Exhaustive is ~10^10 runs, so this covers EVERY PAIR of values of every two controls
    // (each dropdown at each choice, each knob at 0 / 50% / 100%, the Build ring at 0 / 50% / 100%) in
    // a greedy all-pairs set, plus the same with the Lift. Each run: no NaN / Inf, never above the
    // ceiling, a Lift lands on its sample, and once the impact has faded the output is the input again,
    // bit for bit. Then each knob alone must change the sound (it is not dead).
    struct ComboFactor { const char* id; int n; bool knob; };
    const ComboFactor kComboF[] = {
        { "fType", 6, false }, { "rMode", 15, false }, { "sType", 6, false }, { "iType", 6, false },
        { "curve", 4, false }, { "autoBars", 6, false }, { "snap", 3, false }, { "spType", 6, false },
        { "division", 7, false }, { "filter", 3, true }, { "repeat", 3, true }, { "riser", 3, true },
        { "impact", 3, true }, { "space", 3, true }, { "build", 3, true } };
    constexpr int kNumComboF = (int) (sizeof (kComboF) / sizeof (kComboF[0]));

    std::vector<std::vector<int>> allPairs()
    {
        // uncovered[(a, va, b, vb)] for a < b
        std::vector<std::vector<std::vector<std::vector<char>>>> need (kNumComboF);
        long left = 0;
        for (int a = 0; a < kNumComboF; ++a)
        {
            need[(size_t) a].resize ((size_t) kNumComboF);
            for (int b = a + 1; b < kNumComboF; ++b)
            {
                need[(size_t) a][(size_t) b].assign ((size_t) kComboF[a].n, std::vector<char> ((size_t) kComboF[b].n, 1));
                left += kComboF[a].n * kComboF[b].n;
            }
        }
        std::vector<std::vector<int>> rows;
        juce::Random rnd (4242);
        while (left > 0)
        {
            std::vector<int> best; long bestGain = -1;
            for (int tryNo = 0; tryNo < 40; ++tryNo)
            {
                // start from one uncovered pair, then fill each other factor with the value that covers most
                std::vector<int> r ((size_t) kNumComboF, -1);
                bool seeded = false;
                for (int a = 0; a < kNumComboF && ! seeded; ++a)
                    for (int b = a + 1; b < kNumComboF && ! seeded; ++b)
                        for (int va = 0; va < kComboF[a].n && ! seeded; ++va)
                            for (int vb = 0; vb < kComboF[b].n && ! seeded; ++vb)
                                if (need[(size_t) a][(size_t) b][(size_t) va][(size_t) vb] && rnd.nextInt (4) == 0)
                                { r[(size_t) a] = va; r[(size_t) b] = vb; seeded = true; }
                std::vector<int> order ((size_t) kNumComboF);
                for (int i = 0; i < kNumComboF; ++i) order[(size_t) i] = i;
                for (int i = kNumComboF - 1; i > 0; --i) std::swap (order[(size_t) i], order[(size_t) rnd.nextInt (i + 1)]);
                for (int f : order)
                {
                    if (r[(size_t) f] >= 0) continue;
                    int bv = 0, bg = -1;
                    for (int v = 0; v < kComboF[f].n; ++v)
                    {
                        int g = 0;
                        for (int o = 0; o < kNumComboF; ++o)
                            if (o != f && r[(size_t) o] >= 0)
                                g += o < f ? need[(size_t) o][(size_t) f][(size_t) r[(size_t) o]][(size_t) v]
                                           : need[(size_t) f][(size_t) o][(size_t) v][(size_t) r[(size_t) o]];
                        if (g > bg || (g == bg && rnd.nextBool())) { bg = g; bv = v; }
                    }
                    r[(size_t) f] = bv;
                }
                long gain = 0;
                for (int a = 0; a < kNumComboF; ++a)
                    for (int b = a + 1; b < kNumComboF; ++b)
                        gain += need[(size_t) a][(size_t) b][(size_t) r[(size_t) a]][(size_t) r[(size_t) b]];
                if (gain > bestGain) { bestGain = gain; best = r; }
            }
            if (bestGain <= 0) break;
            for (int a = 0; a < kNumComboF; ++a)
                for (int b = a + 1; b < kNumComboF; ++b)
                {
                    auto& c = need[(size_t) a][(size_t) b][(size_t) best[(size_t) a]][(size_t) best[(size_t) b]];
                    if (c) { c = 0; --left; }
                }
            rows.push_back (best);
        }
        return rows;
    }

    // one run of a combination; lift = press LIFT on beat 2 (else the Build ring plays by hand)
    struct ComboOut { bool ok = true; juce::String why; std::vector<float> out; };
    ComboOut runCombo (const std::vector<int>& r, bool lift, int overrideF = -1, float overrideV = 0.f, double beats = -1.0)
    {
        ComboOut o;
        setRate (48000.0, 128.0);
        gLoopKind = 2; gInputGain = 0.7f;
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        proc.prepareToPlay (kRate, kBlock);
        for (int f = 0; f < kNumComboF; ++f)
        {
            float v = kComboF[f].knob ? 0.5f * (float) r[(size_t) f] : (float) r[(size_t) f];
            if (f == overrideF) v = overrideV;
            if (juce::String (kComboF[f].id) == "build" && lift) v = 0.f;
            if (kComboF[f].knob) proc.apvts.getParameter (kComboF[f].id)->setValueNotifyingHost (v);
            else setChoice (proc, kComboF[f].id, v);
        }
        const int lat = proc.getLatencySamples();
        const double len = kBarsFor[r[5]] * 4.0;
        // LIFT is pressed on the first block at or after beat 2. Snap Bar starts the build on the next
        // bar (beat 4), Snap Beat on that beat (beat 2), Snap Off on the press itself
        const juce::int64 pressS = ((juce::int64) std::ceil (2.0 * kSpb) + kBlock - 1) / kBlock * kBlock;
        const int snapV = r[6];
        const double land = (snapV == 2 ? 4.0 : 2.0) + len;
        const juce::int64 landS = snapV == 0 ? pressS + (juce::int64) std::llround (len * kSpb)
                                             : (juce::int64) std::llround (land * kSpb);
        const double totalBeats = beats > 0.0 ? beats : (lift ? land + 16.0 : 40.0); // 16 beats (7.5 s) for the impact tail
        const juce::int64 total = (juce::int64) (totalBeats * kSpb);
        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        std::vector<float> in;
        in.reserve ((size_t) total * 2); o.out.reserve ((size_t) total * 2);
        bool pressed = false, bad = false, over = false;
        for (juce::int64 pos = 0; pos < total; pos += kBlock)
        {
            head.ppq = (double) pos / kSpb; head.playing = true;
            if (lift && ! pressed && head.ppq >= 2.0)
            {
                proc.apvts.getParameter ("autoStart")->setValueNotifyingHost (1.f);
                pressed = true;
            }
            makeLoop (buf, (int) pos);
            for (int s = 0; s < kBlock; ++s) { in.push_back (buf.getSample (0, s)); in.push_back (buf.getSample (1, s)); }
            proc.processBlock (buf, midi);
            for (int s = 0; s < kBlock; ++s)
                for (int c = 0; c < 2; ++c)
                {
                    const float y = buf.getSample (c, s);
                    if (! std::isfinite (y)) bad = true;
                    else if (std::abs (y) > SkyliftProcessor::kCeiling + 1.0e-5f) over = true;
                    o.out.push_back (y);
                }
        }
        if (bad) { o.ok = false; o.why << "NaN/Inf; "; }
        if (over) { o.ok = false; o.why << "above -0.3 dBFS; "; }
        if (lift)
        {
            if (proc.landSample.load() != landS) { o.ok = false; o.why << "landed at " << proc.landSample.load() << " not " << landS << "; "; }
            // the last 2 beats: the track untouched (impact faded, nothing left over)
            const juce::int64 from = total - (juce::int64) (2.0 * kSpb);
            double diff = 0.0;
            for (juce::int64 i = from; i < total; ++i)
                for (int c = 0; c < 2; ++c)
                    diff = std::max (diff, (double) std::abs (o.out[(size_t) (2 * i + c)] - in[(size_t) (2 * (i - lat) + c)]));
            if (diff > 0.0) { o.ok = false; o.why << "not transparent after the drop (diff " << juce::String (diff, 6) << "); "; }
        }
        return o;
    }

    Result checkCombos()
    {
        Result res;
        const auto rows = allPairs();
        long pairs = 0;
        for (int a = 0; a < kNumComboF; ++a)
            for (int b = a + 1; b < kNumComboF; ++b) pairs += kComboF[a].n * kComboF[b].n;
        int runs = 0, bad = 0;
        for (size_t i = 0; i < rows.size(); ++i)
            for (bool lift : { false, true })
            {
                auto o = runCombo (rows[i], lift);
                ++runs;
                if (! o.ok)
                {
                    ++bad;
                    juce::String desc;
                    for (int f = 0; f < kNumComboF; ++f) desc << kComboF[f].id << "=" << rows[i][(size_t) f] << " ";
                    if (bad <= 4) res.fail ((lift ? "Lift " : "by hand ") + desc.trim() + ": " + o.why);
                }
            }
        // each knob alone must do something: off vs full, everything else on, by hand at 75%
        std::vector<int> base { 1, 1, 1, 1, 0, 2, 2, 1, 0, 2, 2, 2, 2, 2, 2 };
        int dead = 0;
        juce::String deadNames;
        for (int f = 9; f <= 13; ++f)
        {
            auto lo = runCombo (base, true, f, 0.f, 4.0 + 16.0 + 4.0);
            auto hi = runCombo (base, true, f, 1.f, 4.0 + 16.0 + 4.0);
            double e = 0.0, d = 0.0;
            for (size_t k = 0; k < lo.out.size() && k < hi.out.size(); ++k)
            { e += (double) hi.out[k] * hi.out[k]; d += (double) (hi.out[k] - lo.out[k]) * (hi.out[k] - lo.out[k]); }
            if (d < 1.0e-3 * e) { ++dead; deadNames << kComboF[f].id << " "; }
        }
        if (dead > 0) res.fail ("knob(s) with no effect: " + deadNames);
        res.notes << runs << " runs cover all " << pairs << " pairs of settings (" << (int) rows.size()
                  << " combinations x Lift / by hand): " << (runs - bad) << " clean (no NaN, never above -0.3 dBFS, "
                  << "landed on the sample, the track back bit for bit after the impact); each of the 5 knobs changes the sound";
        return res;
    }

    Result checkBadInput()
    {
        Result res;
        Sc sc;
        sc.preset = 0; sc.barsIdx = 2;
        setRate (sc.sr, sc.bpm);
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        setChoice (proc, "preset", 1.f);
        proc.handleUpdateNowIfNeeded();
        proc.prepareToPlay (kRate, kBlock);
        setChoice (proc, "autoBars", 2.f);
        const int lat = proc.getLatencySamples();
        const juce::int64 expect = (juce::int64) std::llround (20.0 * kSpb);
        const juce::int64 total = expect + (juce::int64) (8.0 * kRate);
        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;
        std::vector<float> in, out;
        bool bad = false, pressed = false;
        for (juce::int64 pos = 0; pos < total; pos += kBlock)
        {
            const double ppq = (double) pos / kSpb;
            if (! pressed && ppq >= 2.0)
            {
                proc.apvts.getParameter ("autoStart")->setValueNotifyingHost (1.f);
                pressed = true;
            }
            makeLoop (buf, (int) pos);
            for (int s = 0; s < kBlock; ++s) in.push_back (buf.getSample (0, s));
            if (ppq >= 10.0 && ppq < 10.0 + 2.0 * kBlock / kSpb)
                for (int s = 0; s < 40; ++s)
                {
                    buf.setSample (0, s, std::numeric_limits<float>::quiet_NaN());
                    buf.setSample (1, s, s % 2 == 0 ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity());
                }
            head.ppq = ppq; head.playing = true;
            proc.processBlock (buf, midi);
            for (int c = 0; c < 2; ++c)
                for (int s = 0; s < kBlock; ++s)
                    if (! std::isfinite (buf.getSample (c, s))) bad = true;
            for (int s = 0; s < kBlock; ++s) out.push_back (buf.getSample (0, s));
        }
        proc.setPlayHead (nullptr);
        if (bad) res.fail ("NaN or infinite samples in the output");
        if (std::llabs (proc.dropSample.load() - expect) > 1) res.fail ("did not land on its sample (" + juce::String (proc.dropSample.load()) + ")");
        float tail = 0.f;
        for (size_t i = out.size() - (size_t) (0.5 * kRate); i < out.size(); ++i)
            tail = std::max (tail, std::abs (out[i] - in[i - (size_t) lat]));
        if (tail != 0.f) res.fail ("not back to the input after the drop rang out");
        res.notes << "NaN and +/-inf fed in mid-build: output finite, landed on its sample, transparent again afterwards";
        return res;
    }

    // IMPACT BLEND: the impact must add weight to the drop, not bury it. On the test song (kick,
    // clap, sub, chords), the first beat after the drop with the impact vs without it: loudness
    // (RMS, and RMS above 150 Hz) must go up by at least 1 dB and by at most 6 dB, for every impact
    // type at the highest amount any preset uses with it, on a normal and a loud master.
    Result checkImpactBlend()
    {
        Result res;
        double lo = 99.0, hi = -99.0;
        for (int imp = 1; imp <= 5; ++imp)
        {
            float amt = 0.f;
            for (int i = 0; i < kNumPresets; ++i)
                if (kPresets[i].impact == imp) amt = std::max (amt, kPresets[i].iAmt);
            if (amt <= 0.f) continue;
            for (float gain : { 0.5f, 0.9f })
            {
                double rms[2] = { 0, 0 }, top[2] = { 0, 0 };
                for (int on = 0; on < 2; ++on)
                {
                    setRate (48000.0, 128.0);
                    gLoopKind = 2; gInputGain = gain;
                    SkyliftProcessor proc;
                    TestHead head;
                    proc.setPlayHead (&head);
                    proc.setPlayConfigDetails (2, 2, kRate, kBlock);
                    setChoice (proc, "preset", 1.f);
                    proc.handleUpdateNowIfNeeded();
                    proc.prepareToPlay (kRate, kBlock);
                    setChoice (proc, "iType", (float) imp);
                    setChoice (proc, "impact", on ? amt : 0.f);
                    const int lat = proc.getLatencySamples();
                    const double land = 4.0 + kBarsFor[kPresets[0].bars] * 4.0; // pressed in bar 1: the build starts on bar 2
                    const juce::int64 a = (juce::int64) std::llround (land * kSpb) + lat, n = (juce::int64) kSpb;
                    const juce::int64 total = a + n + kBlock;
                    juce::AudioBuffer<float> buf (2, kBlock);
                    juce::MidiBuffer midi;
                    Filter4 hp (true, 150.0, kRate);
                    bool pressed = false;
                    for (juce::int64 pos = 0; pos < total; pos += kBlock)
                    {
                        const double ppq = (double) pos / kSpb;
                        if (! pressed && ppq >= 2.0) { proc.apvts.getParameter ("autoStart")->setValueNotifyingHost (1.f); pressed = true; }
                        makeLoop (buf, (int) pos);
                        head.ppq = ppq; head.playing = true;
                        proc.processBlock (buf, midi);
                        for (int s = 0; s < kBlock; ++s)
                        {
                            const double m = 0.5 * (buf.getSample (0, s) + buf.getSample (1, s));
                            const double h = hp.run (m);
                            if (pos + s >= a && pos + s < a + n) { rms[on] += m * m; top[on] += h * h; }
                        }
                    }
                    proc.setPlayHead (nullptr);
                }
                const double up = 10.0 * std::log10 (rms[1] / (rms[0] + 1.0e-12));
                const double upTop = 10.0 * std::log10 (top[1] / (top[0] + 1.0e-12));
                lo = std::min (lo, std::min (up, upTop)); hi = std::max (hi, std::max (up, upTop));
                const juce::String nm = juce::String ("impact ") + juce::String (imp) + " at " + juce::String (amt, 2) + (gain > 0.7f ? " (loud)" : "") + ": ";
                res.notes << nm << "+" << juce::String (up, 1) << " dB (+" << juce::String (upTop, 1) << " dB above 150 Hz); ";
                if (up > 6.0 || upTop > 6.0) res.fail (nm + "too loud, it buries the drop");
                if (gain < 0.7f && std::max (up, upTop) < 1.0) res.fail (nm + "too quiet, it adds nothing");
            }
        }
        gLoopKind = 0; gInputGain = 0.5f;
        return res;
    }
}


int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    // tool: SkyliftCheck --render-demo in.wav out.wav [bars-choice]: plays a 120 BPM loop through an
    // 8-bar Lift with only the beat repeat on (to compare against the owner's demo)
    if (argc > 3 && juce::String (argv[1]) == "--render-demo")
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (new juce::FileInputStream (juce::File (argv[2])), true));
        if (rd == nullptr) return 2;
        juce::AudioBuffer<float> src (2, (int) rd->lengthInSamples);
        rd->read (&src, 0, src.getNumSamples(), 0, true, true);
        setRate (rd->sampleRate, 120.0);
        SkyliftProcessor proc;
        TestHead head;
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, kRate, kBlock);
        // optional 5th argument: "preset:N" = the whole preset N; "riser:T" = repeat + swoosh type T at 100%
        const juce::String mode = argc > 5 ? juce::String (argv[5]) : juce::String();
        const int presetNo = mode.startsWith ("preset:") ? mode.fromFirstOccurrenceOf (":", false, false).getIntValue() : 1;
        setChoice (proc, "preset", (float) presetNo);
        proc.handleUpdateNowIfNeeded();
        if (! mode.startsWith ("preset:"))
        {
            for (auto id : { "fType", "sType", "iType", "spType" }) setChoice (proc, id, 0.f);
            setChoice (proc, "rMode", 1.f); setChoice (proc, "repeat", 1.f);
            if (mode.startsWith ("style:")) // repeat only, in that repeat style
                setChoice (proc, "rMode", (float) mode.fromFirstOccurrenceOf (":", false, false).getIntValue());
            if (mode.startsWith ("riser:"))
            {
                setChoice (proc, "sType", (float) mode.fromFirstOccurrenceOf (":", false, false).getIntValue());
                setChoice (proc, "riser", 1.f);
            }
        }
        setChoice (proc, "autoBars", argc > 4 ? juce::String (argv[4]).getFloatValue() : 3.f);
        proc.prepareToPlay (kRate, kBlock);
        proc.apvts.getParameter ("autoStart")->setValueNotifyingHost (1.f);
        const int lat = proc.getLatencySamples();
        const int total = (int) std::lround (40.0 * kSpb) + lat;
        juce::AudioBuffer<float> out (2, total), buf (2, kBlock);
        juce::MidiBuffer midi;
        for (int pos = 0; pos + kBlock <= total; pos += kBlock)
        {
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < kBlock; ++k)
                    buf.setSample (c, k, src.getSample (c, (pos + k) % juce::jmin (src.getNumSamples(), (int) std::lround (16.0 * kSpb))));
            head.ppq = pos / kSpb; head.playing = true;
            proc.processBlock (buf, midi);
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < kBlock; ++k)
                    if (pos + k - lat >= 0) out.setSample (c, pos + k - lat, buf.getSample (c, k));
        }
        writeWav (juce::File (argv[3]), out);
        return 0;
    }
    const juce::File outDir = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "check-output");
    outDir.createDirectory();
    outDir.getChildFile ("previews").createDirectory();

    juce::String report;
    int failures = 0;
    // optional second argument: run only some sections, e.g. "presets,onsets,beatone" (for quick
    // local runs; the CI always runs everything)
    const juce::String only = argc > 2 ? juce::String (argv[2]) : juce::String();
    auto want = [&] (const char* k) { return only.isEmpty() || only.contains (k); };
    const int presetCount = only.contains ("first8") ? 8 : kNumPresets; // "first8": a quick look at the first presets
    for (int i = 0; i < presetCount && (want ("presets") || only.contains ("first8")); ++i)
    {
        juce::AudioBuffer<float> audio;
        const bool preview = i < 15;
        auto r = runPreset (i, preview ? &audio : nullptr);
        // second pass on a loud, mastered-level track (peaks near -1 dBFS)
        gInputGain = 0.9f;
        auto hot = runPreset (i, nullptr);
        gInputGain = 0.5f;
        r.notes << " | HOT INPUT: " << hot.notes.fromFirstOccurrenceOf ("dry peak", true, false).upToFirstOccurrenceOf (", repeat", false, false)
                                                .upToFirstOccurrenceOf (", drop", false, false);
        if (! hot.ok) r.fail ("on a loud track: " + hot.notes.upToFirstOccurrenceOf ("dry peak", false, false));
        // third pass on a breakdown (no drums, sidechained pads): the case where a beat repeat can go quiet
        gLoopKind = 1;
        auto bd = runPreset (i, nullptr);
        gLoopKind = 0;
        r.notes << " | BREAKDOWN: " << bd.notes.fromFirstOccurrenceOf ("quietest", true, false).upToFirstOccurrenceOf (";", false, false);
        if (! bd.ok) r.fail ("on a breakdown: " + bd.notes.upToFirstOccurrenceOf ("quietest", false, false));
        const auto line = juce::String (i + 1).paddedLeft ('0', 2) + ". " + juce::String (kPresets[i].name).paddedRight (' ', 28)
                          + (r.ok ? "  OK    " : "  FAIL  ") + r.notes;
        std::printf ("%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! r.ok) ++failures;
        if (preview)
            writeWav (outDir.getChildFile ("previews").getChildFile (juce::String (i + 1).paddedLeft ('0', 2) + " "
                                                                      + kPresets[i].name + ".wav"), audio);
    }
    if (want ("transparency"))
    {
        auto t = checkTransparency();
        const auto line = juce::String ("TRANSPARENCY (idle, loud master)  ") + (t.ok ? "OK    " : "FAIL  ") + t.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << "\n" << line << "\n";
        if (! t.ok) ++failures;
    }
    if (want ("timing"))
    {
        auto tm = checkTiming();
        const auto line = juce::String ("TIMING (impact on the 1)          ") + (tm.ok ? "OK    " : "FAIL  ") + tm.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! tm.ok) ++failures;
    }
    if (want ("onsets"))
    {
        auto og = checkOnsets();
        const auto line = juce::String ("ON THE GRID (what you hear)       ") + (og.ok ? "OK    " : "FAIL  ") + og.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! og.ok) ++failures;
    }
    if (want ("impact"))
    {
        auto ib = checkImpactBlend();
        const auto line = juce::String ("IMPACT BLEND (drop not buried)    ") + (ib.ok ? "OK    " : "FAIL  ") + ib.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! ib.ok) ++failures;
    }
    if (want ("beatone"))
    {
        auto b1 = checkBeatOne();
        const auto line = juce::String ("BUILD START HELD TO THE DROP       ") + (b1.ok ? "OK    " : "FAIL  ") + b1.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! b1.ok) ++failures;
    }
    if (want ("cleandrop"))
    {
        auto cd = checkCleanDrop();
        const auto line = juce::String ("CLEAN DROP (track back on the 1)  ") + (cd.ok ? "OK    " : "FAIL  ") + cd.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! cd.ok) ++failures;
    }
    if (want ("liftpresets"))
    {
        auto lp = checkPresetsAfterLifts();
        const auto line = juce::String ("PRESETS AFTER LIFTS               ") + (lp.ok ? "OK    " : "FAIL  ") + lp.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! lp.ok) ++failures;
    }
    if (want ("knob"))
    {
        auto kd = checkKnobDivisions();
        const auto line = juce::String ("KNOB DIVISIONS (parked, endless)  ") + (kd.ok ? "OK    " : "FAIL  ") + kd.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! kd.ok) ++failures;
    }
    if (want ("badinput"))
    {
        auto bi = checkBadInput();
        const auto line = juce::String ("NaN / INF IN                      ") + (bi.ok ? "OK    " : "FAIL  ") + bi.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! bi.ok) ++failures;
    }
    if (want ("keys"))
    {
        auto k = checkKeys();
        const auto line = juce::String ("SONG KEY (impact in tune)         ") + (k.ok ? "OK    " : "FAIL  ") + k.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! k.ok) ++failures;
    }
    if (want ("keys"))
    {
        // the impact must also be in tune at 44.1 kHz
        setRate (44100.0, 128.0);
        auto k = checkKeys();
        setRate (48000.0, 128.0);
        const auto line = juce::String ("SONG KEY at 44.1 kHz              ") + (k.ok ? "OK    " : "FAIL  ") + k.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! k.ok) ++failures;
    }
    if (want ("matrix"))
    {
        report << "\nEXTENDED CHECKS (each run: landing on the exact sample, impact there, every repeat slice on the grid\n"
                  "and exactly on the even 1/4-1/8-1/16-1/32 step plan, the repeat never leaving the mix,\n"
                  "no 1/16 note more than 12 dB under the track, never above -0.3 dBFS, at most 6 dB limiting,\n"
                  "no NaN, output identical to the input while idle)\n";
        auto addM = [&] (const juce::String& title, const MatrixStats& st)
        {
            const auto line = st.line (title);
            std::printf ("\n%s\n", line.toRawUTF8());
            report << line << "\n";
            if (st.passed != st.runs) ++failures;
        };
        addM ("EVERY PRESET x EVERY LENGTH", matrixPresetsLengths());
        addM ("RATES x BLOCKS x TEMPOS x METERS", matrixConditions());
        addM ("HOST EVENTS DURING A BUILD", matrixBehaviour());
    }
    if (want ("renders"))
    {
        // renders: every preset at 2 and 4 bars on the test song (a bar of song, the build, 2 bars after)
        const auto dir = outDir.getChildFile ("renders");
        dir.createDirectory();
        int bad = 0;
        for (int i = 0; i < kNumPresets; ++i)
            for (int li : { 1, 2 })
            {
                Sc sc;
                sc.preset = i; sc.barsIdx = li; sc.loopKind = 2; sc.render = true; sc.seed = (juce::uint32) (9000 + i);
                sc.name = "render " + condName (sc);
                auto o = runScenario (sc);
                if (! o.ok) { ++bad; report << "  render failed: " << sc.name << ": " << o.why << "\n"; }
                writeWav (dir.getChildFile (juce::String (i + 1).paddedLeft ('0', 3) + " " + juce::String (kPresets[i].name)
                                                .replaceCharacters ("/\\:*?\"<>|", "---------")
                                            + " - " + juce::String (kBarsFor[li]) + " bars.wav"), o.audio);
            }
        const auto line = juce::String ("RENDERS (200 WAVs on the test song) ") + (bad == 0 ? "OK    " : "FAIL  ")
                          + juce::String (200 - bad) + "/200 also passed every check above";
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (bad != 0) ++failures;
    }

    // Interface screenshots: preset 1, stopped 60% into its build, in every colour scheme
    // PRESET MENU (the real interface): click the Preset dropdown with real mouse events, again
    // and again with Lifts in between. Every click must open the menu, and choosing from it (the
    // same function the menu calls) must load the preset and leave the box ready for the next
    // click. (The owner saw the dropdown stop opening after one use: the custom menu never told
    // the box it had closed.) A test process cannot keep a menu window open, so the menu is
    // closed by JUCE or by the test after each click.
    if (want ("combos"))
    {
        const auto r = checkCombos();
        const auto line = juce::String ("EVERY KNOB x EVERY SETTING       ") + (r.ok ? "OK    " : "FAIL  ") + r.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! r.ok) ++failures;
    }
    if (want ("presetmenu"))
    {
        // the owner's rule (2026-12-12): presets must show and work however many times the plugin has
        // been used in a session. 3 instances alive at once, each editor closed and reopened 4 times,
        // 4 real clicks per opening with a Lift (and a host preset change) between them.
        Result r;
        auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
        std::vector<std::unique_ptr<SkyliftProcessor>> procs;
        for (int n = 0; n < 3; ++n)
        {
            procs.push_back (std::make_unique<SkyliftProcessor>());
            runPreset (n, nullptr, procs.back().get(), 0.6);
        }
        int opened = 0, loaded = 0, shown = 0, clicks = 0, k = 0;
        for (int open = 0; open < 4; ++open)
            for (size_t n = 0; n < procs.size(); ++n)
            {
                auto& proc = *procs[n];
                proc.apvts.state.setProperty ("look", (int) ((n + (size_t) open) % 3), nullptr); // every look: skin, compact, classic
                std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
                pump (60);
                PresetBox* box = nullptr;
                for (auto* c : ed->getChildren())
                    if (auto* pb = dynamic_cast<PresetBox*> (c)) box = pb;
                if (box == nullptr) { r.fail ("preset box not found"); break; }
                // the box shows the preset the host / last session left
                if (box->getSelectedId() != (int) proc.apvts.getRawParameterValue ("preset")->load() + 1)
                    r.fail ("instance " + juce::String ((int) n + 1) + ", opening " + juce::String (open + 1) + ": the box shows the wrong preset");
                for (int c4 = 0; c4 < 4; ++c4, ++k)
                {
                    ++clicks;
                    auto* lift = proc.apvts.getParameter ("autoStart"); // a Lift between uses, like a real session
                    lift->setValueNotifyingHost (lift->getValue() > 0.5f ? 0.f : 1.f);
                    runPreset ((int) ((k * 7) % kNumPresets), nullptr, &proc, 0.05); // audio runs on
                    if (k % 5 == 4) // the host (automation) changes the preset: the box must follow
                    {
                        const int hp = 1 + (k * 11) % kNumPresets;
                        setChoice (proc, "preset", (float) hp);
                        proc.handleUpdateNowIfNeeded();
                        pump (40);
                        if (box->getSelectedId() != hp + 1) r.fail ("click " + juce::String (clicks) + ": the box did not show the host's preset");
                    }
                    pump (20);
                    const int before = box->opens;
                    const auto centre = box->getLocalBounds().getCentre().toFloat();
                    auto src = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    juce::MouseEvent down (src, centre, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.f, 0.f, 0.f, 0.f, 0.f,
                                           box, box, now, centre, now, 1, false);
                    juce::MouseEvent up (src, centre, juce::ModifierKeys(), 1.f, 0.f, 0.f, 0.f, 0.f, box, box, now, centre, now, 1, false);
                    box->mouseDown (down);
                    box->mouseUp (up);
                    pump (60);
                    if (box->opens == before) { r.fail ("click " + juce::String (clicks) + ": the preset menu did not open"); continue; }
                    ++opened;
                    if (box->lastItems == kNumPresets) ++shown;
                    else r.fail ("click " + juce::String (clicks) + ": the menu listed " + juce::String (box->lastItems) + " presets");
                    juce::PopupMenu::dismissAllActiveMenus();
                    pump (30);
                    const int want = 1 + (k * 13 + 4) % kNumPresets; // preset number
                    if (k % 3 != 2) box->menuFinished (want + 1);    // chosen (item id = preset + 1)
                    else { box->menuFinished (0); continue; }        // or closed without a choice
                    pump (30);
                    if (box->isPopupActive()) r.fail ("pick " + juce::String (clicks) + ": the box still thinks its menu is open");
                    if ((int) proc.apvts.getRawParameterValue ("preset")->load() == want
                        && std::abs (proc.apvts.getRawParameterValue ("filter")->load() - kPresets[want - 1].fAmt) < 1.0e-4f)
                        ++loaded;
                    else
                        r.fail ("pick " + juce::String (clicks) + ": preset " + juce::String (want) + " not loaded");
                }
                ed.reset();
                pump (20);
            }
        r.notes << "3 instances, each editor reopened 4 times, " << clicks << " real clicks with Lifts and host preset changes between: "
                << "menu opened " << opened << " times, all " << kNumPresets << " presets listed " << shown << " times, "
                << loaded << " presets loaded";
        const auto line = juce::String ("PRESET MENU (real clicks)         ") + (r.ok ? "OK    " : "FAIL  ") + r.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! r.ok) ++failures;
    }

    // the report is written after every check (the release-gate checks above included)
    report << "\n" << (failures == 0 ? "ALL CHECKS PASSED" : juce::String (failures) + " CHECK(S) FAILED") << "\n";
    outDir.getChildFile ("report.txt").replaceWithText (report);
    // the deterministic part (no CPU timings) plus a fingerprint of every output sample: the CI
    // runs the whole check twice and requires this file to be identical
    outDir.getChildFile ("results.txt").replaceWithText (stripCpu (report) + "\nAUDIO FINGERPRINT " + juce::String::toHexString ((juce::int64) gDigest) + "\n");
    std::printf ("\n%s\n", failures == 0 ? "ALL PRESETS PASSED" : (juce::String (failures) + " PRESET(S) FAILED").toRawUTF8());

    if (want ("ui"))
    {
        SkyliftProcessor proc;
        runPreset (0, nullptr, &proc, 0.6);
        // the Ascend skin and the compact strip (at their default sizes and at 2x for Retina), then
        // the 14 classic colour schemes
        int shots = 0;
        auto shoot = [&] (juce::AudioProcessorEditor& ed, const juce::String& name, float scale)
        {
            const auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, scale);
            const auto png = outDir.getChildFile (name);
            png.deleteFile();
            juce::FileOutputStream os (png);
            juce::PNGImageFormat().writeImageToStream (img, os);
            ++shots;
        };
        for (int lk : { 1, 2 })
        {
            proc.apvts.state.setProperty ("look", lk, nullptr);
            std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
            juce::MessageManager::getInstance()->runDispatchLoopUntil (600);
            shoot (*ed, lk == 1 ? "interface.png" : "interface-compact.png", 1.f);
            shoot (*ed, lk == 1 ? "interface-2x.png" : "interface-compact-2x.png", 2.f);
        }
        proc.apvts.state.setProperty ("look", 0, nullptr);
        for (int t = 0; t < kNumThemes; ++t)
        {
            proc.apvts.state.setProperty ("theme", t, nullptr);
            std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
            ed->setSize (960, 640);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (t == 0 ? 600 : 150); // let the display timer catch up
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            ++shots;
            const auto png = outDir.getChildFile ("interface-classic-" + juce::String (t + 1).paddedLeft ('0', 2) + " "
                                                               + juce::String (kThemes[t].name) + ".png");
            png.deleteFile();
            juce::FileOutputStream os (png);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }
        std::printf ("wrote %d interface screenshots\n", shots);
    }

    return failures == 0 ? 0 : 1;
}
