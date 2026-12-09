#include "PluginEditor.h"
#include <array>

namespace
{
    const char* kCardNames[6] = { "FILTER RISE", "BEAT REPEAT", "SNARE ROLL", "SWOOSH", "IMPACT", "SPACE" };
    const char* kStateNames[5] = { "IDLE", "ARMED: WAITING FOR THE GRID", "BUILDING", "AT PEAK: HIT DROP", "DROP ARMED" };
    constexpr int kSegments = 24;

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
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 22);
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
    fillCombo (v, "snType",   snBox);
    fillCombo (v, "spType",   spBox);
    for (auto* box : { &presetBox, &barsBox, &curveBox, &snapBox, &fBox, &rBox, &sBox, &iBox, &snBox, &spBox })
        addAndMakeVisible (*box);

    startBtn.getProperties().set ("solid", true);
    startBtn.onClick = [this] { flipParam ("autoStart"); };
    dropBtn.onClick  = [this] { flipParam ("drop"); };
    addAndMakeVisible (startBtn);
    addAndMakeVisible (dropBtn);

    buildA  = std::make_unique<SA> (v, "build",  build);
    filterA = std::make_unique<SA> (v, "filter", filter);
    repeatA = std::make_unique<SA> (v, "repeat", repeat);
    riserA  = std::make_unique<SA> (v, "riser",  riser);
    impactA = std::make_unique<SA> (v, "impact", impact);
    snareA  = std::make_unique<SA> (v, "snare",  snare);
    spaceA  = std::make_unique<SA> (v, "space",  space);
    presetA = std::make_unique<CA> (v, "preset",   presetBox);
    barsA   = std::make_unique<CA> (v, "autoBars", barsBox);
    curveA  = std::make_unique<CA> (v, "curve",    curveBox);
    snapA   = std::make_unique<CA> (v, "snap",     snapBox);
    fA      = std::make_unique<CA> (v, "fType",    fBox);
    rA      = std::make_unique<CA> (v, "rMode",    rBox);
    sA      = std::make_unique<CA> (v, "sType",    sBox);
    iA      = std::make_unique<CA> (v, "iType",    iBox);
    snA     = std::make_unique<CA> (v, "snType",   snBox);
    spA     = std::make_unique<CA> (v, "spType",   spBox);

    for (auto* s : { &filter, &repeat, &riser, &impact, &snare, &space })
    {
        s->textFromValueFunction = [] (double val) { return juce::String (juce::roundToInt (val * 100.0)) + "%"; };
        s->valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
        s->updateText();
    }

    lastOnsets = proc.onsetCount.load();
    lastDrops  = proc.dropCount.load();
    setThemeIndex (themeIdx);

    // Resizable: drag the corner handle, or pick a size from the logo menu.
    // The whole interface scales together, and the size is remembered with the project.
    setResizable (true, true);
    setResizeLimits (480, 405, 1920, 1620);
    getConstrainer()->setFixedAspectRatio (960.0 / 810.0);
    const int savedW = juce::jlimit (480, 1920, (int) proc.apvts.state.getProperty ("editorW", 840));
    setSize (savedW, juce::roundToInt ((double) savedW * 810.0 / 960.0));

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
    riser.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a2));
    impact.setColour (juce::Slider::rotarySliderFillColourId, C (TC::a2));
    snare.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a1));
    space.setColour  (juce::Slider::rotarySliderFillColourId, C (TC::a2));

    startBtn.getProperties().set ("accent", (juce::int64) C (TC::a1).getARGB());
    dropBtn.getProperties().set  ("accent", (juce::int64) C (TC::a2).getARGB());
    startBtn.setColour (juce::TextButton::textColourOffId, C (TC::onA1));
    startBtn.setColour (juce::TextButton::textColourOnId,  C (TC::onA1));
    dropBtn.setColour  (juce::TextButton::textColourOffId, C (TC::a2text));
    dropBtn.setColour  (juce::TextButton::textColourOnId,  C (TC::a2text));

    // setColour makes each control refresh its cached text colours
    for (auto* s : { &filter, &repeat, &riser, &impact, &snare, &space })
        s->setColour (juce::Slider::textBoxTextColourId, C (TC::text));
    for (auto* b : { &presetBox, &barsBox, &curveBox, &snapBox, &fBox, &rBox, &sBox, &iBox, &snBox, &spBox })
    {
        b->setColour (juce::ComboBox::textColourId, C (TC::text));
        b->setColour (juce::ComboBox::backgroundColourId, C (TC::dd));
        b->setColour (juce::ComboBox::outlineColourId, C (TC::border));
        b->setColour (juce::ComboBox::arrowColourId, C (TC::muted));
    }
    repaint();
}

