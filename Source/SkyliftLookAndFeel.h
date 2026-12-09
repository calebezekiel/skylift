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
        // so it climbs during Auto Build even though the manual Build knob is not moving.
        if (big && s.getProperties().contains ("shown"))
            pos = jlimit (0.f, 1.f, (float) (double) s.getProperties()["shown"]);
        const float angle = startAngle + pos * (endAngle - startAngle);

        if (big)
        {
            // ring-style build control: the sparkle portal sits inside it
            const float ringR = R * 0.933f;
            const float thick = R * 0.057f;
            const PathStrokeType stroke (thick, PathStrokeType::curved, PathStrokeType::rounded);

            g.setColour (col (TC::cardBorder));
            g.drawEllipse (c.x - R * 0.99f, c.y - R * 0.99f, R * 1.98f, R * 1.98f, 1.f);

            Path track;
            track.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, endAngle, true);
            g.setColour (col (TC::track));
            g.strokePath (track, stroke);

            if (pos > 0.001f)
            {
                Path val;
                val.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, angle, true);
                g.setColour (accent.withAlpha (0.10f));
                g.strokePath (val, PathStrokeType (thick + R * 0.12f, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (accent.withAlpha (0.20f));
                g.strokePath (val, PathStrokeType (thick + R * 0.06f, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (accent);
                g.strokePath (val, stroke);
            }

            const float hx = c.x + ringR * std::sin (angle);
            const float hy = c.y - ringR * std::cos (angle);
            for (int k = 3; k >= 1; --k)
            {
                g.setColour (accent.withAlpha (0.12f));
                const float rr = R * (0.038f + 0.022f * (float) k);
                g.fillEllipse (hx - rr, hy - rr, rr * 2.f, rr * 2.f);
            }
            g.setColour (col (TC::text2));
            g.fillEllipse (hx - R * 0.038f, hy - R * 0.038f, R * 0.076f, R * 0.076f);

            // readout in the middle
            const auto drawShadowed = [&] (const String& t, Rectangle<float> r, Colour fill)
            {
                g.setColour (col (TC::bg0).withAlpha (0.85f));
                for (auto o : { Point<float> (-2.f, 0.f), Point<float> (2.f, 0.f), Point<float> (0.f, -2.f), Point<float> (0.f, 2.f) })
                    g.drawText (t, r.translated (o.x, o.y), Justification::centred);
                g.setColour (fill);
                g.drawText (t, r, Justification::centred);
            };
            Font lab (FontOptions (R * 0.062f));
            lab.setExtraKerningFactor (0.3f);
            g.setFont (lab);
            drawShadowed ("BUILD", Rectangle<float> (c.x - R * 0.5f, c.y - R * 0.46f, R, R * 0.12f), col (TC::muted));
            g.setFont (Font (FontOptions (R * 0.42f, Font::bold)));
            drawShadowed (String (roundToInt (pos * 100.f)) + "%",
                          Rectangle<float> (c.x - R * 0.6f, c.y - R * 0.34f, R * 1.2f, R * 0.6f), col (TC::text2));
            return;
        }

        const float ringR = R * 0.86f;
        const float thick = R * 0.085f;
        const PathStrokeType stroke (thick, PathStrokeType::curved, PathStrokeType::rounded);

        Path track;
        track.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, endAngle, true);
        g.setColour (col (TC::track));
        g.strokePath (track, stroke);

        if (pos > 0.001f)
        {
            Path val;
            val.addCentredArc (c.x, c.y, ringR, ringR, 0.f, startAngle, angle, true);
            g.setColour (accent.withAlpha (0.10f));
            g.strokePath (val, PathStrokeType (thick + R * 0.14f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent.withAlpha (0.18f));
            g.strokePath (val, PathStrokeType (thick + R * 0.07f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent);
            g.strokePath (val, stroke);
        }

        // metal cap
        const float capR = R * 0.62f;
        g.setColour (col (TC::bg0));
        g.fillEllipse (c.x - capR - 4.f, c.y - capR - 2.f, (capR + 4.f) * 2.f, (capR + 4.f) * 2.f);
        g.setGradientFill (ColourGradient (col (TC::metalA), c.x - capR * 0.4f, c.y - capR * 0.5f,
                                           col (TC::metalC), c.x + capR * 0.7f, c.y + capR * 0.8f, true));
        g.fillEllipse (c.x - capR, c.y - capR, capR * 2.f, capR * 2.f);
        g.setColour (col (TC::metalStroke));
        g.drawEllipse (c.x - capR, c.y - capR, capR * 2.f, capR * 2.f, 1.5f);

        // knurled edge
        g.setColour (col (TC::faceStroke));
        const int ticks = 48;
        for (int i = 0; i < ticks; ++i)
        {
            const float a = (float) i * MathConstants<float>::twoPi / (float) ticks;
            const float sa = std::sin (a), ca = -std::cos (a);
            g.drawLine (c.x + capR * 0.90f * sa, c.y + capR * 0.90f * ca,
                        c.x + capR * 0.97f * sa, c.y + capR * 0.97f * ca, 1.2f);
        }

        // face
        const float faceR = capR * 0.82f;
        g.setGradientFill (ColourGradient (col (TC::faceA), c.x, c.y - faceR,
                                           col (TC::faceB), c.x, c.y + faceR, false));
        g.fillEllipse (c.x - faceR, c.y - faceR, faceR * 2.f, faceR * 2.f);

        // pointer
        Path ptr;
        const float pw = faceR * 0.2f;
        const float ph = faceR * 0.4f;
        ptr.addRoundedRectangle (-pw * 0.5f, -faceR * 0.95f, pw, ph, pw * 0.5f);
        const auto tf = AffineTransform::rotation (angle).translated (c.x, c.y);
        g.setColour (accent.withAlpha (0.30f));
        g.strokePath (ptr, PathStrokeType (pw * 0.9f), tf);
        g.setColour (accent);
        g.fillPath (ptr, tf);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                               bool highlighted, bool down) override
    {
        using namespace juce;
        const auto r = b.getLocalBounds().toFloat().reduced (4.f);
        const Colour accent ((uint32) (int64) b.getProperties().getWithDefault ("accent", (int64) 0xff5ee1ff));
        const bool solid = (bool) b.getProperties().getWithDefault ("solid", false);
        const float lit = (float) (double) b.getProperties().getWithDefault ("lit", 0.0); // 0..1 activity glow
        const float corner = 12.f;

        if (solid)
        {
            if (lit > 0.01f || highlighted)
                for (int k = 3; k >= 1; --k)
                {
                    g.setColour (accent.withAlpha (0.07f + 0.05f * lit));
                    g.fillRoundedRectangle (r.expanded ((float) k * 2.5f), corner + (float) k * 2.5f);
                }
            g.setColour (down ? accent.withMultipliedBrightness (0.7f)
                              : accent.withMultipliedBrightness (0.8f + 0.2f * lit));
            g.fillRoundedRectangle (r, corner);
        }
        else
        {
            if (lit > 0.01f)
                for (int k = 3; k >= 1; --k)
                {
                    g.setColour (accent.withAlpha (0.06f * lit));
                    g.fillRoundedRectangle (r.expanded ((float) k * 2.5f), corner + (float) k * 2.5f);
                }
            g.setColour (col (TC::dropBg));
            g.fillRoundedRectangle (r, corner);
            g.setColour (accent.withAlpha (0.10f + 0.30f * lit + (highlighted ? 0.12f : 0.f) + (down ? 0.15f : 0.f)));
            g.fillRoundedRectangle (r, corner);
            g.setColour (accent);
            g.drawRoundedRectangle (r, corner, 1.5f);
        }
    }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (juce::Font (juce::FontOptions ((float) s.getTextBoxHeight() * 0.68f)));
        return l;
    }

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
    {
        juce::Font f (juce::FontOptions ((float) buttonHeight * 0.30f, juce::Font::bold));
        f.setExtraKerningFactor (0.12f);
        return f;
    }

    juce::Font getComboBoxFont (juce::ComboBox& box) override
    {
        return juce::Font (juce::FontOptions ((float) box.getHeight() * 0.42f));
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int,
                       juce::ComboBox& box) override
    {
        using namespace juce;
        const auto r = Rectangle<float> (0.f, 0.f, (float) w, (float) h).reduced (0.5f);
        g.setColour (box.findColour (ComboBox::backgroundColourId));
        g.fillRoundedRectangle (r, 10.f);
        g.setColour (box.findColour (ComboBox::outlineColourId));
        g.drawRoundedRectangle (r, 10.f, 1.f);

        Path chevron;
        const float u = (float) h / 34.f;
        const float cx = (float) w - 17.f * u, cy = (float) h * 0.5f;
        chevron.startNewSubPath (cx - 5.f * u, cy - 2.5f * u);
        chevron.lineTo (cx, cy + 2.5f * u);
        chevron.lineTo (cx + 5.f * u, cy - 2.5f * u);
        g.setColour (box.findColour (ComboBox::arrowColourId));
        g.strokePath (chevron, PathStrokeType (1.8f * u));
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        const int hh = box.getHeight();
        label.setBounds (hh * 3 / 10, 1, box.getWidth() - hh, hh - 2);
        label.setFont (getComboBoxFont (box));
    }

private:
    int themeIdx = 0;
};
