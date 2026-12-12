#include "PluginEditor.h"
#include "BinaryData.h"
#include <array>

namespace
{
    const char* kCardNames[6] = { "FILTER RISE", "BEAT REPEAT", "DIVISION", "SWOOSH", "IMPACT", "SPACE" };
    const char* kStateNames[5] = { "IDLE", "ARMED: WAITING FOR THE BAR", "BUILDING", "AT PEAK", "DROPPING ON THE NEXT LINE" };
    const char* kSkinStates[5] = { "IDLE", "ARMED", "BUILDING", "AT PEAK", "DROPPING" };

    // window sizes per look: base width (the 100% size) and aspect (width / height)
    constexpr int kBaseW[3] = { 960, 1200, 1400 };
    constexpr double kAspect[3] = { 960.0 / 640.0, 3840.0 / 1920.0, 3840.0 / 500.0 };
    constexpr int kMinW[3] = { 600, 780, 900 };
    constexpr int kMaxW[3] = { 1920, 2400, 2800 };
    const char* kWidthKey[3] = { "editorW", "editorWSkin", "editorWCompact" };

    // art geometry (pixels of the 3840-wide art). Full skin: knob centres, cards left then right.
    constexpr float kKnobX[6] = { 332.f, 332.f, 332.f, 2912.f, 2912.f, 2912.f };
    constexpr float kKnobY[6] = { 495.f, 928.f, 1348.f, 495.f, 928.f, 1348.f };
    // compact strip (art cropped to 3840 x 500)
    constexpr float kCompactKnobX[6] = { 1930.f, 2147.f, 2366.f, 2585.f, 2803.f, 3022.f };
    constexpr float kCompactKnobY = 282.f;

    void fillCombo (juce::AudioProcessorValueTreeState& v, const char* id, juce::ComboBox& box)
    {
        if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (v.getParameter (id)))
            box.addItemList (p->choices, 1);
    }
}

SkyliftEditor::SkyliftEditor (SkyliftProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&laf);
    themeIdx = juce::jlimit (0, kNumThemes - 1, (int) proc.apvts.state.getProperty ("theme", 0));

    auto setupKnob = [this] (juce::Slider& s, bool big)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                               juce::MathConstants<float>::pi * 2.75f, true);
        if (big)
        {
            s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            s.getProperties().set ("big", true);
        }
        else
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 30);
        addAndMakeVisible (s);
    };

    addAndMakeVisible (portal);
    setupKnob (build, true);
    setupKnob (filter, false);
    setupKnob (repeat, false);
    setupKnob (riser,  false);
    setupKnob (impact, false);
    setupKnob (snare,  false);
    setupKnob (space,  false);
    build.addMouseListener (this, false); // so the sparkles can follow the pointer

    auto& v = proc.apvts;
    fillCombo (v, "preset",   presetBox);
    fillCombo (v, "autoBars", barsBox);
    fillCombo (v, "curve",    curveBox);
    fillCombo (v, "snap",     snapBox);
    fillCombo (v, "fType",    fBox);
    fillCombo (v, "rMode",    rBox);
    fillCombo (v, "sType",    sBox);
    fillCombo (v, "iType",    iBox);
    fillCombo (v, "division", snBox);
    fillCombo (v, "spType",   spBox);
    for (auto* box : { static_cast<juce::ComboBox*> (&presetBox), &barsBox, &curveBox, &snapBox, &fBox, &rBox, &sBox, &iBox, &snBox, &spBox })
        addAndMakeVisible (*box);

    startBtn.getProperties().set ("solid", true);
    startBtn.onClick = [this] { flipParam ("autoStart"); };
    addAndMakeVisible (startBtn);

    buildA  = std::make_unique<SA> (v, "build",  build);
    filterA = std::make_unique<SA> (v, "filter", filter);
    repeatA = std::make_unique<SA> (v, "repeat", repeat);
    riserA  = std::make_unique<SA> (v, "riser",  riser);
    impactA = std::make_unique<SA> (v, "impact", impact);
    snareA  = std::make_unique<SA> (v, "division", snare); // the third left knob: the repeat division
    spaceA  = std::make_unique<SA> (v, "space",  space);
    presetA = std::make_unique<CA> (v, "preset",   presetBox);
    barsA   = std::make_unique<CA> (v, "autoBars", barsBox);
    curveA  = std::make_unique<CA> (v, "curve",    curveBox);
    snapA   = std::make_unique<CA> (v, "snap",     snapBox);
    fA      = std::make_unique<CA> (v, "fType",    fBox);
    rA      = std::make_unique<CA> (v, "rMode",    rBox);
    sA      = std::make_unique<CA> (v, "sType",    sBox);
    iA      = std::make_unique<CA> (v, "iType",    iBox);
    snA     = std::make_unique<CA> (v, "division", snBox);
    spA     = std::make_unique<CA> (v, "spType",   spBox);

    for (auto* s : { &filter, &repeat, &riser, &impact, &space }) // (the division knob shows its own names)
    {
        s->textFromValueFunction = [] (double val) { return juce::String (juce::roundToInt (val * 100.0)) + "%"; };
        s->valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
        s->updateText();
    }

    lastOnsets = proc.onsetCount.load();
    lastDrops  = proc.dropCount.load();

    // the skin's value read-outs are painted by the editor under each knob
    {
        juce::Slider* ks6[6] = { &filter, &repeat, &snare, &riser, &impact, &space };
        for (int i = 0; i < 6; ++i)
            ks6[i]->onValueChange = [this, i] { if (look == 1) repaint (pills[i].expanded (2.f).toNearestInt()); };
    }
    build.onValueChange = [this] { const int p = buildPct(); if (look != 0 && p != shownPct) { shownPct = p; repaint (buildPill.expanded (2.f).toNearestInt()); } };

    artFull    = juce::ImageCache::getFromMemory (BinaryData::skin_full_jpg, BinaryData::skin_full_jpgSize);
    artCompact = juce::ImageCache::getFromMemory (BinaryData::skin_compact_jpg, BinaryData::skin_compact_jpgSize);
    artCap     = juce::ImageCache::getFromMemory (BinaryData::knob_cap_png, BinaryData::knob_cap_pngSize);

    // Resizable: drag the corner handle, or pick a size from the logo / gear menu.
    // The whole interface scales together, and the look and size are remembered with the project.
    setResizable (true, true);
    applyLook (juce::jlimit (0, 2, (int) proc.apvts.state.getProperty ("look", 1)));

    lastTick = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (30);
}

SkyliftEditor::~SkyliftEditor()
{
    stopTimer();
    build.removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void SkyliftEditor::flipParam (const char* id)
{
    // Any change of the parameter fires it, so a click flips the value. A MIDI pad mapped to the
    // same parameter works the same way.
    if (auto* p = proc.apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.f : 1.f);
        p->endChangeGesture();
    }
}