void SkyliftEditor::showThemeMenu()
{
    juce::PopupMenu m;
    m.setLookAndFeel (&laf);
    m.addSectionHeader ("Color scheme");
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
        item.isTicked = (i == themeIdx);
        item.image = std::move (icon);
        m.addItem (std::move (item));
    }

    m.addSeparator();
    m.addSectionHeader ("Window size");
    static const int kSizes[5] = { 50, 75, 100, 125, 150 };
    for (int i = 0; i < 5; ++i)
    {
        const bool ticked = std::abs (getWidth() - 960 * kSizes[i] / 100) < 24;
        m.addItem (100 + i, juce::String (kSizes[i]) + "%", true, ticked);
    }

    juce::Component::SafePointer<SkyliftEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options()
                         .withTargetScreenArea (localAreaToGlobal (logoRect.toNearestInt()))
                         .withMinimumWidth (190),
                     [safe] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         if (r >= 100)
                         {
                             const int pct = std::array<int, 5> { 50, 75, 100, 125, 150 }[(size_t) (r - 100)];
                             const int w = 960 * pct / 100;
                             safe->setSize (w, juce::roundToInt ((double) w * 810.0 / 960.0));
                         }
                         else
                             safe->setThemeIndex (r - 1);
                     });
}

void SkyliftEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getEventRelativeTo (this).position;
    if (e.eventComponent == this && (logoRect.contains (p)))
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
        const bool overLogo = logoRect.contains (p);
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

    // Save CPU: when Skylift is idle and no audio is coming in, the sparkles drift at 10 fps
    // instead of 30 (any hit, drop or build brings full speed back at once).
    const bool driving = proc.autoDriving.load();
    const bool quiet = proc.bypassed.load() && inL < 0.012f && ! driving && st == 0 && ! onset && ! dropped;
    portalDt += dt;
    if (! quiet || ++quietTicks >= 3)
    {
        portal.step (portalDt, b, juce::jlimit (0.f, 1.f, inL * 1.6f), inL > 0.012f, onset, dropped);
        portalDt = 0.f;
        quietTicks = 0;
    }

    // pulse the buttons while armed / building (repaint only when their glow changes)
    const float pulse = 0.5f + 0.5f * std::sin ((float) blink * 0.45f);
    const float startLit = st == 1 ? pulse : (st == 2 || st == 3) ? 1.f : 0.f;
    const float dropLit  = st == 4 ? pulse : (st == 3 ? 0.6f * pulse + 0.4f : 0.f);
    if (std::abs (startLit - lastStartLit) > 0.01f)
    {
        startBtn.getProperties().set ("lit", (double) startLit);
        startBtn.repaint();
        lastStartLit = startLit;
    }
    if (std::abs (dropLit - lastDropLit) > 0.01f)
    {
        dropBtn.getProperties().set ("lit", (double) dropLit);
        dropBtn.repaint();
        lastDropLit = dropLit;
    }

    // While Auto Build drives the level, the big ring shows that level; otherwise it shows the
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

    if (std::abs (b - level) > 0.002f || st != state || sy != synced)
    {
        level = b; state = st; synced = sy;
        repaint (meterBar.expanded (30.f * sc, 14.f * sc).toNearestInt());
        repaint (statusChip.toNearestInt());
    }
}

