#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Themes.h"
#include <array>
#include <cmath>

// The round sparkle field. Atoms drift randomly when nothing is playing, and dance, swirl and
// burst when audio comes in. Physics is a port of the design prototype (units: a 310 px circle).
class PortalView : public juce::Component
{
public:
    PortalView()
    {
        setInterceptsMouseClicks (false, false);
        setOpaque (false);
        juce::Random r (7);
        for (int i = 0; i < N; ++i)
        {
            auto& p = parts[(size_t) i];
            p.r0 = 18.f + std::sqrt (r.nextFloat()) * 125.f;
            const float a0 = r.nextFloat() * juce::MathConstants<float>::twoPi;
            p.w = (0.15f + r.nextFloat() * 0.5f) * (r.nextFloat() < 0.8f ? 1.f : -1.f);
            p.size = 1.6f + r.nextFloat() * 3.2f;
            p.colIdx = r.nextInt (5);
            p.tw = 1.f + r.nextFloat() * 3.f;
            p.ph = r.nextFloat() * juce::MathConstants<float>::twoPi;
            p.kk = 0.4f + r.nextFloat() * 0.6f;
            auto& s = sim[(size_t) i];
            s.x = p.r0 * std::cos (a0);
            s.y = p.r0 * std::sin (a0);
            s.vx = s.vy = 0.f;
            s.wa = r.nextFloat() * juce::MathConstants<float>::twoPi;
        }
    }

    void setTheme (int idx) { theme = &kThemes[juce::jlimit (0, kNumThemes - 1, idx)]; repaint(); }
    // skin: the sparkles float over the painted scene inside the Build ring (no disc, no border)
    void setSkin (bool on) { skin = on; repaint(); }

    // build: 0..1, level: 0..1 loudness, hasMusic: input present, onset: a hit just happened,
    // burst: the drop just fired.
    void step (float dt, float build, float level, bool hasMusic, bool onset, bool burstNow)
    {
        dt = juce::jlimit (0.001f, 0.05f, dt);
        time += dt;
        act += ((hasMusic ? 1.f : 0.f) - act) * juce::jmin (1.f, dt * 3.f);
        tap *= std::exp (-6.f * dt);
        kick *= std::exp (-6.f * dt);
        if (onset) kick = 1.f;
        if (burstNow) burst = 1.f;
        if (burst > 0.f) burst = juce::jmax (0.f, burst - dt / 1.2f);

        b = build;
        lv = juce::jlimit (0.f, 1.f, 0.04f + act * level);
        const bool hit = onset || tap > 0.5f;

        const float springK = 0.8f + 4.2f * act + 3.f * b;
        const float swirlMul = (0.15f + 0.85f * act) * (0.6f + 2.2f * lv) + 3.f * b;
        const float wander = 60.f * (1.f - 0.75f * act);

        for (int i = 0; i < N; ++i)
        {
            auto& s = sim[(size_t) i];
            const auto& p = parts[(size_t) i];
            s.wa += (rng.nextFloat() - 0.5f) * dt * 5.f;
            const float r = std::max (0.001f, std::hypot (s.x, s.y));
            const float ux = s.x / r, uy = s.y / r, tx = -uy, ty = ux;
            const float rt = p.r0 * (1.f - 0.45f * b) * (1.f + 1.4f * burst);
            const float fr = (rt - r) * springK + lv * 22.f * std::sin (time * p.tw * 2.2f + p.ph);
            const float vt = s.vx * tx + s.vy * ty;
            const float ft = (p.w * swirlMul * r - vt) * 2.2f;
            s.vx += (ux * fr + tx * ft + std::cos (s.wa) * wander) * dt;
            s.vy += (uy * fr + ty * ft + std::sin (s.wa) * wander) * dt;
            if (hit)
            {
                const float k = 60.f + 160.f * lv;
                s.vx += ux * k * p.kk;
                s.vy += uy * k * p.kk;
            }
            if (mouseIn)
            {
                const float dx = s.x - mx, dy = s.y - my;
                const float d = std::max (0.001f, std::hypot (dx, dy));
                if (d < 55.f)
                {
                    const float f = (1.f - d / 55.f) * 300.f * dt;
                    s.vx += dx / d * f;
                    s.vy += dy / d * f;
                }
            }
        }
        tap = 0.f; // a poke is a single impulse

        for (int i = 0; i < N; ++i)
            for (int j = i + 1; j < N; ++j)
            {
                const float dx = sim[(size_t) j].x - sim[(size_t) i].x;
                const float dy = sim[(size_t) j].y - sim[(size_t) i].y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < 484.f && d2 > 0.01f)
                {
                    const float d = std::sqrt (d2);
                    const float f = (22.f - d) * 14.f * dt / d;
                    sim[(size_t) i].vx -= dx * f; sim[(size_t) i].vy -= dy * f;
                    sim[(size_t) j].vx += dx * f; sim[(size_t) j].vy += dy * f;
                }
            }