void SkyliftEditor::setThemeIndex (int idx)
{
    themeIdx = juce::jlimit (0, kNumThemes - 1, idx);
    proc.apvts.state.setProperty ("theme", themeIdx, nullptr);
    laf.setTheme (themeIdx);
    portal.setTheme (themeIdx);

    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };
    build.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    filter.setColour (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    repeat.setColour (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    riser.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    impact.setColour (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    snare.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    space.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a1));

    startBtn.getProperties().set ("accent", (juce::int64) C (TC::a1).getARGB());
    startBtn.setColour (juce::TextButton::textColourOffId, C (TC::text2));
    startBtn.setColour (juce::TextButton::textColourOnId,  C (TC::text2));

    // setColour makes each control refresh its cached text colours
    for (auto* s : { &filter, &repeat, &riser, &impact, &snare, &space })
        s->setColour (juce::Slider::textBoxTextColourId, C (TC::text));
    for (auto* b : { static_cast<juce::ComboBox*> (&presetBox), &barsBox, &curveBox, &snapBox, &fBox, &rBox, &sBox, &iBox, &snBox, &spBox })
    {
        b->setColour (juce::ComboBox::textColourId, C (TC::text));
        b->setColour (juce::ComboBox::backgroundColourId, C (TC::dd));
        b->setColour (juce::ComboBox::outlineColourId, C (TC::border));
        b->setColour (juce::ComboBox::arrowColourId, C (TC::muted));
        if (look != 0)
            b->setColour (juce::ComboBox::textColourId, juce::Colour (SkyliftLookAndFeel::skinCream));
    }
    bgCache = {};
    repaint();
}

int SkyliftEditor::buildPct() const
{
    const float v = proc.autoDriving.load() ? proc.buildLevel.load() : (float) build.getValue();
    return juce::roundToInt (juce::jlimit (0.f, 1.f, v) * 100.f);
}

void SkyliftEditor::applyLook (int newLook)
{
    look = juce::jlimit (0, 2, newLook);
    proc.apvts.state.setProperty ("look", look, nullptr);
    laf.setSkin (look != 0, artCap);
    portal.setSkin (look != 0);

    // the compact strip has no type menus (they stay set; the full view changes them)
    for (auto* b : { &fBox, &rBox, &sBox, &iBox, &snBox, &spBox })
        b->setVisible (look != 2);

    juce::Slider* knobs[6] = { &filter, &repeat, &snare, &riser, &impact, &space };
    for (auto* k : knobs)
    {
        auto& pr = k->getProperties();
        pr.set ("arcR", look == 2 ? 0.86 : 0.853);
        pr.set ("arcW", look == 2 ? 0.10 : 0.16);
        pr.set ("capR", look == 2 ? 0.72 : 0.693);
        if (look != 0)
            k->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k->setPopupDisplayEnabled (look == 2, true, this); // the strip shows the value while dragging
    }
    build.getProperties().set ("arcR", look == 2 ? 0.89 : 0.88);
    build.getProperties().set ("arcW", look == 2 ? 0.07 : 0.145);
    for (auto* b : { &barsBox, &curveBox, &snapBox })
        b->getProperties().set ("rpad", look == 2 ? 0.67 : 1.05);
    presetBox.getProperties().set ("rpad", look == 2 ? 0.75 : 1.05);
    for (auto* b : { &fBox, &rBox, &sBox, &iBox, &snBox, &spBox })
        b->getProperties().set ("rpad", 1.05);

    setThemeIndex (themeIdx);
    shownPct = -1;
    bgCache = {};

    const int savedW = juce::jlimit (kMinW[look], kMaxW[look], (int) proc.apvts.state.getProperty (kWidthKey[look], kBaseW[look]));
    getConstrainer()->setFixedAspectRatio (0.0);
    setResizeLimits (kMinW[look], juce::roundToInt (kMinW[look] / kAspect[look]),
                     kMaxW[look], juce::roundToInt (kMaxW[look] / kAspect[look]));
    getConstrainer()->setFixedAspectRatio (kAspect[look]);
    setSize (savedW, juce::roundToInt ((double) savedW / kAspect[look]));
    resized(); // same size, new look: lay out again
    repaint();
}

void SkyliftEditor::showThemeMenu()
{
    juce::PopupMenu m;
    m.setLookAndFeel (&laf);
    m.addSectionHeader ("Look");
    m.addItem (200, "Ascend", true, look == 1);
    m.addItem (201, "Ascend compact strip", true, look == 2);
    m.addItem (202, "Classic", true, look == 0);
    m.addSeparator();
    m.addSectionHeader ("Classic color scheme");
    for (int i = 0; i < kNumThemes; ++i)
    {
        juce::Image img (juce::Image::ARGB, 18, 18, true);
        {
            juce::Graphics g (img);
            g.setColour (juce::Colour (kThemes[i].c[TC::bg0]));
            g.fillEllipse (0.f, 0.f, 18.f, 18.f);
            g.setColour (juce::Colour (kThemes[i].c[TC::a1]));
            juce::Path half1;
            half1.addPieSegment (1.5f, 1.5f, 15.f, 15.f, 0.f, juce::MathConstants<float>::pi, 0.f);
            g.fillPath (half1);
            g.setColour (juce::Colour (kThemes[i].c[TC::a2]));
            juce::Path half2;
            half2.addPieSegment (1.5f, 1.5f, 15.f, 15.f, juce::MathConstants<float>::pi,
                                 juce::MathConstants<float>::twoPi, 0.f);
            g.fillPath (half2);
        }
        auto icon = std::make_unique<juce::DrawableImage>();
        icon->setImage (img);

        juce::PopupMenu::Item item (kThemes[i].name);
        item.itemID = i + 1;
        item.isTicked = (look == 0 && i == themeIdx);
        item.image = std::move (icon);
        m.addItem (std::move (item));
    }

    m.addSeparator();
    m.addSectionHeader ("Window size");
    static const int kSizes[5] = { 65, 80, 100, 125, 150 };
    for (int i = 0; i < 5; ++i)
    {
        const bool ticked = std::abs (getWidth() - kBaseW[look] * kSizes[i] / 100) < 24;
        m.addItem (100 + i, juce::String (kSizes[i]) + "%", true, ticked);
    }

    juce::Component::SafePointer<SkyliftEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options()
                         .withTargetScreenArea (localAreaToGlobal (iconGear.getUnion (logoRect).toNearestInt()))
                         .withMinimumWidth (190),
                     [safe] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         if (r >= 200)
                             safe->applyLook (r == 200 ? 1 : r == 201 ? 2 : 0);
                         else if (r >= 100)
                         {
                             const int pct = std::array<int, 5> { 65, 80, 100, 125, 150 }[(size_t) (r - 100)];
                             const int lk = safe->look;
                             const int w = juce::jlimit (kMinW[lk], kMaxW[lk], kBaseW[lk] * pct / 100);
                             safe->setSize (w, juce::roundToInt ((double) w / kAspect[lk]));
                         }
                         else
                         {
                             safe->setThemeIndex (r - 1);
                             if (safe->look != 0) safe->applyLook (0);
                         }
                     });
}

void SkyliftEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getEventRelativeTo (this).position;
    if (e.eventComponent == this && (logoRect.contains (p) || iconWave.contains (p) || iconGear.contains (p)))
        showThemeMenu();
    else if (e.eventComponent == &build)
        portal.poke();
}

void SkyliftEditor::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getEventRelativeTo (this).position;
    if (e.eventComponent == &build)
        portal.setMouse (e.getEventRelativeTo (&portal).position);
    else
    {
        portal.clearMouse();
        const bool overLogo = logoRect.contains (p) || iconWave.contains (p) || iconGear.contains (p);
        setMouseCursor (overLogo ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
}

void SkyliftEditor::mouseExit (const juce::MouseEvent& e)
{
    if (e.eventComponent == &build || e.eventComponent == this)
        portal.clearMouse();
}

void SkyliftEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) ((now - lastTick) / 1000.0);
    lastTick = now;
    ++blink;

    const float b = proc.buildLevel.load();
    const float inL = proc.inLevel.load();
    const int onsets = proc.onsetCount.load();
    const int drops = proc.dropCount.load();
    const int st = proc.autoState.load();
    const bool sy = proc.hostSynced.load();

    const bool onset = onsets != lastOnsets;
    const bool dropped = drops != lastDrops;
    lastOnsets = onsets;
    lastDrops = drops;

    // Save CPU: when Ascend is idle and no audio is coming in, the sparkles drift at 10 fps
    // instead of 30 and the spectrum bars stand still (any hit, drop or build brings full speed back).
    const bool driving = proc.autoDriving.load();
    const bool quiet = proc.bypassed.load() && inL < 0.012f && ! driving && st == 0 && ! onset && ! dropped;
    portalDt += dt;
    if (! quiet || ++quietTicks >= 3)
    {
        portal.step (portalDt, b, juce::jlimit (0.f, 1.f, inL * 1.6f), inL > 0.012f, onset, dropped);
        portalDt = 0.f;
        quietTicks = 0;
    }

    // spectrum bars: follow the loudness and the build
    const float target = juce::jlimit (0.f, 1.f, inL * 1.4f + 0.6f * b);
    specLv += (target - specLv) * juce::jmin (1.f, dt * 8.f);
    if (! quiet || specLv > 0.01f)
    {
        specT += dt;
        repaint (specL.toNearestInt());
        repaint (specR.toNearestInt());
        repaint (specB.toNearestInt());
    }

    // the power light shows when Ascend is working on the audio
    const bool act = ! proc.bypassed.load();
    if (act != activeLit) { activeLit = act; repaint (iconPower.expanded (4.f).toNearestInt()); }

    // pulse LIFT while armed / landing, solid while building
    const float pulse = 0.5f + 0.5f * std::sin ((float) blink * 0.45f);
    const float startLit = (st == 1 || st == 4) ? pulse : (st == 2 || st == 3) ? 1.f : 0.f;
    if (std::abs (startLit - lastStartLit) > 0.01f)
    {
        startBtn.getProperties().set ("lit", (double) startLit);
        startBtn.repaint();
        lastStartLit = startLit;
    }

    // While LIFT drives the level, the big ring shows that level; otherwise it shows the
    // manual Build knob (so turning the knob still moves the ring even when audio is stopped).
    if (driving)
        build.getProperties().set ("shown", (double) b);
    else
        build.getProperties().remove ("shown");
    if ((driving && std::abs (b - shownLevel) > 0.001f) || driving != wasDriving)
    {
        build.repaint();
        shownLevel = b;
    }
    wasDriving = driving;
    if (look != 0)
    {
        const int p = buildPct();
        if (p != shownPct) { shownPct = p; repaint (buildPill.expanded (2.f).toNearestInt()); }
    }

    if (st != state || sy != synced)
    {
        state = st; synced = sy;
        repaint (statusChip.expanded (2.f).toNearestInt());
    }
    level = b;
}

namespace
{
    // a rectangle with cut (chamfered) corners, the shape of every frame in the design
    juce::Path chamfer (juce::Rectangle<float> r, float c)
    {
        juce::Path p;
        p.startNewSubPath (r.getX() + c, r.getY());
        p.lineTo (r.getRight() - c, r.getY());
        p.lineTo (r.getRight(), r.getY() + c);
        p.lineTo (r.getRight(), r.getBottom() - c);
        p.lineTo (r.getRight() - c, r.getBottom());
        p.lineTo (r.getX() + c, r.getBottom());
        p.lineTo (r.getX(), r.getBottom() - c);
        p.lineTo (r.getX(), r.getY() + c);
        p.closeSubPath();
        return p;
    }

    float hash01 (int i, int salt)
    {
        juce::uint32 x = (juce::uint32) i * 2654435761u + (juce::uint32) salt * 40503u;
        x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16;
        return (float) (x & 0xffffff) / 16777215.f;
    }
}

