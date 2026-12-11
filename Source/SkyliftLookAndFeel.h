#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Themes.h"

// Theme-aware look: metal knobs with glowing arcs, a big ring-style Build control,
// glowing buttons and dark dropdowns. Switch themes with setTheme().
class SkyliftLookAndFeel : public juce::LookAndFeel_V4
{
public:
    SkyliftLookAndFeel() { setTheme (0); }

    int getThemeIndex() const { return themeIdx; }
    juce::Colour col (TC::ThemeColour c) const { return juce::Colour (kThemes[themeIdx].c[c]); }

    void setTheme (int idx)
    {
        themeIdx = juce::jlimit (0, kNumThemes - 1, idx);
        using juce::Colour;
        setColour (juce::ComboBox::textColourId, col (TC::text));
        setColour (juce::ComboBox::backgroundColourId, col (TC::dd));
        setColour (juce::ComboBox::outlineColourId, col (TC::border));
        setColour (juce::ComboBox::arrowColourId, col (TC::muted));
        setColour (juce::PopupMenu::backgroundColourId, col (TC::dd));
        setColour (juce::PopupMenu::textColourId, col (TC::text));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, col (TC::border));
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::Slider::textBoxTextColourId, col (TC::text));
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        using namespace juce;

        const auto bounds = Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
        const auto c = bounds.getCentre();
        const float R = jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const bool big = (bool) s.getProperties().getWithDefault ("big", false);
        const Colour accent = s.findColour (Slider::rotarySliderFillColourId);
        // The big Build ring shows the level the plugin is really at (set by the editor),
        // so it climbs during LIFT even though the manual Build knob is not moving.
        if (big && s.getProperties().contains ("shown"))
            pos = jlimit (0.f, 1.f, (float) (double) s.getProperties()["shown"]);
        const float angle = startAngle + pos * (endAngle - startAngle);
        const auto ring = [&] (float r, float wdt, Colour col)
        {
            g.setColour (col);
            g.drawEllipse (c.x - r, c.y - r, r * 2.f, r * 2.f, wdt);
        };

        if (big)
        {
            // metal outer ring
            const float outR = R * 0.97f;
            ColourGradient mg (col (TC::metalA), c.x - R, c.y - R, col (TC::metalC), c.x + R, c.y + R, false);
            mg.addColour (0.3, col (TC::metalC));
            mg.addColour (0.55, col (TC::metalA));
            mg.addColour (0.8, col (TC::metalB));
            g.setGradientFill (mg);
            g.drawEllipse (c.x - outR, c.y - outR, outR * 2.f, outR * 2.f, R * 0.05f);
            ring (outR + R * 0.03f, 1.f, accent.withAlpha (0.6f));
            ring (outR - R * 0.03f, 1.f, col (TC::bg0).withAlpha (0.8f));
            ring (R * 0.88f, R * 0.06f, col (TC::bg0).withAlpha (0.55f));

            // tick marks
            for (int i = 0; i < 72; ++i)
            {
                const float a = (float) i / 72.f * MathConstants<float>::twoPi;
                const float r0 = R * (i % 6 == 0 ? 0.84f : 0.86f), r1 = R * 0.90f;
                g.setColour (col (TC::text).withAlpha (i % 6 == 0 ? 0.5f : 0.22f));
                g.drawLine (c.x + r0 * std::sin (a), c.y - r0 * std::cos (a), c.x + r1 * std::sin (a), c.y - r1 * std::cos (a), 1.f);
            }

            // track and glowing value arc
            const float ringR = R * 0.80f;
            const float thick = R * 0.035f;
            Path track;
            track.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, endAngle, true);
            g.setColour (col (TC::track).withAlpha (0.8f));
            g.strokePath (track, PathStrokeType (thick));
            if (pos > 0.001f)
            {
                Path val;
                val.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, angle, true);
                g.setColour (accent.withAlpha (0.12f));
                g.strokePath (val, PathStrokeType (thick + R * 0.10f, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (accent.withAlpha (0.25f));
                g.strokePath (val, PathStrokeType (thick + R * 0.045f, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (accent.brighter (0.3f));
                g.strokePath (val, PathStrokeType (thick, PathStrokeType::curved, PathStrokeType::rounded));
            }
            ring (R * 0.74f, 1.5f, accent.withAlpha (0.75f));

            // beat-repeat divisions: each quarter of the ring is one step (the Build knob and a
            // Lift build both cross into the next step at these marks)
            {
                const char* const divs[4] = { "1/4", "1/8", "1/16", "1/32" };
                Font df (FontOptions (R * 0.068f, Font::bold));
                g.setFont (df);
                for (int k = 0; k < 4; ++k)
                {
                    const float f = (float) k / 4.f;
                    const float a = startAngle + f * (endAngle - startAngle);
                    const bool reached = pos >= f + 1.0e-4f || (k == 0 && pos > 0.001f);
                    const float sa = std::sin (a), ca = std::cos (a);
                    g.setColour ((reached ? accent.brighter (0.5f) : col (TC::text)).withAlpha (reached ? 1.f : 0.6f));
                    g.drawLine (c.x + R * 0.74f * sa, c.y - R * 0.74f * ca, c.x + R * 0.87f * sa, c.y - R * 0.87f * ca, 2.f);
                    // the label sits just past the mark (clockwise), inside the ring
                    const float la = a + 0.16f;
                    const float lr = R * 0.695f;
                    const auto lc = Point<float> (c.x + lr * std::sin (la), c.y - lr * std::cos (la));
                    const auto box = Rectangle<float> (R * 0.20f, R * 0.085f).withCentre (lc);
                    g.setColour (col (TC::bg0).withAlpha (0.7f));
                    g.fillRoundedRectangle (box, R * 0.03f);
                    g.setColour ((reached ? accent.brighter (0.6f) : col (TC::text)).withAlpha (reached ? 1.f : 0.75f));
                    g.drawText (divs[k], box, Justification::centred);
                }
            }

            // glowing handle
            const float hx = c.x + ringR * std::sin (angle);
            const float hy = c.y - ringR * std::cos (angle);
            for (int k = 4; k >= 1; --k)
            {
                g.setColour (accent.withAlpha (0.12f));
                const float rr = R * (0.035f + 0.02f * (float) k);
                g.fillEllipse (hx - rr, hy - rr, rr * 2.f, rr * 2.f);
            }
            g.setColour (col (TC::text2));
            g.fillEllipse (hx - R * 0.035f, hy - R * 0.035f, R * 0.07f, R * 0.07f);

            // readout in the middle
            const auto drawShadowed = [&] (const String& t, Rectangle<float> r, Colour fill)
            {
                g.setColour (col (TC::bg0).withAlpha (0.85f));
                for (auto o : { Point<float> (-2.f, 0.f), Point<float> (2.f, 0.f), Point<float> (0.f, -2.f), Point<float> (0.f, 2.f) })
                    g.drawText (t, r.translated (o.x, o.y), Justification::centred);
                g.setColour (fill);
                g.drawText (t, r, Justification::centred);
            };
            Font lab (FontOptions (R * 0.085f));
            lab.setExtraKerningFactor (0.3f);
            g.setFont (lab);
            drawShadowed ("BUILD", Rectangle<float> (c.x - R * 0.5f, c.y - R * 0.47f, R, R * 0.14f), col (TC::text));
            g.setFont (Font (FontOptions (R * 0.40f, Font::bold)));
            drawShadowed (String (roundToInt (pos * 100.f)) + "%",
                          Rectangle<float> (c.x - R * 0.6f, c.y - R * 0.27f, R * 1.2f, R * 0.54f), col (TC::text2));
            return;
        }

        // small knob: a ring of ticks that light up, a glowing arc, and a black metal cap
        const float tickR = R * 0.97f;
        for (int i = 0; i <= 30; ++i)
        {
            const float a = startAngle + (endAngle - startAngle) * (float) i / 30.f;
            const bool on = (float) i / 30.f <= pos + 1.0e-4f && pos > 0.001f;
            g.setColour (on ? accent : col (TC::track));
            const float r0 = tickR - R * 0.07f;
            g.drawLine (c.x + r0 * std::sin (a), c.y - r0 * std::cos (a), c.x + tickR * std::sin (a), c.y - tickR * std::cos (a), R * 0.045f);
        }
        const float ringR = R * 0.80f;
        Path track;
        track.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, endAngle, true);
        g.setColour (col (TC::track));
        g.strokePath (track, PathStrokeType (R * 0.05f));
        if (pos > 0.001f)
        {
            Path val;
            val.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, angle, true);
            g.setColour (accent.withAlpha (0.25f));
            g.strokePath (val, PathStrokeType (R * 0.16f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent);
            g.strokePath (val, PathStrokeType (R * 0.06f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        const float capR = R * 0.68f;
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillEllipse (c.x - capR - 2.f, c.y - capR + 1.f, (capR + 2.f) * 2.f, (capR + 2.f) * 2.f);
        // silver rim
        g.setGradientFill (ColourGradient (col (TC::metalA), c.x - capR, c.y - capR, col (TC::metalC), c.x + capR, c.y + capR, false));
        g.fillEllipse (c.x - capR, c.y - capR, capR * 2.f, capR * 2.f);
        // black brushed face with a light streak
        const float faceR = capR * 0.86f;
        ColourGradient face (Colour (0xff3a3d44), c.x - faceR * 0.3f, c.y - faceR * 0.5f, Colour (0xff050608), c.x + faceR, c.y + faceR, true);
        g.setGradientFill (face);
        g.fillEllipse (c.x - faceR, c.y - faceR, faceR * 2.f, faceR * 2.f);
        Path streak;
        streak.addPieSegment (c.x - faceR, c.y - faceR, faceR * 2.f, faceR * 2.f, -0.9f, -0.3f, 0.f);
        streak.addPieSegment (c.x - faceR, c.y - faceR, faceR * 2.f, faceR * 2.f, 2.25f, 2.85f, 0.f);
        g.setColour (Colours::white.withAlpha (0.10f));
        g.fillPath (streak);
        g.setColour (Colours::white.withAlpha (0.12f));
        g.drawEllipse (c.x - faceR, c.y - faceR, faceR * 2.f, faceR * 2.f, 1.f);

        // pointer: a short white line at the edge
        const float p0 = faceR * 0.55f, p1 = faceR * 0.9f;
        g.setColour (accent.withAlpha (0.4f));
        g.drawLine (c.x + p0 * std::sin (angle), c.y - p0 * std::cos (angle), c.x + p1 * std::sin (angle), c.y - p1 * std::cos (angle), R * 0.12f);
        g.setColour (Colours::white);
        g.drawLine (c.x + p0 * std::sin (angle), c.y - p0 * std::cos (angle), c.x + p1 * std::sin (angle), c.y - p1 * std::cos (angle), R * 0.05f);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                               bool highlighted, bool down) override
    {
        using namespace juce;
        const auto r = b.getLocalBounds().toFloat().reduced (8.f);
        const Colour accent ((uint32) (int64) b.getProperties().getWithDefault ("accent", (int64) 0xff5ee1ff));
        const float lit = (float) (double) b.getProperties().getWithDefault ("lit", 0.0); // 0..1 activity glow
        const float corner = r.getHeight() * 0.5f;

        // glow around the pill (stronger while building or when hovered)
        const float glow = 0.35f + 0.65f * lit + (highlighted ? 0.25f : 0.f);
        for (int k = 4; k >= 1; --k)
        {
            g.setColour (accent.withAlpha (0.06f * glow));
            g.fillRoundedRectangle (r.expanded ((float) k * 2.f), corner + (float) k * 2.f);
        }
        // deep fill
        const Colour top = accent.withMultipliedBrightness (down ? 0.35f : 0.45f + 0.2f * lit).withMultipliedSaturation (1.1f);
        g.setGradientFill (ColourGradient (top, 0.f, r.getY(), col (TC::bg0).interpolatedWith (accent, 0.18f), 0.f, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        // inner sheen
        g.setColour (Colours::white.withAlpha (0.08f + 0.06f * lit));
        g.fillRoundedRectangle (r.reduced (4.f).withHeight (r.getHeight() * 0.38f), corner);
        // bright rim
        g.setColour (accent.brighter (0.4f));
        g.drawRoundedRectangle (r, corner, 2.5f);
        g.setColour (Colours::white.withAlpha (0.35f + 0.3f * lit));
        g.drawRoundedRectangle (r.reduced (2.5f), corner - 2.5f, 0.8f);
    }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (juce::Font (juce::FontOptions ((float) s.getTextBoxHeight() * 0.72f, juce::Font::bold)));
        l->setJustificationType (juce::Justification::centredLeft);
        return l;
    }

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
    {
        juce::Font f (juce::FontOptions ((float) buttonHeight * 0.34f, juce::Font::bold));
        f.setExtraKerningFactor (0.10f);
        return f;
    }

    juce::Font getComboBoxFont (juce::ComboBox& box) override
    {
        return juce::Font (juce::FontOptions ((float) box.getHeight() * 0.50f));
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int,
                       juce::ComboBox& box) override
    {
        using namespace juce;
        const auto r = Rectangle<float> (0.f, 0.f, (float) w, (float) h).reduced (0.5f);
        // pill: dark fill, thin light rim
        const float rad = r.getHeight() * 0.5f;
        g.setColour (box.findColour (ComboBox::backgroundColourId).withAlpha (0.92f));
        g.fillRoundedRectangle (r, rad);
        g.setColour (box.findColour (ComboBox::textColourId).withAlpha (0.38f));
        g.drawRoundedRectangle (r, rad, 1.f);

        Path chevron;
        const float u = (float) h / 34.f;
        const float cx = (float) w - 17.f * u, cy = (float) h * 0.5f;
        chevron.startNewSubPath (cx - 5.f * u, cy - 2.5f * u);
        chevron.lineTo (cx, cy + 2.5f * u);
        chevron.lineTo (cx + 5.f * u, cy - 2.5f * u);
        g.setColour (box.findColour (ComboBox::textColourId));
        g.strokePath (chevron, PathStrokeType (1.8f * u, PathStrokeType::curved, PathStrokeType::rounded));
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        const int hh = box.getHeight();
        label.setBounds (hh * 4 / 10, 1, box.getWidth() - hh - hh * 2 / 10, hh - 2);
        label.setFont (getComboBoxFont (box));
    }

private:
    int themeIdx = 0;
};