        const float damp = std::exp (-1.6f * dt);
        for (auto& s : sim)
        {
            s.vx *= damp; s.vy *= damp;
            s.x += s.vx * dt; s.y += s.vy * dt;
            const float r = std::hypot (s.x, s.y);
            if (r > 146.f)
            {
                s.x *= 146.f / r; s.y *= 146.f / r;
                s.vx *= -0.3f; s.vy *= -0.3f;
                s.wa += juce::MathConstants<float>::pi;
            }
        }
        repaint();
    }

    void poke() { tap = 1.f; }

    // position in this component's own pixel coordinates
    void setMouse (juce::Point<float> p)
    {
        const float k = (float) getWidth() / 310.f;
        mx = p.x / k - 155.f;
        my = p.y / k - 155.f;
        mouseIn = true;
    }
    void clearMouse() { mouseIn = false; }

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        const auto& T = *theme;
        const auto C = [&T] (TC::ThemeColour c) { return Colour (T.c[c]); };

        const auto area = getLocalBounds().toFloat().reduced (1.f);
        const float k = area.getWidth() / 310.f;
        const auto ctr = area.getCentre();

        Path clip;
        clip.addEllipse (area);
        g.saveState();
        g.reduceClipRegion (clip);

        if (! skin)
        {
            g.setGradientFill (ColourGradient (C (TC::portalA), ctr.x, ctr.y - area.getHeight() * 0.05f,
                                               C (TC::portalB), ctr.x + area.getWidth() * 0.5f, ctr.y, true));
            g.fillEllipse (area);
        }

        // inner glow that follows loudness
        const Colour a1 = skin ? Colour (0xffffc860) : C (TC::a1);
        const float glowA = (skin ? 0.5f : 1.f) * (0.05f + 0.20f * lv + 0.35f * burst);
        for (int i = 0; i < 6; ++i)
        {
            const float inset = area.getWidth() * 0.035f * (float) i;
            g.setColour (a1.withAlpha (glowA * (1.f - (float) i / 6.f) * 0.5f));
            g.drawEllipse (area.reduced (inset), area.getWidth() * 0.035f);
        }

        // vortex: glowing spiral arms that turn faster as the build rises
        {
            const float spin = time * (0.35f + 2.5f * b) ;
            for (int arm = 0; arm < 5; ++arm)
            {
                Path sp;
                for (int j = 0; j <= 40; ++j)
                {
                    const float r = (8.f + (float) j * 3.5f) * k;           // k: pixels per design unit
                    const float a = spin + (float) arm * MathConstants<float>::twoPi / 5.f + (float) j * 0.11f;
                    const float px = ctr.x + r * std::cos (a), py = ctr.y + r * std::sin (a);
                    if (j == 0) sp.startNewSubPath (px, py); else sp.lineTo (px, py);
                }
                if (skin) continue; // the art has its own light path
                g.setColour (a1.withAlpha (0.07f + 0.10f * lv + 0.1f * b));
                g.strokePath (sp, PathStrokeType (9.f * k, PathStrokeType::curved, PathStrokeType::rounded));
                g.setColour (a1.brighter (0.5f).withAlpha (0.22f + 0.3f * lv + 0.2f * b));
                g.strokePath (sp, PathStrokeType (1.4f * k, PathStrokeType::curved, PathStrokeType::rounded));
            }
        }

        // connecting lines
        int lines = 0;
        for (int i = 0; i < N && lines < 80; ++i)
            for (int j = i + 1; j < N && lines < 80; ++j)
            {
                const float dx = sim[(size_t) j].x - sim[(size_t) i].x;
                const float dy = sim[(size_t) j].y - sim[(size_t) i].y;
                const float d = std::hypot (dx, dy);
                if (d < 36.f)
                {
                    ++lines;
                    g.setColour (a1.withAlpha ((1.f - d / 36.f) * (0.2f + 0.55f * lv)));
                    g.drawLine (ctr.x + sim[(size_t) i].x * k, ctr.y + sim[(size_t) i].y * k,
                                ctr.x + sim[(size_t) j].x * k, ctr.y + sim[(size_t) j].y * k, 1.f);
                }
            }

        // atoms
        const Colour cols[5] = { skin ? Colour (0xffffd27a) : C (TC::a1), skin ? Colour (0xfffff3d6) : C (TC::a2),
                                 skin ? Colour (0xff8fe0ff) : C (TC::text2), skin ? Colour (0xffffffff) : C (TC::spark4),
                                 skin ? Colour (0xffffc860) : C (TC::a1) };
        for (int i = 0; i < N; ++i)
        {
            const auto& p = parts[(size_t) i];
            const float size = p.size * (1.f + 0.5f * b) * (1.f + 0.8f * lv * p.kk) * k;
            const float tw = 0.3f + 0.5f * (0.5f + 0.5f * std::sin (time * p.tw + p.ph)) + 0.4f * lv;
            const float op = jmin (1.f, tw * (1.f - 0.4f * burst));
            const float x = ctr.x + sim[(size_t) i].x * k;
            const float y = ctr.y + sim[(size_t) i].y * k;
            const Colour c = cols[p.colIdx];
            const float gl = size * (1.6f + 1.6f * lv);
            g.setColour (c.withAlpha (op * 0.10f));
            g.fillEllipse (x - gl, y - gl, gl * 2.f, gl * 2.f);
            g.setColour (c.withAlpha (op * 0.22f));
            g.fillEllipse (x - gl * 0.6f, y - gl * 0.6f, gl * 1.2f, gl * 1.2f);
            g.setColour (c.withAlpha (op));
            g.fillEllipse (x - size * 0.5f, y - size * 0.5f, size, size);
        }
        g.restoreState();

        if (! skin)
        {
            g.setColour (C (TC::portalBorder));
            g.drawEllipse (area, 2.f);
        }
    }

private:
    static constexpr int N = 64;
    struct Part { float r0, w, size, tw, ph, kk; int colIdx; };
    struct Sim { float x, y, vx, vy, wa; };
    std::array<Part, N> parts;
    std::array<Sim, N> sim;
    juce::Random rng;
    const ThemeDef* theme = &kThemes[0];
    float time = 0.f, act = 0.f, tap = 0.f, kick = 0.f, burst = 0.f, b = 0.f, lv = 0.04f;
    float mx = 0.f, my = 0.f;
    bool mouseIn = false;
    bool skin = false;
};