void SkyliftEditor::drawLogo (juce::Graphics& g)
{
    using namespace juce;
    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };

    // mark: a hexagon split into two linked halves, like an S
    const Point<float> m (480.f * sc, 27.f * sc);
    const float r = 13.f * sc;
    auto hexPt = [&] (int k, float dx, float dy)
    {
        const float a = MathConstants<float>::pi / 3.f * (float) k - MathConstants<float>::pi / 2.f;
        return Point<float> (m.x + dx + r * std::cos (a), m.y + dy + r * std::sin (a));
    };
    Path upper, lower;
    upper.startNewSubPath (hexPt (1, -2.f * sc, -2.f * sc));
    for (int k : { 0, 5, 4 }) upper.lineTo (hexPt (k, -2.f * sc, -2.f * sc));
    lower.startNewSubPath (hexPt (4, 2.f * sc, 2.f * sc));
    for (int k : { 3, 2, 1 }) lower.lineTo (hexPt (k, 2.f * sc, 2.f * sc));
    const PathStrokeType st (4.f * sc, PathStrokeType::mitered, PathStrokeType::square);
    for (auto* p : { &upper, &lower })
    {
        g.setColour (C (TC::a1).withAlpha (0.25f));
        g.strokePath (*p, PathStrokeType (10.f * sc, PathStrokeType::mitered, PathStrokeType::square));
        g.setGradientFill (ColourGradient (C (TC::a1).brighter (0.4f), m.x - r, m.y - r, C (TC::a1), m.x + r, m.y + r, false));
        g.strokePath (*p, st);
    }

    // wordmark: wide and bold. Bright silver-white with a dark edge and a glow on dark schemes,
    // solid deep colour on light ones, so it reads on every background
    const bool light = C (TC::bg0).getPerceivedBrightness() > 0.6f;
    Font f (FontOptions (30.f * sc, Font::bold));
    f.setExtraKerningFactor (0.26f);
    GlyphArrangement ga;
    ga.addLineOfText (f, "ASCEND", 0.f, 0.f);
    Path word;
    ga.createPath (word);
    const auto wb = word.getBounds();
    word.applyTransform (AffineTransform::translation (480.f * sc - wb.getCentreX(), 70.f * sc));
    const auto wb2 = word.getBounds();
    g.setColour (C (TC::a1).withAlpha (light ? 0.15f : 0.30f));
    g.strokePath (word, PathStrokeType (7.f * sc, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour (light ? Colours::white : Colours::black.withAlpha (0.85f));
    g.strokePath (word, PathStrokeType (2.2f * sc, PathStrokeType::curved, PathStrokeType::rounded));
    if (light)
        g.setGradientFill (ColourGradient (C (TC::text2), 0.f, wb2.getY(), C (TC::a1), 0.f, wb2.getBottom(), false));
    else
    {
        ColourGradient chrome (Colours::white, 0.f, wb2.getY(), C (TC::metalA), 0.f, wb2.getBottom(), false);
        chrome.addColour (0.5, C (TC::text2));
        chrome.addColour (0.56, C (TC::metalA).interpolatedWith (C (TC::a1), 0.25f));
        g.setGradientFill (chrome);
    }
    g.fillPath (word);

    Font tag (FontOptions (9.5f * sc));
    tag.setExtraKerningFactor (0.45f);
    g.setFont (tag);
    g.setColour (light ? C (TC::text2) : C (TC::text).withAlpha (0.9f));
    g.drawText (String ("RISE  ") + String::charToString ((juce_wchar) 0x2022) + "  DROP  "
                    + String::charToString ((juce_wchar) 0x2022) + "  REPEAT",
                Rectangle<float> (330.f * sc, 75.f * sc, 300.f * sc, 13.f * sc), Justification::centred);
}

void SkyliftEditor::renderBackground (float physScale)
{
    using namespace juce;
    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };
    const int w = getWidth(), h = getHeight();
    bgCache = Image (Image::ARGB, jmax (1, roundToInt ((float) w * physScale)), jmax (1, roundToInt ((float) h * physScale)), true);
    bgTheme = themeIdx; bgW = w; bgScale = physScale;
    if (look != 0)
    {
        // the art, scaled once per window size (and screen density)
        const auto& art = look == 1 ? artFull : artCompact;
        if (art.isValid())
            bgCache = SkyliftLookAndFeel::scaledTo (art, bgCache.getWidth(), bgCache.getHeight());
        return;
    }
    Graphics g (bgCache);
    g.addTransform (AffineTransform::scale (physScale));
    auto R = [this] (float x, float y, float ww, float hh) { return Rectangle<float> (x * sc, y * sc, ww * sc, hh * sc); };
    Random rnd (4242);

    const Colour a1 = C (TC::a1), a2 = C (TC::a2), sp = C (TC::spark4);
    const bool light = C (TC::bg0).getPerceivedBrightness() > 0.6f;

    // ---- base and nebula ----
    g.fillAll (C (TC::bg0));
    const auto panel = R (24.f, 92.f, 912.f, 404.f);
    {
        ColourGradient pg (C (TC::panelA), panel.getCentreX(), panel.getCentreY(), C (TC::panelC), panel.getX(), panel.getY(), true);
        pg.addColour (0.6, C (TC::panelB));
        g.setGradientFill (pg);
        g.fillPath (chamfer (panel, 18.f * sc));
    }
    auto blob = [&] (Point<float> c, float rad, Colour col, float alpha)
    {
        ColourGradient rg (col.withAlpha (alpha), c.x, c.y, col.withAlpha (0.f), c.x + rad, c.y, true);
        g.setGradientFill (rg);
        g.fillEllipse (c.x - rad, c.y - rad, rad * 2.f, rad * 2.f);
    };
    // clouds: a glow behind the ring, billows below it, colour washes in the corners
    blob ({ 480.f * sc, 294.f * sc }, 230.f * sc, a1, light ? 0.18f : 0.30f);
    for (int i = 0; i < 70; ++i)
    {
        const float ang = rnd.nextFloat() * MathConstants<float>::twoPi;
        const float rad = (130.f + rnd.nextFloat() * 190.f) * sc;
        const Point<float> c (480.f * sc + std::cos (ang) * rad * 1.25f, 294.f * sc + std::sin (ang) * rad * 0.75f);
        const Colour col = rnd.nextFloat() < 0.7f ? a1 : sp;
        blob (c, (25.f + rnd.nextFloat() * 70.f) * sc, col, (light ? 0.05f : 0.08f) + rnd.nextFloat() * 0.07f);
    }
    for (int i = 0; i < 26; ++i) // dark billows under the ring
        blob ({ (300.f + rnd.nextFloat() * 360.f) * sc, (420.f + rnd.nextFloat() * 70.f) * sc },
              (20.f + rnd.nextFloat() * 40.f) * sc, light ? Colours::white : C (TC::bg0), 0.35f);
    blob ({ 40.f * sc, 110.f * sc }, 160.f * sc, a2, light ? 0.10f : 0.16f);
    blob ({ 920.f * sc, 470.f * sc }, 160.f * sc, sp, light ? 0.10f : 0.14f);

    // stars
    for (int i = 0; i < 220; ++i)
    {
        const float x = rnd.nextFloat() * (float) w, y = rnd.nextFloat() * (float) h;
        const float s = (0.5f + rnd.nextFloat() * 1.3f) * sc;
        g.setColour ((light ? a1 : C (TC::text2)).withAlpha (0.15f + rnd.nextFloat() * 0.5f));
        g.fillEllipse (x - s * 0.5f, y - s * 0.5f, s, s);
    }

    // lightning: short forked cracks in the cards and around the ring
    auto bolt = [&] (Point<float> p, float ang, float len, int depth)
    {
        Path path;
        path.startNewSubPath (p);
        const int steps = 12;
        for (int k = 0; k < steps; ++k)
        {
            ang += (rnd.nextFloat() - 0.5f) * 1.5f;
            p += Point<float> (std::cos (ang), std::sin (ang)) * (len / (float) steps);
            path.lineTo (p);
            if (k > 3 && rnd.nextFloat() < 0.25f) // a short fork
            {
                Path fk;
                fk.startNewSubPath (p);
                float fa = ang + (rnd.nextBool() ? 0.8f : -0.8f);
                Point<float> q = p;
                for (int j = 0; j < 4; ++j)
                {
                    fa += (rnd.nextFloat() - 0.5f) * 1.4f;
                    q += Point<float> (std::cos (fa), std::sin (fa)) * (len * 0.06f);
                    fk.lineTo (q);
                }
                g.setColour (a1.withAlpha (0.6f));
                g.strokePath (fk, PathStrokeType (0.6f * sc));
            }
        }
        g.setColour (a1.withAlpha (light ? 0.12f : 0.22f));
        g.strokePath (path, PathStrokeType (3.5f * sc));
        g.setColour (a1.brighter (0.4f).withAlpha (0.8f));
        g.strokePath (path, PathStrokeType (1.0f * sc));
        g.setColour ((light ? a1 : C (TC::text2)).withAlpha (0.85f));
        g.strokePath (path, PathStrokeType (0.45f * sc));
        return depth;
    };
    for (int i = 0; i < 6; ++i)
        for (int n = 0; n < 4 && ! cards[i].isEmpty(); ++n)
        {
            const auto c = cards[i];
            bolt ({ c.getX() + rnd.nextFloat() * c.getWidth(), c.getY() + rnd.nextFloat() * c.getHeight() },
                  rnd.nextFloat() * MathConstants<float>::twoPi, (30.f + rnd.nextFloat() * 50.f) * sc, 0);
        }
    for (int n = 0; n < 12; ++n)
    {
        const float ang = rnd.nextFloat() * MathConstants<float>::twoPi;
        const Point<float> c (480.f * sc + std::cos (ang) * 172.f * sc, 294.f * sc + std::sin (ang) * 172.f * sc);
        bolt (c, ang + (rnd.nextFloat() - 0.5f), (30.f + rnd.nextFloat() * 60.f) * sc, 0);
    }

    // golden light beams through the ring (vertical) and a faint horizontal line
    {
        const float cx = 480.f * sc;
        ColourGradient vb (a2.withAlpha (0.f), cx, panel.getY(), a2.withAlpha (0.f), cx, panel.getBottom(), false);
        vb.addColour (0.08, a2.withAlpha (0.55f));
        vb.addColour (0.5, a2.withAlpha (0.05f));
        vb.addColour (0.92, a2.withAlpha (0.55f));
        g.setGradientFill (vb);
        g.fillRect (cx - 1.f * sc, panel.getY(), 2.f * sc, panel.getHeight());
        blob ({ cx, 120.f * sc }, 40.f * sc, a2, 0.55f);
        blob ({ cx, 470.f * sc }, 50.f * sc, a2, 0.6f);
        ColourGradient hb (a1.withAlpha (0.f), panel.getX(), 0.f, a1.withAlpha (0.f), panel.getRight(), 0.f, false);
        hb.addColour (0.3, a1.withAlpha (0.25f));
        hb.addColour (0.7, a1.withAlpha (0.25f));
        g.setGradientFill (hb);
        g.fillRect (panel.getX(), 294.f * sc - 0.5f, panel.getWidth(), 1.f);
    }

    // ---- frames: metal edge with a glowing inner line ----
    auto frame = [&] (const Path& p, float metalW, float glowA)
    {
        const auto bb = p.getBounds();
        g.setColour (C (TC::bg0).withAlpha (0.6f));
        g.strokePath (p, PathStrokeType (metalW + 2.f * sc));
        ColourGradient mg (C (TC::metalA), bb.getX(), bb.getY(), C (TC::metalC), bb.getRight(), bb.getBottom(), false);
        mg.addColour (0.35, C (TC::metalC));
        mg.addColour (0.6, C (TC::metalA));
        g.setGradientFill (mg);
        g.strokePath (p, PathStrokeType (metalW));
        g.setColour (a1.withAlpha (glowA * 0.25f));
        g.strokePath (p, PathStrokeType (metalW + 6.f * sc));
        g.setColour (a1.withAlpha (glowA));
        g.strokePath (p, PathStrokeType (1.2f * sc));
    };

    // outer frame with the header plate behind the logo
    frame (chamfer (R (6.f, 6.f, 948.f, 628.f), 24.f * sc), 4.f * sc, 0.7f);
    frame (chamfer (panel, 18.f * sc), 3.f * sc, 0.75f);
    {
        Path plate;
        plate.startNewSubPath (R (392.f, 6.f, 0, 0).getPosition());
        plate.lineTo (R (568.f, 6.f, 0, 0).getPosition());
        plate.lineTo (R (594.f, 40.f, 0, 0).getPosition());
        plate.lineTo (R (566.f, 96.f, 0, 0).getPosition());
        plate.lineTo (R (394.f, 96.f, 0, 0).getPosition());
        plate.lineTo (R (366.f, 40.f, 0, 0).getPosition());
        plate.closeSubPath();
        g.setGradientFill (ColourGradient (C (TC::panelB), 0.f, 6.f * sc, C (TC::bg0), 0.f, 96.f * sc, false));
        g.fillPath (plate);
        frame (plate, 3.f * sc, 0.8f);
    }

    // corner glints
    for (auto c : { Point<float> (12.f, 12.f), Point<float> (948.f, 12.f), Point<float> (12.f, 628.f), Point<float> (948.f, 628.f) })
        blob ({ c.x * sc, c.y * sc }, 26.f * sc, c.y < 100.f ? a2 : a1, 0.45f);

    // ---- cards ----
    Font title (FontOptions (12.5f * sc));
    title.setExtraKerningFactor (0.22f);
    for (int i = 0; i < 6; ++i)
    {
        if (cards[i].isEmpty()) continue; // card 2 (the snare / pulse) was removed
        const auto c = cards[i];
        const auto p = chamfer (c, 10.f * sc);
        g.setColour (C (TC::card).withAlpha (light ? 0.75f : 0.62f));
        g.fillPath (p);
        frame (p, 2.f * sc, 0.8f);

        g.setFont (title);
        g.setColour (C (TC::text));
        const bool left = i < 3;
        g.drawText (kCardNames[i], left ? Rectangle<float> (c.getX() + 30.f * sc, c.getY() + 8.f * sc, 180.f * sc, 18.f * sc)
                                        : Rectangle<float> (c.getX() + 60.f * sc, c.getY() + 8.f * sc, 140.f * sc, 18.f * sc),
                    left ? Justification::centredLeft : Justification::centred);

        // a small picture of what the effect does
        const auto art = left ? Rectangle<float> (c.getRight() - 52.f * sc, c.getY() + 26.f * sc, 42.f * sc, 62.f * sc)
                              : Rectangle<float> (c.getX() + 8.f * sc, c.getY() + 26.f * sc, 42.f * sc, 62.f * sc);
        g.setColour (a1.withAlpha (0.85f));
        if (i == 0)          // filter: a rising high-pass curve
        {
            Path cv;
            cv.startNewSubPath (art.getX() - 10.f * sc, art.getBottom());
            cv.cubicTo (art.getX() + art.getWidth() * 0.5f, art.getBottom(), art.getX() + art.getWidth() * 0.4f, art.getY() + 8.f * sc,
                        art.getRight(), art.getY() + 4.f * sc);
            g.setColour (a1.withAlpha (0.2f));
            g.strokePath (cv, PathStrokeType (6.f * sc));
            g.setColour (a1);
            g.strokePath (cv, PathStrokeType (1.8f * sc));
        }
        else if (i == 4)     // impact: a starburst
        {
            const auto ctr = art.getCentre();
            for (int k = 0; k < 18; ++k)
            {
                const float a = (float) k / 18.f * MathConstants<float>::twoPi;
                const float len = (10.f + hash01 (k, 9) * 18.f) * sc;
                g.setColour (a1.withAlpha (0.35f + 0.5f * hash01 (k, 3)));
                g.drawLine (ctr.x, ctr.y, ctr.x + std::cos (a) * len, ctr.y + std::sin (a) * len, 0.8f * sc);
            }
            blob (ctr, 10.f * sc, C (TC::text2), 0.9f);
        }
        else                 // bars: rising for repeat / snare, falling for swoosh / space
        {
            const int n = 8;
            const float bw = art.getWidth() / (float) n;
            for (int k = 0; k < n; ++k)
            {
                const float t = (float) k / (float) (n - 1);
                const float hh = art.getHeight() * (left ? (0.25f + 0.75f * t * (0.6f + 0.4f * hash01 (k, i)))
                                                         : (1.f - 0.8f * t) * (0.6f + 0.4f * hash01 (k, i)));
                const auto bar = Rectangle<float> (art.getX() + (float) k * bw + bw * 0.2f, art.getBottom() - hh, bw * 0.6f, hh);
                g.setGradientFill (ColourGradient (sp.withAlpha (0.9f), 0.f, bar.getY(), a1.withAlpha (0.5f), 0.f, bar.getBottom(), false));
                g.fillRect (bar);
            }
        }
    }

    // ---- deck ----
    const auto deck = R (30.f, 504.f, 900.f, 92.f);
    {
        const auto p = chamfer (deck, 14.f * sc);
        g.setGradientFill (ColourGradient (C (TC::deckA).withAlpha (0.95f), 0.f, deck.getY(), C (TC::deckB).withAlpha (0.95f), 0.f, deck.getBottom(), false));
        g.fillPath (p);
        frame (p, 3.f * sc, 0.75f);
    }
    Font small (FontOptions (10.5f * sc));
    small.setExtraKerningFactor (0.2f);
    g.setFont (small);
    g.setColour (C (TC::text).withAlpha (0.85f));
    g.drawText ("PRESET", R (62.f, 510.f, 200.f, 14.f), Justification::centredLeft);
    g.drawText ("LENGTH", R (644.f, 512.f, 84.f, 14.f), Justification::centredLeft);
    g.drawText ("CURVE",  R (740.f, 512.f, 84.f, 14.f), Justification::centredLeft);
    g.drawText ("SNAP",   R (836.f, 512.f, 84.f, 14.f), Justification::centredLeft);

    drawLogo (g);
}

