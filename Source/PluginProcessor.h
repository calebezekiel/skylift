#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <vector>

class SkyliftProcessor : public juce::AudioProcessor,
                         public juce::AudioProcessorValueTreeState::Listener,
                         public juce::AsyncUpdater
{
public:
    SkyliftProcessor();
    ~SkyliftProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Ascend"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Loading a preset (from the dropdown, or from a MIDI-mapped controller) copies its settings
    // into the other parameters.
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;

    juce::AudioProcessorValueTreeState apvts;
    // Read by the editor (written on the audio thread)
    std::atomic<float> buildLevel { 0.f };   // 0..1 build position
    std::atomic<float> inLevel { 0.f };      // input loudness (smoothed peak)
    std::atomic<float> inLow { 0.f };        // low band level
    std::atomic<float> inHigh { 0.f };       // high band level
    std::atomic<int>   onsetCount { 0 };     // increments on every detected hit in the input
    std::atomic<int>   dropCount { 0 };      // increments each time the impact fires
    std::atomic<juce::int64> dropSample { -1 }; // sample (counted since prepareToPlay) where the last impact started
    std::atomic<juce::int64> landSample { -1 }; // sample where the last build landed (impact or not)
    juce::int64 sliceLog[256] {};          // sample where each repeat slice started (ring, index = slice number % 256), for the check
    std::atomic<int>   autoState { 0 };      // 0 idle, 1 armed, 2 building, 3 at peak, 4 drop armed
    std::atomic<bool>  hostSynced { false }; // true while the host transport is running and giving beat positions
    std::atomic<bool>  autoDriving { false }; // true while Auto Build (or its drop cut) sets the build level
    std::atomic<int>   sliceCount { 0 };     // increments on every repeat slice start (for the check)
    std::atomic<int>   repeatStage { 0 };    // current beat-repeat step, 0 = not repeating
    std::atomic<bool>  lastBarOn { false }; // true in the last bar of a Lift build (nothing below 300 Hz)
    std::atomic<float> repeatUnitNow { 0.f }; // beats per repeat slice at the end of the last block (0 = none)
    std::atomic<int>   songRoot { -1 };      // root note heard in the last build (0 = C .. 11 = B), -1 = not sure

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setParam (const char* id, float plainValue);
    void applyPreset (int index);

    static constexpr int kMaxCh = 2;
    enum { P_build, P_filter, P_repeat, P_riser, P_impact, P_fType, P_rMode, P_sType, P_iType, P_curve, P_snap, P_autoBars, P_autoStart, P_drop, P_snType, P_snare, P_spType, P_space, P_division, kNumParams };
    std::atomic<float>* prm[kNumParams] {};

    double sr = 44100.0;
    int appliedPreset = 1;

    // ---- timing (host beats, or an internal clock when the host is stopped) ----
    double freePpq = 0.0;
    int lastSnapIdx = 0, lastStutIdx = 0;
    double lastSnapUnit = -1.0, lastStutUnit = -1.0;
    bool havePrev = false;
    double expectedPpq = 0.0;
    double lastSampleP = 0.0; // beat position of the last sample processed
    bool havePrevSample = false;

    // Beat repeat: rolling history of the dry input + a frozen loop slice
    std::vector<float> hist[kMaxCh], stut[kMaxCh];
    int histSize = 0, writePos = 0;
    int sliceLen = 0, stage = 0, lastRepeatMode = -1;
    double sliceRate = 1.0; // Octave arp: 2 = an octave up
    double stutPos = 0.0; // read position in the loop slice (fractional, so the loop can pitch up)
    int captureLen = 0; // length of the phrase grabbed when the repeats started
    int recPos = -1;    // a Lift build's own start recorded so far into stut (-1: not started)
    bool lastBar = false; // in the last bar of a Lift build: nothing below 300 Hz
    juce::dsp::StateVariableTPTFilter<float> lowCut1, lowCut2, lowCutM1, lowCutM2; // 300 Hz, 24 dB/octave, for the live bar
    juce::SmoothedValue<float> lowCutSm;
    bool lowCutFresh = true;
    juce::dsp::StateVariableTPTFilter<float> punchHp; // for the part of the repeat that skips the filter

    bool autoDropGap = false; // the drop cut that Auto Build fired is in progress (meter shows 100%)

    // Filters and swoosh noise
    juce::dsp::StateVariableTPTFilter<float> hpf, lpf, bpf, noiseF;

    juce::SmoothedValue<float> manualSm, stutMixSm, dropSnapSm, spaceSendSm;
    bool dropped = false; // since the last landing, until a new build: the track plays untouched
    juce::Random rng;
    int sliceAge = 0; // samples since the last repeat slice started (slice motion)

    // Auto-build / drop state
    double autoFrac = 0.0;
    // The build is locked to the host timeline: it runs from buildStartPpq for buildLen quarter notes,
    // so the impact always lands on the line where it ends.
    double buildStartPpq = 0.0, buildLen = 16.0;
    float releaseB = 0.f, releaseStep = 0.f; // LIFT pressed again: the build glides back out over 0.25 s
    bool wasPlaying = false;
    // Level guard: keeps the music within 6 dB of the dry track while building (never drops out)
    float guardIn = 0.f, guardMus = 0.f, guardX = 0.f, guardK = 0.f, guardG = 1.f, guardA = 0.001f, guardAtk = 0.01f, guardRel = 0.001f, guardFast = 0.01f, guardOut = 0.f, guardO = 0.01f, guardD = 0.f;
    bool autoActive = false, dropLatched = false, paramsInit = false;
    bool startPending = false, dropPending = false;
    double dropTarget = 0.0;
    float lastAutoVal = 0.f, lastDropVal = 0.f, lastBuild = 0.f;

    // Drop: short silent gap, then the impact sound
    int gapRemaining = 0, impactIdx = 0;
    bool impactActive = false;
    double impactT = 0.0, impactPhase = 0.0, risePhase = 0.0, risePhase2 = 0.0;
    double impactEnd = 0.0;
    // Song root detection: the dry input is low-passed, decimated, and run through one Goertzel
    // filter per note from B0 to B4 while a build plays; the impact boom is tuned to the winner.
    static constexpr int kKeyLo = 23, kKeyBins = 49; // MIDI 23 (B0, 31 Hz) .. 71 (B4)
    float keyLp1 = 0.f, keyLp2 = 0.f, keyLpA = 0.1f;
    float keyCoef[kKeyBins] {}, keyS1[kKeyBins] {}, keyS2[kKeyBins] {};
    double keyEnergy[12] {};
    int keyDecim = 8, keyDecCount = 0, keyWin = 4096, keyCount = 0;
    float impF0 = 0.f, impF1 = 0.f; // boom sweep of the impact now playing (tuned)
    void resetKeyDetect();
    int detectRoot() const;
    float crashLp[2] = { 0.f, 0.f }, crashLp2[2] = { 0.f, 0.f }, crashA = 0.3f;
    juce::Reverb impactVerb;
    // the riser made of the track (0.9): swell reverb, its rising high-pass, the endless rise
    juce::Reverb swellVerb;
    juce::dsp::StateVariableTPTFilter<float> swellHp;
    static constexpr int kShep = 7;
    double shepPh[kShep] {}, shepPos = 0.0, shepSemi = 9.0;
    int shepRoot = -1;
    float hitEnv = 0.f, hitAvg = 1.0e-4f;

    // Input analysis
    float lowState = 0.f, slowPeak = 0.f, smLevel = 0.f, smLow = 0.f, smHigh = 0.f;
    int sinceOnset = 0;

    // Snare roll voice

    // Space: reverb, ping-pong echo, stereo narrowing
    juce::Reverb reverb;
    std::vector<float> echo[kMaxCh];
    int echoSize = 0, echoPos = 0;
    float echoLp[kMaxCh] = { 0.f, 0.f };

    void startDrop (int iType, int gapSamples);
    void beginBuild (double startPpq, double lenBeats);
    void cancelBuild();
    void stopBuild();
    void fireImpact();

    // ---- output stage (built for the master bus) ----
    // When nothing is building, dropping or ringing out, the plugin is a true bypass: the output
    // is the input, sample for sample (only delayed by the limiter's lookahead, which the host
    // compensates), and the effect processing is skipped to save CPU. While it is active, a
    // lookahead peak limiter keeps the output at or below -0.3 dBFS without clipping.
public:
    static constexpr float kCeiling = 0.96605f;      // -0.3 dBFS
    std::atomic<float> limiterMinGain { 1.f };       // lowest limiter gain in the last block (for tests)
    std::atomic<bool>  bypassed { true };            // true while the plugin is passing audio untouched
private:
    int la = 1;                                      // lookahead in samples (1.5 ms)
    std::vector<float> dDry[kMaxCh], dWet[kMaxCh];   // la-sample delay lines
    int dPos = 0;
    std::vector<float> qVal;                         // sliding minimum of the needed gain (monotonic queue)
    std::vector<juce::int64> qIdx;
    int qHead = 0, qCount = 0;
    std::vector<float> boxBuf;                       // moving average of that minimum
    int boxPos = 0;
    double boxSum = 0.0;
    float limG = 1.f, relCoef = 0.f;
    juce::int64 sampleIdx = 0;
    bool wasIdle = true;
    juce::SmoothedValue<float> activeSm;             // 0 = bypass, 1 = effect (10 ms crossfade)
    void resetLimiter();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkyliftProcessor)
};
