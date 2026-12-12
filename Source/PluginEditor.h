#pragma once

#include "PluginProcessor.h"
#include "SkyliftLookAndFeel.h"
#include "PortalView.h"
#include "Presets.h"

// The preset box keeps the full flat list (so host automation and saved sessions map 1:1), but its
// menu shows the presets by category, plus a View All list. Item ids: 1 = Custom, preset i = i + 2.
class PresetBox : public juce::ComboBox
{
public:
    void showPopup() override
    {
        juce::PopupMenu menu;
        const int sel = getSelectedId();
        for (int c = 0; c < kNumPresetCategories; ++c)
        {
            juce::PopupMenu sub;
            bool has = false;
            for (int i = 0; i < kNumPresets; ++i)
                if (kPresets[i].cat == c)
                {
                    sub.addItem (i + 2, juce::String (i + 1) + ". " + kPresets[i].name, true, sel == i + 2);
                    has = has || sel == i + 2;
                }
            menu.addSubMenu (kPresetCategories[c], sub, true, nullptr, has);
        }
        menu.addSeparator();
        juce::PopupMenu all;
        for (int i = 0; i < kNumPresets; ++i)
            all.addItem (i + 2, juce::String (i + 1) + ". " + kPresets[i].name, true, sel == i + 2);
        menu.addSubMenu ("View All (" + juce::String (kNumPresets) + ")", all);

        menu.setLookAndFeel (&getLookAndFeel());
        lastItems = all.getNumItems();
        ++opens;
        juce::Component::SafePointer<PresetBox> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth()),
                            [safe] (int result)
                            {
                                if (safe != nullptr)
                                    safe->menuFinished (result);
                            });
    }

    // The menu closed (result 0 = dismissed). The box must be told its menu is gone: ComboBox only
    // opens a new menu while it thinks none is open, and a custom showPopup has to call hidePopup
    // itself (0.8 and earlier did not, so the dropdown stopped opening after its first use).
    void menuFinished (int result)
    {
        hidePopup();
        if (result > 0)
            setSelectedId (result);
    }

    int opens = 0; // menus shown (for the PRESET MENU check)
    int lastItems = 0; // presets listed in the last menu (for the check)
};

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
    void renderBackground (float physScale);
    void drawSpectrum (juce::Graphics&, juce::Rectangle<float> area, int seed, int shape);
    void drawIcons (juce::Graphics&);
    // 0 = Classic (the 14 colour schemes), 1 = Ascend skin, 2 = Ascend compact strip
    void applyLook (int newLook);
    void layoutSkin();
    void paintSkin (juce::Graphics&);
    juce::Rectangle<float> A (float x, float y, float w, float h) const { return { x * ks, y * ks, w * ks, h * ks }; }
    int buildPct() const;

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    SkyliftLookAndFeel laf;
    SkyliftProcessor& proc;
    int themeIdx = 0;

    PortalView portal;
    juce::Slider build, filter, repeat, riser, impact, snare, space;
    PresetBox presetBox;
    juce::ComboBox barsBox, curveBox, snapBox, fBox, rBox, sBox, iBox, snBox, spBox;
    juce::TextButton startBtn { "LIFT" };

    std::unique_ptr<SA> buildA, filterA, repeatA, riserA, impactA, snareA, spaceA;
    std::unique_ptr<CA> presetA, barsA, curveA, snapA, fA, rA, sA, iA, snA, spA;

    float sc = 1.f;
    float level = 0.f;
    int state = 0;
    bool synced = false;
    bool wasDriving = false;
    float portalDt = 0.f, lastStartLit = -1.f, shownLevel = -1.f;
    int quietTicks = 0;
    int lastOnsets = 0, lastDrops = 0;
    double lastTick = 0.0;
    int blink = 0;
    juce::Rectangle<float> cards[6], logoRect, statusChip, specL, specR, specB, iconWave, iconGear, iconPower;
    juce::Image bgCache;          // everything that does not move, drawn once per size and colour scheme
    int bgTheme = -1, bgW = 0;
    float bgScale = 0.f;
    float specLv = 0.f, specT = 0.f;
    bool activeLit = false;

    int look = 1;
    float ks = 1.f;                       // window pixels per art pixel (the art is 3840 wide)
    juce::Image artFull, artCompact, artCap;
    juce::Rectangle<float> pills[6], buildPill;
    int shownPct = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkyliftEditor)
};