void SkyliftEditor::drawSpectrum (juce::Graphics& g, juce::Rectangle<float> area, int seed, int shape)
{
    using namespace juce;
    const Colour a1 = look != 0 ? Colour (SkyliftLookAndFeel::skinBlue) : laf.col (TC::a1);
    const Colour sp = look != 0 ? Colour (SkyliftLookAndFeel::skinBlueHi) : laf.col (TC::spark4);
    const float bw = look != 0 ? juce::jmax (3.f, 16.f * ks) : 4.f * sc;
    const int n = jmax (1, (int) (area.getWidth() / bw));
    for (int i = 0; i < n; ++i)
    {
        const float t = (float) i / (float) (n - 1);
        // shape 0: rises to the right; 1: rises to the left; 2: a hump in the middle
        const float env = shape == 0 ? 0.15f + 0.85f * std::pow (t, 1.6f)
                        : shape == 1 ? 0.15f + 0.85f * std::pow (1.f - t, 1.6f)
                                     : std::exp (-std::pow ((t - 0.5f) * 4.f, 2.f));
        const float rnd = 0.35f + 0.65f * hash01 (i, seed);
        const float wob = 0.55f + 0.45f * std::sin (specT * (2.f + 5.f * hash01 (i, seed + 1)) + 6.f * hash01 (i, seed + 2));
        const float v = env * rnd * (0.55f + 0.45f * (0.4f + 0.6f * specLv) * wob);
        const float hh = jmax (1.f * sc, area.getHeight() * v);
        const auto bar = Rectangle<float> (area.getX() + (float) i * bw, area.getBottom() - hh, bw * 0.55f, hh);
        g.setColour (a1.withAlpha (0.18f));
        g.fillRect (bar.expanded (1.2f * sc, 0.f));
        ColourGradient bg (sp.brighter (0.3f), 0.f, area.getY(), a1.brighter (0.2f), 0.f, area.getBottom(), false);
        bg.addColour (0.75, a1);
        g.setGradientFill (bg);
        g.fillRect (bar);
    }
    // a soft glow line along the base
    g.setColour (a1.withAlpha (0.35f));
    g.fillRect (area.getX(), area.getBottom() - 1.f * sc, area.getWidth(), 1.5f * sc);
}