void SkyliftEditor::drawLogo (juce::Graphics& g)
{
    using namespace juce;
    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };

    // Mark: a ring holding two rising chevrons (a lift off the ground) and a glowing base line
    const float ms = 54.f * sc;
    const float mx0 = 331.f * sc, my0 = 28.f * sc;
    const auto mk = [&] (float x, float y) { return Point<float> (mx0 + x / 52.f * ms, my0 + y / 52.f * ms); };

    const auto ctr = mk (26.f, 26.f);
    const float rr = 23.f / 52.f * ms;
    g.setColour (C (TC::bg0));
    g.fillEllipse (ctr.x - rr, ctr.y - rr, rr * 2.f, rr * 2.f);
    g.setGradientFill (ColourGradient (C (TC::a1), mk (0, 0).x, mk (0, 0).y, C (TC::a2), mk (52, 52).x, mk (52, 52).y, false));
    g.drawEllipse (ctr.x - rr, ctr.y - rr, rr * 2.f, rr * 2.f, 2.5f * sc);

    const auto chevron = [&] (float dy)
    {
        Path p;
        p.startNewSubPath (mk (14.f, 29.f + dy));
        p.lineTo (mk (26.f, 17.f + dy));
        p.lineTo (mk (38.f, 29.f + dy));
        return p;
    };
    const PathStrokeType st (3.8f * sc, PathStrokeType::curved, PathStrokeType::rounded);
    g.setColour (C (TC::a2).withAlpha (0.55f));
    g.strokePath (chevron (8.f), st);
    g.setColour (C (TC::a1).withAlpha (0.25f));
    g.strokePath (chevron (-1.f), PathStrokeType (8.f * sc, PathStrokeType::curved, PathStrokeType::rounded));
    ColourGradient cg (C (TC::a1), mk (14, 17).x, mk (14, 17).y, C (TC::text2), mk (38, 29).x, mk (38, 29).y, false);
    g.setGradientFill (cg);
    g.strokePath (chevron (-1.f), st);

    const auto bl = mk (26.f, 41.5f);
    g.setColour (C (TC::a1).withAlpha (0.25f));
    g.fillEllipse (bl.x - 9.f / 52.f * ms, bl.y - 1.8f / 52.f * ms, 18.f / 52.f * ms, 3.6f / 52.f * ms);
    g.setColour (C (TC::text2));
    g.drawLine (mk (20, 41.5f).x, mk (20, 41.5f).y, mk (32, 41.5f).x, mk (32, 41.5f).y, 2.2f * sc);

    // Wordmark: SKY (light) LIFT (bold), wide-tracked, gradient fill with a soft glow
    Font f1 (FontOptions (32.f * sc));
    Font f2 (FontOptions (32.f * sc, Font::bold));
    f1.setExtraKerningFactor (0.22f);
    f2.setExtraKerningFactor (0.22f);
    const float x0 = mx0 + ms + 16.f * sc;
    const float base = 51.f * sc;
    GlyphArrangement ga1, ga2;
    ga1.addLineOfText (f1, "SKY", x0, base);
    const float w1 = ga1.getBoundingBox (0, -1, true).getWidth();
    ga2.addLineOfText (f2, "LIFT", x0 + w1 + 10.f * sc, base);
    Path word;
    ga1.createPath (word);
    ga2.createPath (word);
    const auto wb = word.getBounds();

    g.setColour (C (TC::a1).withAlpha (0.10f));
    g.strokePath (word, PathStrokeType (7.f * sc, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour (C (TC::a1).withAlpha (0.12f));
    g.strokePath (word, PathStrokeType (3.5f * sc, PathStrokeType::curved, PathStrokeType::rounded));
    ColourGradient gr (C (TC::text2), wb.getX(), 0.f, C (TC::a2), wb.getRight(), 0.f, false);
    gr.addColour (0.55, C (TC::a1));
    g.setGradientFill (gr);
    g.fillPath (word);

    Font tag (FontOptions (11.f * sc));
    tag.setExtraKerningFactor (0.42f);
    g.setFont (tag);
    g.setColour (C (TC::muted));
    g.drawText ("RISE  /  DROP  /  REPEAT", Rectangle<float> (x0 + 2.f * sc, 56.f * sc, 300.f * sc, 16.f * sc),
                Justification::centredLeft);
}

void SkyliftEditor::paint (juce::Graphics& g)
{
    using namespace juce;
    const auto C = [this] (TC::ThemeColour c) { return laf.col (c); };

    g.fillAll (C (TC::bg0));

    // header rules and logo
    const float rule = 70.f * sc;
    g.setGradientFill (ColourGradient (C (TC::a1).withAlpha (0.f), 34.f * sc, rule,
                                       C (TC::a1).withAlpha (0.55f), 312.f * sc, rule, false));
    g.fillRect (Rectangle<float> (34.f * sc, rule, 278.f * sc, 1.f));
    g.setGradientFill (ColourGradient (C (TC::a1).withAlpha (0.55f), 652.f * sc, rule,
                                       C (TC::a1).withAlpha (0.f), 780.f * sc, rule, false));
    g.fillRect (Rectangle<float> (652.f * sc, rule, 140.f * sc, 1.f));
    drawLogo (g);

    // portal panel
    const auto panel = Rectangle<float> (14.f * sc, 98.f * sc, 932.f * sc, 548.f * sc);
    ColourGradient pg (C (TC::panelA), panel.getCentreX(), panel.getCentreY(),
                       C (TC::panelC), panel.getX(), panel.getY(), true);
    pg.addColour (0.55, C (TC::panelB));
    g.setGradientFill (pg);
    g.fillRoundedRectangle (panel, 28.f * sc);
    g.setColour (C (TC::border));
    g.drawRoundedRectangle (panel.reduced (1.f), 28.f * sc, 2.f);

    // module cards
    Font lab (FontOptions (12.f * sc));
    lab.setExtraKerningFactor (0.16f);
    for (int i = 0; i < 6; ++i)
    {
        g.setColour (C (TC::card));
        g.fillRoundedRectangle (cards[i], 14.f * sc);
        g.setColour (C (TC::cardBorder));
        g.drawRoundedRectangle (cards[i].reduced (0.5f), 14.f * sc, 1.f);
        g.setColour (C (TC::muted));
        g.setFont (lab);
        g.drawText (kCardNames[i], cards[i].withHeight (26.f * sc), Justification::centred);
    }

    // deck
    const auto deck = Rectangle<float> (14.f * sc, 660.f * sc, 932.f * sc, 136.f * sc);
    g.setGradientFill (ColourGradient (C (TC::deckA), 0.f, deck.getY(), C (TC::deckB), 0.f, deck.getBottom(), false));
    g.fillRoundedRectangle (deck, 22.f * sc);
    g.saveState();
    Path dclip;
    dclip.addRoundedRectangle (deck, 22.f * sc);
    g.reduceClipRegion (dclip);
    g.setColour (Colours::white.withAlpha (0.025f));
    for (float y = deck.getY(); y < deck.getBottom(); y += 6.f * sc)
        g.fillRect (deck.getX(), y, deck.getWidth(), 1.f);
    g.restoreState();
    g.setColour (C (TC::border));
    g.drawRoundedRectangle (deck.reduced (0.5f), 22.f * sc, 1.f);

    // small labels over the deck dropdowns
    Font small (FontOptions (10.f * sc));
    small.setExtraKerningFactor (0.18f);
    g.setFont (small);
    g.setColour (C (TC::muted));
    g.drawText ("PRESET", Rectangle<float> (36.f * sc, 672.f * sc, 200.f * sc, 14.f * sc), Justification::centredLeft);
    g.drawText ("LENGTH", Rectangle<float> (652.f * sc, 700.f * sc, 84.f * sc, 14.f * sc), Justification::centredLeft);
    g.drawText ("CURVE",  Rectangle<float> (748.f * sc, 700.f * sc, 84.f * sc, 14.f * sc), Justification::centredLeft);
    g.drawText ("SNAP",   Rectangle<float> (844.f * sc, 700.f * sc, 84.f * sc, 14.f * sc), Justification::centredLeft);

    // status chip: build state + clock source
    g.setColour (C (TC::dd));
    g.fillRoundedRectangle (statusChip, 10.f * sc);
    g.setColour (state == 0 ? C (TC::border) : C (TC::a1));
    g.drawRoundedRectangle (statusChip.reduced (0.5f), 10.f * sc, 1.f);
    g.setColour (state == 0 ? C (TC::muted) : C (TC::a1));
    g.fillEllipse (statusChip.getX() + 10.f * sc, statusChip.getCentreY() - 4.f * sc, 8.f * sc, 8.f * sc);
    Font sf (FontOptions (10.5f * sc, Font::bold));
    sf.setExtraKerningFactor (0.08f);
    g.setFont (sf);
    g.setColour (C (TC::text));
    g.drawText (kStateNames[jlimit (0, 4, state)],
                statusChip.withTrimmedLeft (26.f * sc).withTrimmedRight (60.f * sc), Justification::centredLeft);
    g.setColour (synced ? C (TC::a1) : C (TC::muted));
    g.setFont (small);
    g.drawText (synced ? "HOST SYNC" : "FREE CLOCK", statusChip.withTrimmedRight (10.f * sc), Justification::centredRight);

    // level meter
    const float gap = 3.f * sc;
    const float segW = (meterBar.getWidth() - gap * (float) (kSegments - 1)) / (float) kSegments;
    const int lit = roundToInt (level * (float) kSegments);
    for (int i = 0; i < kSegments; ++i)
    {
        const auto seg = Rectangle<float> (meterBar.getX() + (float) i * (segW + gap), meterBar.getY(),
                                           segW, meterBar.getHeight());
        g.setColour (i < lit ? C (TC::a1).interpolatedWith (C (TC::a2), (float) i / (float) (kSegments - 1))
                             : C (TC::track));
        g.fillRoundedRectangle (seg, 2.f * sc);
    }
}

void SkyliftEditor::resized()
{
    sc = (float) getWidth() / 960.f;
    proc.apvts.state.setProperty ("editorW", getWidth(), nullptr);
    auto R = [this] (float x, float y, float w, float h)
    {
        return juce::Rectangle<float> (x * sc, y * sc, w * sc, h * sc);
    };

    logoRect  = R (316.f, 18.f, 330.f, 62.f);

    // three cards down each side: Filter / Repeat / Snare on the left, Swoosh / Impact / Space on the right
    for (int i = 0; i < 3; ++i)
    {
        const float y = 114.f + (float) i * 176.f;
        cards[i]     = R (36.f,  y, 200.f, 164.f);
        cards[i + 3] = R (724.f, y, 200.f, 164.f);
    }

    juce::Slider* knobs[6] = { &filter, &repeat, &snare, &riser, &impact, &space };
    juce::ComboBox* boxes[6] = { &fBox, &rBox, &snBox, &sBox, &iBox, &spBox };
    for (int i = 0; i < 6; ++i)
    {
        const auto c = cards[i];
        knobs[i]->setTextBoxStyle (juce::Slider::TextBoxBelow, false, juce::roundToInt (70.f * sc), juce::roundToInt (18.f * sc));
        knobs[i]->setBounds (juce::Rectangle<float> (c.getX() + 30.f * sc, c.getY() + 24.f * sc,
                                                     140.f * sc, 96.f * sc).toNearestInt());
        boxes[i]->setBounds (juce::Rectangle<float> (c.getX() + 14.f * sc, c.getY() + 124.f * sc,
                                                     172.f * sc, 30.f * sc).toNearestInt());
    }

    // portal: 420 ring around a 310 sparkle circle, centred in the panel
    build.setBounds  (R (270.f, 162.f, 420.f, 420.f).toNearestInt());
    portal.setBounds (R (325.f, 217.f, 310.f, 310.f).toNearestInt());

    presetBox.setBounds (R (36.f, 688.f, 280.f, 34.f).toNearestInt());
    statusChip = R (36.f, 738.f, 280.f, 34.f);

    meterBar = R (342.f, 676.f, 276.f, 14.f);
    startBtn.setBounds (R (320.f, 700.f, 192.f, 64.f).toNearestInt());
    dropBtn.setBounds  (R (512.f, 700.f, 128.f, 64.f).toNearestInt());

    barsBox.setBounds  (R (652.f, 716.f, 84.f, 34.f).toNearestInt());
    curveBox.setBounds (R (748.f, 716.f, 84.f, 34.f).toNearestInt());
    snapBox.setBounds  (R (844.f, 716.f, 84.f, 34.f).toNearestInt());
}
