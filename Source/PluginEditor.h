#pragma once

#include "PluginProcessor.h"
#include "SkyliftLookAndFeel.h"
#include "PortalView.h"

class SkyliftEditor : public juce::AudioProcessorEditor,
                      private juce::Timer
{
public:
    explicit SkyliftEditor (SkyliftProcessor&);
    ~SkyliftEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void setThemeIndex (int idx);
    void showThemeMenu();
    void flipParam (const char* id);
    void drawLogo (juce::Graphics&);

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    SkyliftLookAndFeel laf;
    SkyliftProcessor& proc;
    int themeIdx = 0;

    PortalView portal;
    juce::Slider build, filter, repeat, riser, impact, snare, space;
    juce::ComboBox presetBox, barsBox, curveBox, snapBox, fBox, rBox, sBox, iBox, snBox, spBox;
    juce::TextButton startBtn { "AUTO BUILD" }, dropBtn { "DROP" };

    std::unique_ptr<SA> buildA, filterA, repeatA, riserA, impactA, snareA, spaceA;
    std::unique_ptr<CA> presetA, barsA, curveA, snapA, fA, rA, sA, iA, snA, spA;

    float sc = 1.f;
    float level = 0.f;
    int state = 0;
    bool synced = false;
    bool wasDriving = false;
    float portalDt = 0.f, lastStartLit = -1.f, lastDropLit = -1.f, shownLevel = -1.f;
    int quietTicks = 0;
    int lastOnsets = 0, lastDrops = 0;
    double lastTick = 0.0;
    int blink = 0;
    juce::Rectangle<float> cards[6], logoRect, statusChip, meterBar;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkyliftEditor)
};