void SkyliftEditor::drawIcons (juce::Graphics& g)
{
    using namespace juce;
    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };
    for (auto r : { iconWave, iconGear, iconPower })
    {
        g.setColour (C (TC::bg0).withAlpha (0.8f));
        g.fillEllipse (r);
        g.setColour (C (TC::text).withAlpha (0.55f));
        g.drawEllipse (r.reduced (0.5f), 1.2f * sc);
    }
    const float u = iconWave.getWidth() / 26.f;
    g.setColour (C (TC::text));
    {   // waveform (opens colour schemes)
        const auto c = iconWave.getCentre();
        Path p;
        p.startNewSubPath (c.x - 8.f * u, c.y);
        const float ys[] = { 0.f, -3.f, 4.f, -7.f, 6.f, -2.f, 3.f, 0.f };
        for (int k = 1; k < 8; ++k) p.lineTo (c.x - 8.f * u + (float) k * 16.f / 7.f * u, c.y + ys[k] * u);
        g.strokePath (p, PathStrokeType (1.4f * u, PathStrokeType::curved, PathStrokeType::rounded));
    }
    {   // gear (opens colour schemes and window size)
        const auto c = iconGear.getCentre();
        Path p;
        for (int k = 0; k < 8; ++k)
        {
            const float a = (float) k / 8.f * MathConstants<float>::twoPi;
            p.addRectangle (-1.6f * u, -8.f * u, 3.2f * u, 4.f * u);
            p.applyTransform (AffineTransform::rotation (MathConstants<float>::twoPi / 8.f));
            ignoreUnused (a);
        }
        p.addEllipse (-5.5f * u, -5.5f * u, 11.f * u, 11.f * u);
        p.applyTransform (AffineTransform::translation (c.x, c.y));
        g.fillPath (p);
        g.setColour (C (TC::bg0));
        g.fillEllipse (c.x - 2.4f * u, c.y - 2.4f * u, 4.8f * u, 4.8f * u);
    }
    {   // power: lit while Ascend is working on the audio
        const auto c = iconPower.getCentre();
        const Colour pc = activeLit ? C (TC::a1) : C (TC::text);
        if (activeLit)
        {
            g.setColour (pc.withAlpha (0.25f));
            g.fillEllipse (iconPower.expanded (2.f * sc));
        }
        Path arc;
        arc.addCentredArc (c.x, c.y, 6.5f * u, 6.5f * u, 0.f, 0.7f, MathConstants<float>::twoPi - 0.7f, true);
        g.setColour (pc);
        g.strokePath (arc, PathStrokeType (1.6f * u, PathStrokeType::curved, PathStrokeType::rounded));
        g.drawLine (c.x, c.y - 8.f * u, c.x, c.y - 1.f * u, 1.6f * u);
    }
}

