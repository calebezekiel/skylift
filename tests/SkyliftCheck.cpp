// Headless check for Skylift, run on GitHub (see the "check" job in .github/workflows/build.yml).
//
// For every preset it plays a test drum loop at 128 BPM through the plugin, presses LIFT
// in the first bar, and checks that:
//   - the build starts on the next bar line and drops by itself exactly where it ends
//   - the beat repeat starts on the first beat of the build (presets that use one)
//   - the snare roll starts on the build's first beat and speeds up
//   - the output never clips past the limiter and never goes NaN / infinite
// It also writes WAV previews of the first 15 presets and a screenshot of the interface mid-build.
// Exit code 0 = every check passed.

#include <juce_audio_utils/juce_audio_utils.h>
#include "../Source/PluginProcessor.h"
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
        int drops0 = proc->dropCount.load(), snares0 = proc->snareHits.load();
        double firstStage = -1.0, firstSnare = -1.0, dropAt = -1.0;
        float peak = 0.f, maxShown = 0.f, dryPeak = 0.f, buildPeak = 0.f;
        float minGain = 1.f;
        double cpuSeconds = 0.0;
        bool bad = false;
        std::vector<double> snareTimes;
        static const double firstSlice[9] = { 0, 1.0, 2.0 / 3.0, 0.5, 0.25, 0.125, 0.25, 1.0, 2.0 };
        const bool hasRepeat = pr.rep != 0 && pr.rAmt > 0.f && pr.impact != 0;
        const double finalBeats = std::max (1.0, firstSlice[pr.rep]);
        const double finalStart = dropPpq - finalBeats;
        double firstFinal = -1.0, dryEnergy = 0.0, lateEnergy = 0.0;
        long dryN = 0, lateN = 0;
        int stageLate = 0;
        double hitIn = 0.0, hitOut = 0.0; // bright energy just after the drop: input vs output
        // dropout check: level of every 1/16 note from the start of the build to a bar after the landing,
        // output vs the same 1/16 of the dry track (the output is compared after the plugin's latency)
        const int lat = proc->getLatencySamples();
        const double win = kSpb / 4.0;
        const int startS = (int) std::lround (startPpq * kSpb);
        const int nWin = (int) ((dropPpq + 4.0 - startPpq) * 4.0);
        std::vector<double> wIn ((size_t) nWin, 0.0), wOut ((size_t) nWin, 0.0);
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
            const bool lateWindow = head.ppq >= startPpq + 0.75 * (dropPpq - startPpq) && (pos + n) / kSpb <= finalStart;
            const bool hitWindow = head.ppq >= dropPpq - 1.0e-6 && head.ppq < dropPpq + 0.5;
            auto bright = [&] { double e = 0.0; for (int c = 0; c < 2; ++c) for (int s = 1; s < n; ++s) { const double d = buf.getSample (c, s) - buf.getSample (c, s - 1); e += d * d; } return e; };
            if (hitWindow) hitIn += bright();
            addWin (wIn, pos);
            const auto t0 = juce::Time::getHighResolutionTicks();
            proc->processBlock (buf, midi);
            if (hitWindow) hitOut += bright();
            addWin (wOut, pos - lat);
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
            if (firstFinal < 0 && proc->finalPhraseOn.load()) firstFinal = head.ppq;
            if (lateWindow)
            {
                for (int s = 0; s < n; ++s) { lateEnergy += buf.getSample (0, s) * buf.getSample (0, s); ++lateN; }
                stageLate = proc->repeatStage.load();
            }
            const int sh = proc->snareHits.load();
            if (sh != snares0)
            {
                if (firstSnare < 0) firstSnare = head.ppq;
                for (int k = snares0; k < sh; ++k) snareTimes.push_back (head.ppq);
                snares0 = sh;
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
                    const double db = 10.0 * std::log10 ((wOut[(size_t) k] + 1.0e-12) / wIn[(size_t) k]);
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
        if (pr.rep != 0 && pr.rep != 6 && pr.rAmt > 0.f)
        {
            const double expect = startPpq + firstSlice[pr.rep];
            if (firstStage < 0) res.fail ("repeat never started");
            else if (firstStage > expect + 2.0 * blockBeats)
                res.fail ("repeat started late at beat " + juce::String (firstStage, 2) + " (expected " + juce::String (expect, 2) + ")");
        }

        // beat repeat keeps going to the end, then the grabbed phrase plays once at normal speed,
        // starting one phrase before the drop; and the last quarter stays audible
        if (hasRepeat && stopAtFraction > 1.0)
        {
            if (stageLate <= 0) res.fail ("repeat stopped before the end of the build");
            if (firstFinal < 0) res.fail ("no final phrase");
            else if (! (firstFinal <= finalStart + 1.0e-6 && finalStart < firstFinal + blockBeats))
                res.fail ("final phrase at beat " + juce::String (firstFinal, 3) + ", expected " + juce::String (finalStart));
            const double rel = 10.0 * std::log10 ((lateEnergy / juce::jmax (1L, lateN) + 1.0e-12) / (dryEnergy / juce::jmax (1L, dryN) + 1.0e-12));
            if (rel < -12.0) res.fail ("last quarter of the build is " + juce::String (rel, 1) + " dB below the dry track");
            res.notes << "late level " << juce::String (rel, 1) << " dB vs dry, final phrase from bar " << juce::String (firstFinal / 4.0 + 1.0, 2) << "; ";
        }

        if (pr.snare != 0 && pr.snAmt > 0.f)
        {
            if (firstSnare < 0) res.fail ("snare never hit");
            else if (std::abs (firstSnare - startPpq) > blockBeats)
                res.fail ("first snare at beat " + juce::String (firstSnare, 2));
            // it must speed up: more hits in the last quarter of the build than in the first quarter
            if (stopAtFraction > 1.0)
            {
                int early = 0, late = 0;
                const double len = dropPpq - startPpq;
                for (double t : snareTimes)
                {
                    if (t < startPpq + len * 0.25) ++early;
                    else if (t >= startPpq + len * 0.75 && t < dropPpq) ++late;
                }
                if (late <= early) res.fail ("snare does not speed up (" + juce::String (early) + " vs " + juce::String (late) + ")");
                res.notes << "snare hits " << (int) snareTimes.size() << " (first quarter " << early << ", last quarter " << late << "); ";
            }
        }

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
    //   - every snare hit is on the host grid (the first sample at or after a straight 1/32 line),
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
        int snareHits = 0;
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
            const int h = proc.snareHits.load();
            for (; hitsSeen < h; ++hitsSeen) hits.push_back (proc.snareHitLog[hitsSeen % 256]);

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

        // ---- snare: every hit on the grid, inside the build, the roll starting on its first sample ----
        const auto& pr0 = kPresets[sc.preset];
        res.snareHits = (int) hits.size();
        bool firstChecked = false;
        for (juce::int64 hs : hits)
        {
            if (hs < 0 || hs >= total) { res.fail ("snare hit outside the run"); break; }
            const double hp = ppqS[(size_t) hs];
            if (std::isnan (hp)) { res.fail ("snare hit while the transport was stopped"); break; }
            const double ppsH = (hs + 1 < total && ! std::isnan (ppqS[(size_t) hs + 1])) ? ppqS[(size_t) hs + 1] - hp
                                                                                          : bpm / 60.0 / sc.sr;
            auto onGrid = [&] (double u)
            {
                const double d = hp - std::floor (hp / u + 1.0e-6) * u;
                return d >= -1.0e-7 && d <= std::abs (ppsH) * 1.0001 + 1.0e-9;
            };
            if (! onGrid (0.125))
            { res.fail ("snare hit off the grid at beat " + juce::String (hp, 5)); break; }
            const double endPpq = expectLand ? land : (eventPpq >= 0.0 ? eventPpq : land);
            if (hp < start - 1.0e-6 || (hp > endPpq + 1.0e-6 && ! jumpDone))
            { res.fail ("snare hit outside the build at beat " + juce::String (hp, 4)); break; }
            if (! firstChecked)
            {
                firstChecked = true;
                if (! retro && pr0.snare != 0 && pr0.snAmt > 0.f && ! (hp >= start - 1.0e-9 && hp - start <= std::abs (ppsH) * 1.0001))
                    res.fail ("snare roll did not start on the build's first sample (first hit at beat " + juce::String (hp, 4) + ")");
            }
        }
        if (pr0.snare != 0 && pr0.snAmt > 0.f && expectLand && hits.empty())
            res.fail ("snare never played");

        // ---- dropouts: every 1/16 note from the start of the build to a bar after the landing ----
        {
            const double endPpq = (expectLand ? land : (eventPpq >= 0.0 ? eventPpq : land)) + barBeats;
            const int nWin = std::max (1, (int) std::ceil ((endPpq - start) * 4.0));
            std::vector<double> wIn ((size_t) nWin, 0.0), wOut ((size_t) nWin, 0.0);
            for (juce::int64 i = 0; i < total; ++i)
            {
                const double pi = ppqS[(size_t) i];
                if (! std::isnan (pi))
                {
                    const int k = (int) std::floor ((pi - start) * 4.0);
                    if (k >= 0 && k < nWin) wIn[(size_t) k] += inL[(size_t) i] * inL[(size_t) i] + inR[(size_t) i] * inR[(size_t) i];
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
            for (int k = 0; k < nWin; ++k)
                if (wIn[(size_t) k] > 1.0e-6)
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
        long snareHits = 0;
        juce::StringArray failures;
        void add (const Sc& sc, const ScOut& o)
        {
            ++runs;
            worstLimit = std::max (worstLimit, o.maxLimitDb);
            quietest = std::min (quietest, o.quietest);
            snareHits += o.snareHits;
            if (o.ok) ++passed;
            else if (failures.size() < 120) failures.add (sc.name + ": " + o.why);
        }
        juce::String line (const juce::String& title) const
        {
            juce::String s = title.paddedRight (' ', 34) + (passed == runs ? "OK    " : "FAIL  ")
                             + juce::String (passed) + "/" + juce::String (runs) + " pass; "
                             + juce::String (snareHits) + " snare hits all on the grid" + (passed == runs ? "" : " (see failures)")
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

    // SNARE DRY: the snare roll must never go through the echo or reverb (an echo of a roll puts
    // extra hits off the beat). Silent input, nothing but the snare: the output with every Space
    // type at full must be bit-identical to the output with Space off, for every roll type, and
    // silent until the first hit (+ latency). Also every hit is on a straight 1/8..1/32 line.
    Result checkSnareDry()
    {
        Result res;
        int runs = 0, hitsAll = 0;
        auto run = [&] (int snType, int spType, std::vector<float>& out, std::vector<juce::int64>& hits, int& lat)
        {
            SkyliftProcessor proc;
            TestHead head;
            proc.setPlayHead (&head);
            proc.setPlayConfigDetails (2, 2, kRate, kBlock);
            setChoice (proc, "preset", 1.f);
            proc.handleUpdateNowIfNeeded();
            proc.prepareToPlay (kRate, kBlock);
            for (auto* id : { "fType", "rMode", "sType", "iType" }) setChoice (proc, id, 0.f);
            for (auto* id : { "filter", "repeat", "riser", "impact", "build" }) setChoice (proc, id, 0.f);
            setChoice (proc, "autoBars", 1.f);         // 2 bars
            setChoice (proc, "snType", (float) snType);
            setChoice (proc, "snare", 1.f);
            setChoice (proc, "spType", (float) spType);
            setChoice (proc, "space", spType > 0 ? 1.f : 0.f);
            lat = proc.getLatencySamples();
            const juce::int64 total = (juce::int64) std::llround (8.0 * kSpb) + lat;
            juce::AudioBuffer<float> buf (2, kBlock);
            juce::MidiBuffer midi;
            int seen = 0;
            buf.setSize (2, 0, false, false, true);
            proc.processBlock (buf, midi); // running before LIFT is pressed (the first block reads the controls)
            buf.setSize (2, kBlock, false, false, true);
            for (juce::int64 pos = 0; pos < total; pos += kBlock)
            {
                if (pos == 0)
                {
                    auto* a = proc.apvts.getParameter ("autoStart");
                    a->setValueNotifyingHost (a->getValue() > 0.5f ? 0.f : 1.f);
                }
                buf.clear();
                head.ppq = (double) pos / kSpb; head.playing = true;
                proc.processBlock (buf, midi);
                for (int s = 0; s < kBlock; ++s) out.push_back (buf.getSample (0, s) + buf.getSample (1, s));
                const int h = proc.snareHits.load();
                for (; seen < h; ++seen) hits.push_back (proc.snareHitLog[seen % 256]);
            }
            out.resize ((size_t) total);
        };
        for (int sn = 1; sn <= 5; ++sn)
        {
            std::vector<float> ref; std::vector<juce::int64> refHits; int lat = 0;
            run (sn, 0, ref, refHits, lat);
            if (refHits.empty()) { res.fail ("roll " + juce::String (sn) + ": no hits"); continue; }
            hitsAll += (int) refHits.size();
            for (auto h : refHits)
            {
                const double beat = (double) h / kSpb;
                const double d = beat - std::floor (beat / 0.125 + 1.0e-6) * 0.125;
                if (d > 1.0 / kSpb + 1.0e-9) { res.fail ("roll " + juce::String (sn) + ": hit off the 1/32 grid at beat " + juce::String (beat, 5)); break; }
            }
            for (size_t i = 0; i < (size_t) (refHits.front() + lat) && i < ref.size(); ++i)
                if (ref[i] != 0.f) { res.fail ("roll " + juce::String (sn) + ": sound before the first hit"); break; }
            for (int sp : { 1, 2, 3, 4, 5 })
            {
                std::vector<float> o; std::vector<juce::int64> oh; int l2 = 0;
                run (sn, sp, o, oh, l2);
                ++runs;
                if (oh != refHits) { res.fail ("roll " + juce::String (sn) + " space " + juce::String (sp) + ": hits moved"); continue; }
                float worst = 0.f; size_t at = 0;
                for (size_t i = 0; i < o.size(); ++i)
                    if (std::abs (o[i] - ref[i]) > worst) { worst = std::abs (o[i] - ref[i]); at = i; }
                if (worst > 1.0e-6f)
                    res.fail ("roll " + juce::String (sn) + " space " + juce::String (sp) + ": snare changed by the space effect at beat "
                              + juce::String ((double) at / kSpb, 3));
            }
        }
        res.notes << runs << " runs, " << hitsAll << " hits: every hit on a straight 1/32 line, the roll dry (no echo or reverb of a hit)";
        return res;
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
        const int F = 64;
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
        for (size_t k = std::max<size_t> (k0, 5); k < k1; ++k)
        {
            double prev = 0.0;
            for (size_t q = k - 4; q < k; ++q) prev = std::max (prev, e[q]);
            if (e[k] < 0.02 * eMax || e[k] < 4.0 * prev) continue; // only clear, sharp hits (kick, clap, snare)
            ++r.onsets;
            const double c = (double) (k * F) + 0.5 * F - lat;
            const double dist = std::abs (c - std::round (c / unit) * unit);
            if (dist > 160.0)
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
        const auto bad7 = onsetsFor (0, 7);
        gLoopKind = 0;
        if (bad.off == 0) res.fail ("detector did not flag a triplet repeat");
        res.notes << (kNumPresets - failed) << "/" << kNumPresets << " presets: all " << onsets
                  << " hits in the output on a straight 1/32 line (within 3.3 ms); detector check: a triplet repeat shows "
                  << bad.off << " off-grid hits of " << bad.onsets << ", a pitch-up repeat " << bad7.off << " of " << bad7.onsets;
        return res;
    }
}


int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File outDir = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "check-output");
    outDir.createDirectory();
    outDir.getChildFile ("previews").createDirectory();

    juce::String report;
    int failures = 0;
    for (int i = 0; i < kNumPresets; ++i)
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
    {
        auto t = checkTransparency();
        const auto line = juce::String ("TRANSPARENCY (idle, loud master)  ") + (t.ok ? "OK    " : "FAIL  ") + t.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << "\n" << line << "\n";
        if (! t.ok) ++failures;
    }
    {
        auto tm = checkTiming();
        const auto line = juce::String ("TIMING (impact on the 1)          ") + (tm.ok ? "OK    " : "FAIL  ") + tm.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! tm.ok) ++failures;
    }
    {
        auto og = checkOnsets();
        const auto line = juce::String ("ON THE GRID (what you hear)       ") + (og.ok ? "OK    " : "FAIL  ") + og.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! og.ok) ++failures;
    }
    {
        auto sd = checkSnareDry();
        const auto line = juce::String ("SNARE DRY (no echo, on the grid)  ") + (sd.ok ? "OK    " : "FAIL  ") + sd.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! sd.ok) ++failures;
    }
    {
        auto k = checkKeys();
        const auto line = juce::String ("SONG KEY (impact in tune)         ") + (k.ok ? "OK    " : "FAIL  ") + k.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! k.ok) ++failures;
    }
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
    {
        report << "\nEXTENDED CHECKS (each run: landing on the exact sample, impact there, every snare hit on the grid,\n"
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
    report << "\n" << (failures == 0 ? "ALL CHECKS PASSED" : juce::String (failures) + " CHECK(S) FAILED") << "\n";
    outDir.getChildFile ("report.txt").replaceWithText (report);
    // the deterministic part (no CPU timings) plus a fingerprint of every output sample: the CI
    // runs the whole check twice and requires this file to be identical
    outDir.getChildFile ("results.txt").replaceWithText (stripCpu (report) + "\nAUDIO FINGERPRINT " + juce::String::toHexString ((juce::int64) gDigest) + "\n");
    std::printf ("\n%s\n", failures == 0 ? "ALL PRESETS PASSED" : (juce::String (failures) + " PRESET(S) FAILED").toRawUTF8());

    // Interface screenshots: preset 1, stopped 60% into its build, in every colour scheme
    {
        SkyliftProcessor proc;
        runPreset (0, nullptr, &proc, 0.6);
        for (int t = 0; t < kNumThemes; ++t)
        {
            proc.apvts.state.setProperty ("theme", t, nullptr);
            std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
            ed->setSize (960, 640);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (t == 0 ? 600 : 150); // let the display timer catch up
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            const auto png = outDir.getChildFile (t == 0 ? juce::String ("interface.png")
                                                         : "interface-" + juce::String (t + 1).paddedLeft ('0', 2) + " "
                                                               + juce::String (kThemes[t].name) + ".png");
            png.deleteFile();
            juce::FileOutputStream os (png);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }
        std::printf ("wrote %d interface screenshots\n", kNumThemes);
    }

    return failures == 0 ? 0 : 1;
}
