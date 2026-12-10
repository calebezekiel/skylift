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
#include <cstdio>

namespace
{
    constexpr double kRate = 48000.0;
    constexpr double kBpm = 128.0;
    constexpr int kBlock = 512;
    const double kSpb = 60.0 / kBpm * kRate; // samples per beat
    float gInputGain = 0.5f;               // test-loop level: 0.5 = a mix at about -7 dBFS
    double gLoopShift = 0.0;               // semitones: transposes the test loop's bass and chord (0 = A minor)
    int gLoopKind = 0;                     // 0 = club loop (kick on every beat); 1 = breakdown: no drums, pads ducked
                                           //     on every beat (sidechain), so the start of each beat is nearly silent

    struct TestHead : juce::AudioPlayHead
    {
        double ppq = 0.0;
        bool playing = true;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo i;
            i.setBpm (kBpm);
            i.setTimeSignature (TimeSignature { 4, 4 });
            i.setIsPlaying (playing);
            i.setPpqPosition (ppq);
            i.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
            return i;
        }
    };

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
            if (gLoopKind == 0)
            {
                const double kf = 50.0 + 100.0 * std::exp (-inBeat * 30.0);
                v += (float) (std::sin (juce::MathConstants<double>::twoPi * kf * inBeat) * std::exp (-inBeat * 9.0) * 0.6);
                if (beat % 2 == 1)
                    v += (r.nextFloat() * 2.f - 1.f) * (float) std::exp (-inBeat * 25.0) * 0.25f;
                v += (r.nextFloat() * 2.f - 1.f) * (float) std::exp (-tHalf * 60.0) * 0.08f;
            }
            // breakdown: louder pads, pumped by a sidechain that pulls them nearly silent on every beat
            const float padGain = gLoopKind == 0 ? 1.f : 2.5f * (float) (0.03 + 0.97 * (1.0 - std::exp (-inBeat * 10.0)));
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
        auto k = checkKeys();
        const auto line = juce::String ("SONG KEY (impact in tune)         ") + (k.ok ? "OK    " : "FAIL  ") + k.notes;
        std::printf ("\n%s\n", line.toRawUTF8());
        report << line << "\n";
        if (! k.ok) ++failures;
    }
    report << "\n" << (failures == 0 ? "ALL PRESETS PASSED" : juce::String (failures) + " PRESET(S) FAILED") << "\n";
    outDir.getChildFile ("report.txt").replaceWithText (report);
    std::printf ("\n%s\n", failures == 0 ? "ALL PRESETS PASSED" : (juce::String (failures) + " PRESET(S) FAILED").toRawUTF8());

    // Interface screenshot: preset 1, stopped 60% into its build
    {
        SkyliftProcessor proc;
        runPreset (0, nullptr, &proc, 0.6);
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
        ed->setSize (960, 810);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (600); // let the display timer catch up
        const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        const auto png = outDir.getChildFile ("interface.png");
        png.deleteFile();
        juce::FileOutputStream os (png);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::printf ("wrote %s\n", png.getFullPathName().toRawUTF8());
    }

    return failures == 0 ? 0 : 1;
}