void SkyliftEditor::paint (juce::Graphics& g)
{
    using namespace juce;
    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };

    const float phys = jlimit (1.f, 3.f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (bgCache.isNull() || bgW != getWidth() || bgTheme != themeIdx || std::abs (bgScale - phys) > 0.01f)
        renderBackground (phys);
    g.drawImageTransformed (bgCache, AffineTransform::scale (1.f / bgScale));
    if (look != 0)
    {
        paintSkin (g);
        return;
    }

    drawSpectrum (g, specL, 11, 0);
    drawSpectrum (g, specR, 23, 1);
    drawSpectrum (g, specB, 37, 2);
    drawIcons (g);

    // status chip: build state + clock source
    g.setColour (C (TC::dd).withAlpha (0.9f));
    g.fillRoundedRectangle (statusChip, statusChip.getHeight() * 0.5f);
    g.setColour (C (TC::text).withAlpha (0.3f));
    g.drawRoundedRectangle (statusChip.reduced (0.5f), statusChip.getHeight() * 0.5f, 1.f);
    const Colour stc = state == 0 ? C (TC::a1).withAlpha (0.8f) : C (TC::a1);
    g.setColour (stc.withAlpha (0.3f));
    g.fillEllipse (statusChip.getX() + 8.f * sc, statusChip.getCentreY() - 5.f * sc, 10.f * sc, 10.f * sc);
    g.setColour (stc);
    g.fillEllipse (statusChip.getX() + 10.f * sc, statusChip.getCentreY() - 3.f * sc, 6.f * sc, 6.f * sc);
    Font sf (FontOptions (10.5f * sc, Font::bold));
    sf.setExtraKerningFactor (0.1f);
    g.setFont (sf);
    g.drawText (kStateNames[jlimit (0, 4, state)], statusChip.withTrimmedLeft (24.f * sc).withTrimmedRight (90.f * sc),
                Justification::centredLeft);
    Font small (FontOptions (10.f * sc));
    small.setExtraKerningFactor (0.18f);
    g.setFont (small);
    g.setColour (synced ? C (TC::a1) : C (TC::text).withAlpha (0.75f));
    const auto clk = statusChip.withTrimmedRight (12.f * sc).withTrimmedLeft (statusChip.getWidth() - 100.f * sc);
    g.drawEllipse (clk.getX(), clk.getCentreY() - 3.f * sc, 6.f * sc, 6.f * sc, 1.f);
    g.drawText (synced ? "HOST SYNC" : "FREE CLOCK", clk, Justification::centredRight);
}

void SkyliftEditor::resized()
{
    proc.apvts.state.setProperty (kWidthKey[look], getWidth(), nullptr);
    if (look != 0)
    {
        layoutSkin();
        return;
    }
    sc = (float) getWidth() / 960.f;
    auto R = [this] (float x, float y, float w, float h)
    {
        return juce::Rectangle<float> (x * sc, y * sc, w * sc, h * sc);
    };

    logoRect  = R (380.f, 10.f, 200.f, 88.f);
    iconWave  = R (819.f, 24.f, 26.f, 26.f);
    iconGear  = R (857.f, 24.f, 26.f, 26.f);
    iconPower = R (895.f, 24.f, 26.f, 26.f);
    specL = R (34.f, 26.f, 300.f, 60.f);
    specR = R (626.f, 26.f, 300.f, 60.f);
    specB = R (200.f, 600.f, 560.f, 26.f);

    // three cards down each side: Filter / Repeat / Division on the left, Swoosh / Impact / Space on the right
    for (int i = 0; i < 3; ++i)
    {
        const float y = 104.f + (float) i * 130.f;
        cards[i]     = R (40.f,  y, 228.f, 120.f);
        cards[i + 3] = R (692.f, y, 228.f, 120.f);
    }

    juce::Slider* knobs[6] = { &filter, &repeat, &snare, &riser, &impact, &space };
    juce::ComboBox* boxes[6] = { &fBox, &rBox, &snBox, &sBox, &iBox, &spBox };
    for (int i = 0; i < 6; ++i)
    {
        const auto c = cards[i];
        const bool left = i < 3;
        knobs[i]->setVisible (! c.isEmpty());
        boxes[i]->setVisible (! c.isEmpty());
        if (c.isEmpty()) continue;
        knobs[i]->setTextBoxStyle (juce::Slider::TextBoxRight, false, juce::roundToInt (66.f * sc), juce::roundToInt (30.f * sc));
        knobs[i]->setBounds (juce::Rectangle<float> (c.getX() + (left ? 44.f : 79.f) * sc, c.getY() + 26.f * sc,
                                                     136.f * sc, 64.f * sc).toNearestInt());
        boxes[i]->setBounds (juce::Rectangle<float> (c.getX() + (left ? 25.f : 57.f) * sc, c.getY() + 92.f * sc,
                                                     146.f * sc, 22.f * sc).toNearestInt());
    }

    // the build ring and the vortex inside it
    build.setBounds  (R (310.f, 124.f, 340.f, 340.f).toNearestInt());
    portal.setBounds (R (370.f, 184.f, 220.f, 220.f).toNearestInt());

    presetBox.setBounds (R (52.f, 526.f, 272.f, 28.f).toNearestInt());
    statusChip = R (52.f, 563.f, 272.f, 22.f);

    // LIFT takes the middle of the deck (the build drops by itself, so there is no DROP button)
    startBtn.setBounds (R (350.f, 520.f, 260.f, 62.f).toNearestInt());

    barsBox.setBounds  (R (640.f, 530.f, 86.f, 28.f).toNearestInt());
    curveBox.setBounds (R (736.f, 530.f, 86.f, 28.f).toNearestInt());
    snapBox.setBounds  (R (832.f, 530.f, 86.f, 28.f).toNearestInt());
    bgCache = {}; // redraw the static parts at the new size
}

// ---------------------------------------------------------------------------------------------
// The Ascend skin (0.11): Caleb's art (cleaned of its painted-in values by tools/skin) is the
// background; knobs, rings, read-outs, menus, meters and the sparkles are drawn live on top.
// Every number below is a position in the 3840-pixel-wide art.

void SkyliftEditor::layoutSkin()
{
    ks = (float) getWidth() / 3840.f;
    juce::Slider* knobs[6] = { &filter, &repeat, &snare, &riser, &impact, &space };
    juce::ComboBox* boxes[6] = { &fBox, &rBox, &snBox, &sBox, &iBox, &spBox };
    for (auto* k : knobs) k->setVisible (true);

    if (look == 1)
    {
        for (int i = 0; i < 6; ++i)
        {
            const float x = kKnobX[i], y = kKnobY[i];
            knobs[i]->setBounds (A (x - 150.f, y - 150.f, 300.f, 300.f).toNearestInt());
            pills[i] = A (x - 101.f, y + 67.f, 215.f, 78.f);
            const float bx0 = i < 3 ? 630.f : 3212.f, bx1 = i < 3 ? 1090.f : 3678.f;
            boxes[i]->setBounds (A (bx0, y - 42.f, bx1 - bx0, 82.f).toNearestInt());
        }
        build.setBounds  (A (1932.f - 360.f, 1123.f - 360.f, 720.f, 720.f).toNearestInt());
        portal.setBounds (A (1932.f - 248.f, 1123.f - 248.f, 496.f, 496.f).toNearestInt());
        buildPill = A (1750.f, 1325.f, 340.f, 90.f);
        startBtn.setBounds  (A (1580.f, 1440.f, 690.f, 155.f).toNearestInt());
        presetBox.setBounds (A (552.f, 1622.f, 528.f, 78.f).toNearestInt());
        barsBox.setBounds   (A (1535.f, 1622.f, 358.f, 78.f).toNearestInt());
        curveBox.setBounds  (A (2333.f, 1622.f, 402.f, 78.f).toNearestInt());
        snapBox.setBounds   (A (3157.f, 1622.f, 364.f, 78.f).toNearestInt());
        specL = A (200.f, 46.f, 633.f, 108.f);
        specR = A (2578.f, 46.f, 574.f, 108.f);
        specB = A (95.f, 1750.f, 3650.f, 125.f);
        statusChip = A (910.f, 30.f, 365.f, 130.f);
        logoRect   = A (1540.f, 0.f, 760.f, 190.f);
        iconWave   = A (3233.f, 30.f, 124.f, 124.f);
        iconGear   = A (3405.f, 30.f, 124.f, 124.f);
        iconPower  = A (3574.f, 30.f, 124.f, 124.f);
    }
    else
    {
        for (int i = 0; i < 6; ++i)
        {
            knobs[i]->setBounds (A (kCompactKnobX[i] - 100.f, kCompactKnobY - 100.f, 200.f, 200.f).toNearestInt());
            pills[i] = {};
        }
        build.setBounds  (A (1351.f - 200.f, 266.f - 200.f, 400.f, 400.f).toNearestInt());
        portal.setBounds (A (1351.f - 142.f, 266.f - 142.f, 284.f, 284.f).toNearestInt());
        buildPill = A (1255.f, 407.f, 190.f, 63.f);
        startBtn.setBounds  (A (1562.f, 214.f, 170.f, 86.f).toNearestInt());
        presetBox.setBounds (A (785.f, 194.f, 357.f, 78.f).toNearestInt());
        barsBox.setBounds   (A (3170.f, 225.f, 160.f, 72.f).toNearestInt());
        curveBox.setBounds  (A (3348.f, 225.f, 167.f, 72.f).toNearestInt());
        snapBox.setBounds   (A (3535.f, 225.f, 162.f, 72.f).toNearestInt());
        specL = specR = specB = {};
        statusChip = A (262.f, 362.f, 300.f, 65.f);
        logoRect   = A (60.f, 60.f, 640.f, 250.f);
        iconWave   = {};
        iconGear   = A (3715.f, 212.f, 90.f, 90.f);
        iconPower  = {};
    }
    bgCache = {};
}

void SkyliftEditor::paintSkin (juce::Graphics& g)
{
    using namespace juce;
    const Colour gold (SkyliftLookAndFeel::skinGold), cream (SkyliftLookAndFeel::skinCream);
    const Colour blue (SkyliftLookAndFeel::skinBlue), hi (SkyliftLookAndFeel::skinBlueHi);
    const int st = jlimit (0, 4, state);

    if (look == 1)
    {
        drawSpectrum (g, specL, 11, 0);
        drawSpectrum (g, specR, 23, 1);
        drawSpectrum (g, specB, 37, 2);

        // the value under each knob
        juce::Slider* knobs[6] = { &filter, &repeat, &snare, &riser, &impact, &space };
        g.setFont (Font (FontOptions (52.f * ks, Font::bold)));
        g.setColour (cream);
        for (int i = 0; i < 6; ++i)
            g.drawFittedText (knobs[i]->getTextFromValue (knobs[i]->getValue()), pills[i].reduced (14.f * ks, 0.f).toNearestInt(),
                              Justification::centred, 1);

        // status: light, state, clock
        const auto dot = A (951.f, 78.f, 28.f, 28.f);
        g.setColour (blue.withAlpha (st != 0 ? 0.35f : 0.12f));
        g.fillEllipse (dot.expanded (9.f * ks));
        g.setColour (st != 0 ? hi : blue.withAlpha (0.55f));
        g.fillEllipse (dot);
        Font sf (FontOptions (44.f * ks, Font::bold));
        sf.setExtraKerningFactor (0.06f);
        g.setFont (sf);
        g.setColour (gold);
        g.drawFittedText (kSkinStates[st], A (1000.f, 46.f, 262.f, 54.f).toNearestInt(), Justification::centredLeft, 1);
        Font sm (FontOptions (30.f * ks));
        sm.setExtraKerningFactor (0.15f);
        g.setFont (sm);
        g.setColour (synced ? cream : cream.withAlpha (0.6f));
        g.drawText (synced ? "HOST SYNC" : "FREE CLOCK", A (1000.f, 100.f, 262.f, 40.f), Justification::centredLeft);

        // the power icon glows while Ascend is working on the audio
        if (activeLit)
        {
            const auto pc = iconPower.getCentre();
            const float r = iconPower.getWidth() * 0.5f;
            g.setColour (hi.withAlpha (0.16f));
            g.fillEllipse (pc.x - r, pc.y - r, r * 2.f, r * 2.f);
            g.setColour (hi.withAlpha (0.75f));
            g.drawEllipse (pc.x - r * 0.9f, pc.y - r * 0.9f, r * 1.8f, r * 1.8f, jmax (1.f, 4.f * ks));
        }
    }
    else
    {
        Font sf (FontOptions (36.f * ks, Font::bold));
        sf.setExtraKerningFactor (0.08f);
        g.setFont (sf);
        g.setColour (st != 0 ? gold : gold.withAlpha (0.7f));
        g.drawText (kSkinStates[st], statusChip, Justification::centred);
    }

    g.setFont (Font (FontOptions ((look == 1 ? 54.f : 40.f) * ks, Font::bold)));
    g.setColour (cream);
    g.drawText (String (buildPct()) + "%", buildPill, Justification::centred);
}
