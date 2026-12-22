#pragma once
#include "UiCommon.h"
#include "ChannelStrip.h"

// The pop-up panels for the Dry/Wet channel strips, plus the small icon buttons that open them.

//==============================================================================
// Small clickable icon: draws an EQ curve or a compressor knee. Lit when the module is on,
// outlined when its panel is open.
class ModuleIcon : public juce::Button, private juce::Timer
{
public:
    enum class Kind { eq, comp };
    // icon: the old square icon; text: "EQ" / "COMP" with an on-state outline (mixer strips);
    // wide: lamp + curve + name + open arrow (master). On 'wide', clicking the lamp switches it.
    enum class Look { icon, text, wide };
    ModuleIcon (Kind k, Look l = Look::icon) : juce::Button (k == Kind::eq ? "EQ" : "COMP"), kind (k), look (l) {}

    void mouseDown (const juce::MouseEvent& e) override { lampHit = inLamp (e); juce::Button::mouseDown (e); }

    // Single click opens/closes the panel; double-click ONLY switches the module on/off.
    // A click waits out the double-click window first, so a double-click never opens a panel.
    std::function<void()> onSingleClick, onDoubleClick;
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        stopTimer();                 // cancel the pending single click
        swallowNextClick = true;     // the double-click's second mouse-up is not a click
        if (inLamp (e)) return;   // the lamp: its first click already switched it
        if (onDoubleClick) onDoubleClick();
    }

    void setState (bool moduleOn, bool panelOpen)
    {
        if (moduleOn != on || panelOpen != open) { on = moduleOn; open = panelOpen; repaint(); }
    }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        if (look != Look::icon) { paintModern (g, over); return; }
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (on ? GlowLookAndFeel::amber.withAlpha (over ? 0.12f : 0.06f) : GlowLookAndFeel::well.brighter (over ? 0.12f : 0.0f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (open ? GlowLookAndFeel::text : (on ? GlowLookAndFeel::amber : GlowLookAndFeel::edge.brighter (0.25f)));
        g.drawRoundedRectangle (r, 4.0f, open ? 1.6f : 1.0f);

        auto icon = r.reduced (5.0f, 4.0f).withTrimmedBottom (9.0f);
        const auto c = on ? GlowLookAndFeel::amber : GlowLookAndFeel::text.withAlpha (0.8f);
        g.setColour (c);
        juce::Path p;
        if (kind == Kind::eq)
        {
            // little bell curve
            for (int i = 0; i <= 20; ++i)
            {
                const float t = (float) i / 20.0f;
                const float y = std::exp (-std::pow ((t - 0.55f) * 4.5f, 2.0f));
                const juce::Point<float> pt (icon.getX() + t * icon.getWidth(), icon.getBottom() - (0.25f + 0.7f * y) * icon.getHeight());
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
        }
        else
        {
            // compressor transfer curve: 1:1 up to the knee, then flattening
            p.startNewSubPath (icon.getX(), icon.getBottom());
            p.lineTo (icon.getX() + icon.getWidth() * 0.5f, icon.getBottom() - icon.getHeight() * 0.6f);
            p.quadraticTo (icon.getX() + icon.getWidth() * 0.62f, icon.getBottom() - icon.getHeight() * 0.72f,
                           icon.getRight(), icon.getBottom() - icon.getHeight() * 0.85f);
        }
        g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setFont (juce::FontOptions (9.5f).withKerningFactor (0.12f));
        g.drawText (getName(), r.removeFromBottom (12.0f), juce::Justification::centred);
    }

private:
    // a tall 'wide' button is laid out as a tile: lamp top-left, open arrow top-right,
    // a bigger curve in the middle and the name underneath
    bool isTile() const { return look == Look::wide && getHeight() >= 56; }
    bool inLamp (const juce::MouseEvent& e) const
    {
        return look == Look::wide && e.x < 30 && (! isTile() || e.y < 30);
    }

    void drawOpenArrow (juce::Graphics& g, juce::Rectangle<float> ob, bool over)
    {
        g.setColour (GlowLookAndFeel::text.withAlpha (over ? 0.95f : 0.7f));
        juce::Path box;
        box.startNewSubPath (ob.getX() + 6.0f, ob.getY());
        box.lineTo (ob.getX(), ob.getY()); box.lineTo (ob.getX(), ob.getBottom()); box.lineTo (ob.getRight(), ob.getBottom()); box.lineTo (ob.getRight(), ob.getY() + 8.0f);
        box.startNewSubPath (ob.getX() + 6.0f, ob.getY() + 8.0f); box.lineTo (ob.getRight(), ob.getY());
        box.startNewSubPath (ob.getRight() - 5.0f, ob.getY()); box.lineTo (ob.getRight(), ob.getY()); box.lineTo (ob.getRight(), ob.getY() + 5.0f);
        g.strokePath (box, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Path curveIn (juce::Rectangle<float> icon) const
    {
        juce::Path p;
        if (kind == Kind::eq)
            for (int i = 0; i <= 24; ++i)
            {
                const float t = (float) i / 24.0f;
                const float y = std::exp (-std::pow ((t - 0.6f) * 4.0f, 2.0f)) - 0.35f * std::exp (-std::pow ((t - 0.2f) * 6.0f, 2.0f));
                const juce::Point<float> pt (icon.getX() + t * icon.getWidth(), icon.getCentreY() - y * icon.getHeight() * 0.55f);
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
        else
        {
            p.startNewSubPath (icon.getX(), icon.getBottom());
            p.lineTo (icon.getX() + icon.getWidth() * 0.55f, icon.getY() + icon.getHeight() * 0.35f);
            p.quadraticTo (icon.getX() + icon.getWidth() * 0.7f, icon.getY() + icon.getHeight() * 0.2f, icon.getRight(), icon.getY());
        }
        return p;
    }

    void paintModern (juce::Graphics& g, bool over)
    {
        using L = GlowLookAndFeel;
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (on ? L::amber.withAlpha (over ? 0.12f : 0.06f) : L::well.brighter (over ? 0.12f : 0.0f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (open ? L::text : (on ? L::amber.withAlpha (0.9f) : L::edge.brighter (over ? 0.35f : 0.18f)));
        g.drawRoundedRectangle (r, 4.0f, open ? 1.5f : 1.0f);
        const auto txt = on ? L::amber : L::text.withAlpha (0.85f);
        if (look == Look::text)
        {
            g.setColour (txt);
            g.setFont (juce::FontOptions (juce::jmin (11.5f, r.getHeight() * 0.5f)).withKerningFactor (0.12f));
            g.drawText (getName(), r, juce::Justification::centred);
            return;
        }
        if (isTile())
        {
            L::drawLamp (g, { r.getX() + 14.0f, r.getY() + 14.0f }, 4.0f, on);
            drawOpenArrow (g, { r.getRight() - 24.0f, r.getY() + 8.0f, 13.0f, 13.0f }, over);
            const auto icon = juce::Rectangle<float> (r.getCentreX() - 22.0f, r.getY() + 24.0f, 44.0f, 20.0f);
            g.setColour (txt);
            g.strokePath (curveIn (icon), juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setFont (juce::FontOptions (12.0f).withKerningFactor (0.18f));
            g.drawText (getName(), r.withTrimmedTop (r.getHeight() - 24.0f).withTrimmedBottom (6.0f), juce::Justification::centred);
            return;
        }
        // wide: lamp | little curve | name | open-arrow
        L::drawLamp (g, { r.getX() + 16.0f, r.getCentreY() }, 4.0f, on);
        const bool roomy = r.getWidth() >= 140.0f;   // narrow buttons skip the little curve
        auto icon = juce::Rectangle<float> (r.getX() + 34.0f, r.getCentreY() - 7.0f, roomy ? 30.0f : 0.0f, 14.0f);
        juce::Path p;
        if (! roomy) {}
        else if (kind == Kind::eq)
            for (int i = 0; i <= 20; ++i)
            {
                const float t = (float) i / 20.0f;
                const float y = std::exp (-std::pow ((t - 0.6f) * 4.0f, 2.0f)) - 0.35f * std::exp (-std::pow ((t - 0.2f) * 6.0f, 2.0f));
                const juce::Point<float> pt (icon.getX() + t * icon.getWidth(), icon.getCentreY() - y * icon.getHeight() * 0.55f);
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
        else
        {
            p.startNewSubPath (icon.getX(), icon.getBottom());
            p.lineTo (icon.getX() + icon.getWidth() * 0.55f, icon.getY() + icon.getHeight() * 0.35f);
            p.quadraticTo (icon.getX() + icon.getWidth() * 0.7f, icon.getY() + icon.getHeight() * 0.2f, icon.getRight(), icon.getY());
        }
        g.setColour (txt);
        g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setFont (juce::FontOptions (12.0f).withKerningFactor (0.12f));
        g.drawText (getName(), juce::Rectangle<float> (icon.getRight() + (roomy ? 12.0f : 0.0f), r.getY(), 70.0f, r.getHeight()), juce::Justification::centredLeft);
        // open arrow: a small box with an arrow out of its corner
        auto ob = juce::Rectangle<float> (r.getRight() - 28.0f, r.getCentreY() - 7.0f, 14.0f, 14.0f);
        g.setColour (L::text.withAlpha (over ? 0.95f : 0.7f));
        juce::Path box;
        box.startNewSubPath (ob.getX() + 6.0f, ob.getY());
        box.lineTo (ob.getX(), ob.getY()); box.lineTo (ob.getX(), ob.getBottom()); box.lineTo (ob.getRight(), ob.getBottom()); box.lineTo (ob.getRight(), ob.getY() + 8.0f);
        box.startNewSubPath (ob.getX() + 6.0f, ob.getY() + 8.0f); box.lineTo (ob.getRight(), ob.getY());
        box.startNewSubPath (ob.getRight() - 5.0f, ob.getY()); box.lineTo (ob.getRight(), ob.getY()); box.lineTo (ob.getRight(), ob.getY() + 5.0f);
        g.strokePath (box, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    using juce::Button::clicked;
    void clicked() override
    {
        if (swallowNextClick) { swallowNextClick = false; return; }
        if (lampHit) { lampHit = false; if (onDoubleClick) onDoubleClick(); return; }   // wide: the lamp switches it
        startTimer (juce::MouseEvent::getDoubleClickTimeout() + 20);
    }
    void timerCallback() override
    {
        stopTimer();
        if (onSingleClick) onSingleClick();
    }

    Kind kind;
    Look look;
    bool on = false, open = false, swallowNextClick = false, lampHit = false;
};

//==============================================================================
// Small "swap" button between a strip's EQ and COMP icons: flips the order of the two
// in that path. Toggle state = Comp first; drawn as two opposing arrows either way.
class SwapButton : public juce::Button
{
public:
    SwapButton() : juce::Button ("Swap order") { setClickingTogglesState (true); }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        auto r = getLocalBounds().toFloat();
        const float cx = r.getCentreX(), cy = r.getCentreY(), h = juce::jmin (r.getHeight() * 0.42f, 6.0f);
        g.setColour (over ? GlowLookAndFeel::text : GlowLookAndFeel::textDim);
        juce::Path p;
        // down arrow on the left, up arrow on the right
        p.startNewSubPath (cx - 4.0f, cy - h); p.lineTo (cx - 4.0f, cy + h);
        p.startNewSubPath (cx - 6.5f, cy + h - 2.5f); p.lineTo (cx - 4.0f, cy + h); p.lineTo (cx - 1.5f, cy + h - 2.5f);
        p.startNewSubPath (cx + 4.0f, cy + h); p.lineTo (cx + 4.0f, cy - h);
        p.startNewSubPath (cx + 1.5f, cy - h + 2.5f); p.lineTo (cx + 4.0f, cy - h); p.lineTo (cx + 6.5f, cy - h + 2.5f);
        g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
};

//==============================================================================
// Base panel: dark card with a title, an ON switch for the module and a close button.
class ModulePanel : public juce::Component
{
public:
    ModulePanel (juce::AudioProcessorValueTreeState& state, const juce::String& title, const juce::String& onParamId)
    {
        titleText = title;
        power.setup (*this, state, onParamId, "ON");
        close.setButtonText ("CLOSE");
        close.onClick = [this] { if (onClose) onClose(); };
        power.button.setTooltip ("Switch this module on or off (you can also double-click its icon)");
        close.setTooltip ("Close this panel");
        addAndMakeVisible (close);
    }

    std::function<void()> onClose;

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (r.translated (0.0f, 2.0f), 10.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1a1815), 0.0f, r.getY(), juce::Colour (0xff121110), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (juce::Colour (0xff2e2a25));
        g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
        GlowLookAndFeel::drawLamp (g, { 22.0f, 18.0f }, 4.5f, true);
        g.setColour (GlowLookAndFeel::text.withAlpha (0.9f));
        g.setFont (juce::FontOptions (13.0f).withKerningFactor (0.3f));
        g.drawText (titleText, getLocalBounds().removeFromTop (36).withTrimmedLeft (36), juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto top = getLocalBounds().removeFromTop (36).reduced (12, 8);
        close.setBounds (top.removeFromRight (64));
        top.removeFromRight (8);
        power.button.setBounds (top.removeFromRight (44));
        if (headerExtra != nullptr) { top.removeFromRight (8); headerExtra->setBounds (top.removeFromRight (headerExtraW).expanded (0, 2)); }
        layoutContent (getLocalBounds().withTrimmedTop (36).reduced (12, 6));
    }

    virtual void refresh() {}   // called by the editor's timer
    virtual void setSoloHandler (std::function<void (int)>) {}   // EQ panels: Shift-solo a band

protected:
    virtual void layoutContent (juce::Rectangle<int>) = 0;
    juce::Component* headerExtra = nullptr;   // the circuit voice buttons
    int headerExtraW = 56;

private:
    juce::String titleText;
    ToggleParam power;
    juce::TextButton close;
};

//==============================================================================
// EQ response display: draws the combined curve, and the band points can be dragged
// (left/right = frequency, up/down = gain), scrolled (Q) and double-clicked (gain to 0 dB).
// While a band is soloed (Shift) the region the solo filter passes is shaded, the soloed band's
// own curve is drawn in colour and everything else is greyed out; dragging keeps working.
class EqCurve : public juce::Component, public juce::SettableTooltipClient
{
public:
    // bands: which of the 4 band slots exist (the pre-saturation EQ uses 1, 2 and 4)
    EqCurve (juce::AudioProcessorValueTreeState& s, const juce::String& prefix, std::vector<int> bandList = { 0, 1, 2, 3, 4, 5, 6, 7 })
        : state (s), p (prefix), bands (std::move (bandList))
    {
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            const juce::String n (b + 1);
            freqParam[b] = state.getParameter (p + "EqFreq" + n);
            gainParam[b] = state.getParameter (p + "EqGain" + n);
            qParam[b] = state.getParameter (p + "EqQ" + n);
            bandOnParam[b] = state.getParameter (p + "EqBand" + n + "On");
            rangeParam[b] = state.getParameter (p + "EqDynRange" + n);
        }
        onParam = state.getParameter (p + "EqOn");
        setRepaintsOnMouseActivity (false);
    }

    // Optional extras for the pre-saturation EQ on the main panel:
    // point names ("M", "H"), a fixed high shelf on band 4, and the HPF drawn in with its own
    // point (drag left/right = frequency, double-click = Off), Keep lows and the Link mirror.
    std::vector<juce::String> names;
    bool fixedHighShelf = false;
    bool axisOutside = false;   // the main panel draws the frequency/dB labels around the curve itself
    void attachHpf (juce::RangedAudioParameter* hz, std::atomic<float>* slope24, std::atomic<float>* keep, std::atomic<float>* link)
    {
        hpfParam = hz; slopeP = slope24; keepP = keep; linkP = link;
    }

    static constexpr int kHp = EqSettings::kBands;   // the HPF point

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int h = hitBand (e.position);
        if (h != hover) { hover = h; repaint(); }
        setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseExit (const juce::MouseEvent&) override { if (hover >= 0) { hover = -1; repaint(); } }

    // Drag a point: frequency + gain.  Option/Alt: frequency only.  Cmd: Q (up = narrower).
    // Shift (held): solo the band, i.e. hear only what that band is working on.
    // Dragging is relative, so pressing/releasing a modifier mid-drag never makes the point jump.
    std::function<void (int)> onSelect;          // a band was clicked (or added)
    std::function<float (int)> dynNow;           // live dynamic gain of a band, dB
    std::function<float (int)> specNow;          // live spectral cut at each of the suppressor's nodes, dB
    int selected = -1;                           // drawn with a ring
    bool clean = false;                          // the EQ drawer: big graph, a colour per band (the pre-sat EQ keeps its look)

    static juce::Colour bandColour (int b)
    {
        static const juce::Colour c[] { juce::Colour (0xfff3a23c), juce::Colour (0xffe8705a), juce::Colour (0xff6fc3b0), juce::Colour (0xffd9c25a),
                                        juce::Colour (0xffb48be0), juce::Colour (0xff7fb2e5), juce::Colour (0xff9ac46a), juce::Colour (0xffe58bb0) };
        return c[(size_t) juce::jlimit (0, 7, b)];
    }
    static bool working (const EqSettings& e, int b) { return exists (e, b) && (b >= 4 || std::abs (e.gain[b]) > 0.05f || std::abs (e.dynRange[b]) > 0.05f); }
    juce::Point<float> pointOf (int b, bool withRange = false) const   // withRange: as far as its dynamics can take it
    {
        const auto e = read();
        const auto r = getLocalBounds().toFloat();
        return { r.getX() + r.getWidth() * std::log (e.freq[b] / 20.0f) / std::log (1000.0f),
                 r.getCentreY() - r.getHeight() * 0.45f * juce::jlimit (-1.0f, 1.0f, (e.gain[b] + (withRange ? e.dynRange[b] : 0.0f)) / 20.0f) };
    }

    void setAnalyser (SpectrumTap* before, SpectrumTap* after, SpectrumTap* sidechain, double sr)
    {
        pre = before; post = after; side = sidechain; sampleRate = sr;
        for (auto* f : { &preFft, &postFft, &scFft }) f->clear();
        repaint();
    }

    // bands 5-8 only exist once they've been added
    static bool exists (const EqSettings& e, int b)
    {
        return b < 4 || e.bandOn[b] || std::abs (e.gain[b]) > 0.05f || std::abs (e.dynRange[b]) > 0.05f;
    }

    // Double-click an empty spot: a new band there (the next free one of 5-8)
    void addBand (juce::Point<float> pos)
    {
        for (int b : { 1, 2, 4, 5, 6, 7, 0, 3 })   // plain bells first; the two that can be shelves last
        {
            if (! clean || working (read(), b)) continue;
            const auto r = getLocalBounds().toFloat();
            const float f = 20.0f * std::pow (1000.0f, (pos.x - r.getX()) / r.getWidth());
            const float g = juce::jlimit (-18.0f, 18.0f, (r.getCentreY() - pos.y) / (r.getHeight() * 0.45f) * 20.0f);
            gesture (freqParam[b], f); gesture (gainParam[b], g); gesture (qParam[b], 1.0f); gesture (bandOnParam[b], 1.0f);
            if (b == 0 || b == 3) gesture (state.getParameter (p + (b == 0 ? "EqLowShelf" : "EqHighShelf")), 0.0f);
            if (onParam != nullptr) gesture (onParam, 1.0f);
            if (onSelect) onSelect (b);
            return;
        }
    }
    void removeBand (int b)
    {
        gesture (gainParam[b], 0.0f);
        if (rangeParam[b] != nullptr) gesture (rangeParam[b], 0.0f);
        if (b >= 4) { gesture (bandOnParam[b], 0.0f); }
        if (onSelect) onSelect (-1);
    }
    static void gesture (juce::RangedAudioParameter* prm, float v)
    {
        prm->beginChangeGesture(); setParam (prm, v); prm->endChangeGesture();
    }

    std::function<void (int)> onSolo;   // band slot 0..3, or -1 to stop soloing

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragBand = hitBand (e.position);
        if (dragBand < 0) { if (clean && onSelect) onSelect (-1); return; }
        if (e.mods.isPopupMenu())   // right-click: 5-8 go away, 1-4 go flat
        {
            if (dragBand != kHp) removeBand (dragBand);
            dragBand = -1;
            return;
        }
        if (dragBand != kHp && onSelect) onSelect (dragBand);
        if (dragBand == kHp)
        {
            hpfParam->beginChangeGesture();
            anchorPos = e.position;
            anchorF = juce::jmax (20.0f, valueOf (hpfParam));
            return;
        }
        if (onParam != nullptr && onParam->getValue() < 0.5f)   // dragging a point switches the EQ in
            onParam->setValueNotifyingHost (1.0f);
        if (freqParam[dragBand] == nullptr || gainParam[dragBand] == nullptr) { dragBand = -1; return; }
        freqParam[dragBand]->beginChangeGesture();
        gainParam[dragBand]->beginChangeGesture();
        if (qParam[dragBand] != nullptr) qParam[dragBand]->beginChangeGesture();
        anchor (e);
        updateSolo (e.mods.isShiftDown());
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragBand < 0) return;
        if (dragBand == kHp)
        {
            const float dx = e.position.x - anchorPos.x;
            setParam (hpfParam, juce::jlimit (20.0f, 1000.0f, anchorF * std::pow (1000.0f, dx / (float) getWidth())));
            return;
        }
        updateSolo (e.mods.isShiftDown());
        const int mode = e.mods.isCommandDown() ? 2 : (e.mods.isAltDown() ? 1 : 0);   // 2 = Q, 1 = freq only
        if (mode != anchorMode) anchor (e);
        const auto r = getLocalBounds().toFloat();
        const float dx = e.position.x - anchorPos.x, dy = e.position.y - anchorPos.y;
        if (mode == 2)
        {
            if (qParam[dragBand] != nullptr)
                setParam (qParam[dragBand], juce::jlimit (0.1f, 10.0f, anchorQ * std::pow (2.0f, -dy / 40.0f)));
            return;
        }
        setParam (freqParam[dragBand], juce::jlimit (20.0f, 20000.0f, anchorF * std::pow (1000.0f, dx / r.getWidth())));
        if (mode == 0)
            setParam (gainParam[dragBand], juce::jlimit (-18.0f, 18.0f, anchorG - dy / (r.getHeight() * 0.5f * 0.9f) * 20.0f));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        updateSolo (false);
        if (dragBand < 0) return;
        if (dragBand == kHp) { hpfParam->endChangeGesture(); dragBand = -1; return; }
        freqParam[dragBand]->endChangeGesture();
        gainParam[dragBand]->endChangeGesture();
        if (qParam[dragBand] != nullptr) qParam[dragBand]->endChangeGesture();
        dragBand = -1;
    }

    void modifierKeysChanged (const juce::ModifierKeys& m) override
    {
        if (dragBand >= 0 && dragBand != kHp) updateSolo (m.isShiftDown());   // Shift pressed/released without moving
    }

    // Double-click a point: bypass / re-engage that band.  Option-double-click: reset its gain.
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int b = hitBand (e.position);
        if (clean && b >= 0 && b < 4 && ! working (read(), b))   // a resting hint dot counts as empty space
        {
            mouseUp (e);
            addBand (e.position);
            return;
        }
        if (b < 0) { addBand (e.position); return; }
        if (b == kHp)   // HPF point: double-click = Off
        {
            hpfParam->beginChangeGesture();
            hpfParam->setValueNotifyingHost (0.0f);
            hpfParam->endChangeGesture();
            return;
        }
        if (e.mods.isAltDown() || bandOnParam[b] == nullptr)
        {
            gainParam[b]->beginChangeGesture();
            setParam (gainParam[b], 0.0f);
            gainParam[b]->endChangeGesture();
            return;
        }
        bandOnParam[b]->beginChangeGesture();
        bandOnParam[b]->setValueNotifyingHost (bandOnParam[b]->getValue() > 0.5f ? 0.0f : 1.0f);
        bandOnParam[b]->endChangeGesture();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int b = dragBand >= 0 ? dragBand : hitBand (e.position);
        if (b < 0 || b == kHp || qParam[b] == nullptr) return;   // no Q on this band
        const float q = qParam[b]->convertFrom0to1 (qParam[b]->getValue());
        qParam[b]->beginChangeGesture();
        setParam (qParam[b], juce::jlimit (0.1f, 10.0f, q * std::pow (2.0f, w.deltaY * 2.0f)));
        qParam[b]->endChangeGesture();
    }

    EqSettings read() const
    {
        EqSettings e;
        auto v = [this] (const juce::String& id, float def = 0.0f)
        { auto* a = state.getRawParameterValue (p + id); return a != nullptr ? a->load() : def; };
        e.on = v ("EqOn") > 0.5f;
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            const juce::String n (b + 1);
            e.dynRange[b] = v ("EqDynRange" + n);
            e.dynSpectral[b] = v ("EqDynSpectral" + n) > 0.5f;
            if (e.dynSpectral[b]) e.dynRange[b] = -std::abs (e.dynRange[b]);   // spectral bands only ever cut
            e.freq[b] = v ("EqFreq" + n, e.freq[b]); e.gain[b] = v ("EqGain" + n); e.q[b] = v ("EqQ" + n, 0.7f);
        }
        e.voice = (int) std::lround (v ("EqVoice"));
        e.lowShelf = v ("EqLowShelf") > 0.5f;
        e.highShelf = v ("EqHighShelf") > 0.5f;
        for (int b = 0; b < EqSettings::kBands; ++b) e.bandOn[b] = v ("EqBand" + juce::String (b + 1) + "On", b < 4 ? 1.0f : 0.0f) > 0.5f;
        if (fixedHighShelf) { e.lowShelf = false; e.highShelf = true; }
        for (int b = 0; b < EqSettings::kBands; ++b)   // slots this curve doesn't use are out of the picture
            if (std::find (bands.begin(), bands.end(), b) == bands.end()) e.bandOn[b] = false;
        return e;
    }

    float hpfHz() const { return hpfParam != nullptr ? valueOf (hpfParam) : 0.0f; }
    bool hpfOn() const { return hpfParam != nullptr && hpfHz() >= 19.5f; }
    // the HPF's response in dB (the settled filter, as the DSP runs it)
    double hpfDb (double f) const
    {
        if (! hpfOn()) return 0.0;
        // slope: 0 = 6, 1 = 12, 2 = 24, 3 = 36 dB/oct (two stages in series)
        using K = Coherent::Kind;
        const int sl = slopeP != nullptr ? juce::jlimit (0, 3, (int) std::lround (slopeP->load())) : 2;
        auto db = [&] (K k) { return Coherent::Stage::responseDb (k, hpfHz(), 0.0, 0.70710678, f, 48000.0); };
        switch (sl)
        {
            case 0:  return db (K::highPass6);
            case 1:  return db (K::highPass12);
            case 3:  return db (K::highPass36a) + db (K::highPass36b);
            default: return db (K::highPass);
        }
    }

    void refresh()
    {
        const auto e = read();
        bool same = e.on == shown.on && e.voice == shown.voice && e.lowShelf == shown.lowShelf && e.highShelf == shown.highShelf;
        for (int b = 0; b < EqSettings::kBands && same; ++b)
            same = e.bandOn[b] == shown.bandOn[b] && std::abs (e.freq[b] - shown.freq[b]) < 1.0e-3f && std::abs (e.gain[b] - shown.gain[b]) < 1.0e-4f
                   && std::abs (e.q[b] - shown.q[b]) < 1.0e-4f && std::abs (e.dynRange[b] - shown.dynRange[b]) < 1.0e-3f && e.dynSpectral[b] == shown.dynSpectral[b];
        if (hpfParam != nullptr)
        {
            const float h = hpfHz(), sl = slopeP != nullptr ? slopeP->load() : 1.0f,
                        kp = keepP != nullptr ? keepP->load() : 0.0f, lk = linkP != nullptr ? linkP->load() : 0.0f;
            if (std::abs (h - shownHpf) > 1.0e-3f || std::abs (sl - shownSlope) > 0.1f || std::abs (kp - shownKeep) > 0.1f || std::abs (lk - shownLink) > 0.1f)
            { shownHpf = h; shownSlope = sl; shownKeep = kp; shownLink = lk; same = false; }
        }
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            const float d = dynNow && e.on ? dynNow (b) : 0.0f;
            if (std::abs (d - shownDyn[b]) > 0.02f) { shownDyn[b] = d; same = false; }
        }
        for (int k = 0; k < SpectralSuppressor::kNodes; ++k)
        {
            const float d = specNow && e.on ? specNow (k) : 0.0f;
            if (std::abs (d - shownSpec[k]) > 0.05f || (d >= 0.0f && shownSpec[k] < 0.0f)) { shownSpec[k] = d; same = false; }
        }
        if (pre != nullptr)
        {
            if (preFft.pull (*pre, sampleRate)) same = false;
            if (postFft.pull (*post, sampleRate)) same = false;
            if (scFft.pull (*side, sampleRate)) same = false;
        }
        if (! same) { shown = e; repaint(); }
    }

    void paint (juce::Graphics& g) override
    {
        if (clean) { paintClean (g); return; }
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (r, 6.0f);

        auto xOf = [&r] (double f) { return r.getX() + r.getWidth() * (float) (std::log (f / 20.0) / std::log (1000.0)); };
        auto yOf = [&r] (float db) { return r.getCentreY() - r.getHeight() * 0.5f * juce::jlimit (-1.0f, 1.0f, db / 20.0f) * 0.9f; };

        // grid
        g.setFont (juce::FontOptions (9.0f));
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.drawVerticalLine ((int) xOf (f), r.getY(), r.getBottom());
            if (axisOutside) continue;
            g.setColour (GlowLookAndFeel::textDim.withAlpha (0.6f));
            g.drawText (f >= 1000.0 ? juce::String (f / 1000.0, 0) + "k" : juce::String ((int) f), (int) xOf (f) + 2, (int) r.getBottom() - 12, 30, 11, juce::Justification::left);
        }
        for (float db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
        {
            g.setColour (juce::Colours::white.withAlpha (std::abs (db) < 0.1f ? 0.15f : 0.06f));
            g.drawHorizontalLine ((int) yOf (db), r.getX(), r.getRight());
        }

        paintAnalyser (g, r);

        const bool solo = soloing && dragBand >= 0;
        const auto col = shown.on ? GlowLookAndFeel::amber : GlowLookAndFeel::textDim;

        // solo: shade exactly the region the solo filter lets through (same maths as the DSP:
        // bell = band-pass at its frequency and Q (Q held to 0.5..10), low shelf = low-pass,
        // high shelf = high-pass), with dashed edges at its -3 dB points
        if (solo)
        {
            const int b = dragBand;
            const double f0 = juce::jlimit (20.0, 20000.0, (double) shown.freq[b]);
            double lo = 20.0, hi = 20000.0;
            if (b == 0 && shown.lowShelf)       hi = f0;
            else if (b == 3 && shown.highShelf) lo = f0;
            else
            {
                const double q = juce::jlimit (0.1, 10.0, (double) shown.q[b]);
                const double k = 1.0 / (2.0 * q);
                lo = f0 * (std::sqrt (1.0 + k * k) - k);
                hi = f0 * (std::sqrt (1.0 + k * k) + k);
            }
            const float x0 = juce::jmax (r.getX(), xOf (juce::jmax (20.0, lo)));
            const float x1 = juce::jmin (r.getRight(), xOf (juce::jmin (20000.0, hi)));
            // everything outside the soloed region is dimmed
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> (r.getX(), r.getY(), x0 - r.getX(), r.getHeight()));
            g.fillRect (juce::Rectangle<float> (x1, r.getY(), r.getRight() - x1, r.getHeight()));
            g.setGradientFill (juce::ColourGradient (GlowLookAndFeel::amber.withAlpha (0.16f), 0.0f, r.getY(),
                                                     GlowLookAndFeel::amber.withAlpha (0.04f), 0.0f, r.getBottom(), false));
            g.fillRect (juce::Rectangle<float> (x0, r.getY(), x1 - x0, r.getHeight()));
            const float dash[] { 4.0f, 3.0f };
            g.setColour (GlowLookAndFeel::amber.withAlpha (0.8f));
            for (float ex : { x0, x1 })
                if (ex > r.getX() + 1.0f && ex < r.getRight() - 1.0f)
                    g.drawDashedLine (juce::Line<float> (ex, r.getY() + 2.0f, ex, r.getBottom() - 2.0f), dash, 2, 1.0f);
            g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
            g.drawText ("SOLO", juce::Rectangle<float> (x0, r.getBottom() - 28.0f, juce::jmax (40.0f, x1 - x0), 12.0f)
                                    .constrainedWithin (r.reduced (3.0f)), juce::Justification::centred);
        }

        // curve (while soloing: the full curve greyed out, and the soloed band's own curve in colour)
        auto curvePath = [&] (const EqSettings& es, bool withHpf = true)
        {
            juce::Path path;
            for (int i = 0; i <= 200; ++i)
            {
                const double f = 20.0 * std::pow (1000.0, i / 200.0);
                const float y = yOf ((float) (FourBandEQ::responseDb (es, f) + (withHpf ? hpfDb (f) : 0.0)));
                if (i == 0) path.startNewSubPath (xOf (f), y); else path.lineTo (xOf (f), y);
            }
            return path;
        };
        auto fillUnder = [&] (juce::Path path)
        {
            path.lineTo (r.getRight(), yOf (0.0f));
            path.lineTo (r.getX(), yOf (0.0f));
            path.closeSubPath();
            return path;
        };
        const auto path = curvePath (shown);
        const float dashes[] { 5.0f, 4.0f };
        if (hpfOn())
        {
            // the cut region, and (Keep lows) the clean lows coming back
            const float hx = xOf (hpfHz());
            g.setColour (GlowLookAndFeel::text.withAlpha (0.05f));
            g.fillRect (juce::Rectangle<float> (r.getX(), r.getY(), hx - r.getX(), r.getHeight()));
            if (shownKeep > 0.5f)
            {
                juce::Path kp;
                for (int i = 0; i <= 120; ++i)
                {
                    const double f = 20.0 * std::pow (hpfHz() * 4.0 / 20.0, i / 120.0);
                    const double lin = juce::jmax (1.0e-4, 1.0 - std::pow (10.0, hpfDb (f) / 20.0));
                    const float y = yOf ((float) (20.0 * std::log10 (lin)));
                    if (i == 0) kp.startNewSubPath (xOf (f), y); else kp.lineTo (xOf (f), y);
                }
                juce::Path dashed;
                juce::PathStrokeType (1.5f).createDashedStroke (dashed, kp, dashes, 2);
                g.setColour (GlowLookAndFeel::text.withAlpha (0.55f));
                g.fillPath (dashed);
            }
        }
        if (shownLink > 0.5f && shown.on)
        {
            // Link: the exact opposite runs after the tubes
            EqSettings mirror = shown;
            for (auto& gdb : mirror.gain) gdb = -gdb;
            juce::Path dashed;
            juce::PathStrokeType (1.4f).createDashedStroke (dashed, curvePath (mirror, false), dashes, 2);
            g.setColour (GlowLookAndFeel::text.withAlpha (0.4f));
            g.fillPath (dashed);
        }
        if (solo)
        {
            g.setColour (GlowLookAndFeel::textDim.withAlpha (0.45f));
            g.strokePath (path, juce::PathStrokeType (1.2f));
            EqSettings one = shown;
            one.on = true;
            for (int b = 0; b < EqSettings::kBands; ++b) one.bandOn[b] = b == dragBand && shown.bandOn[b];
            const auto bandPath = curvePath (one);
            g.setColour (GlowLookAndFeel::amber.withAlpha (0.18f));
            g.fillPath (fillUnder (bandPath));
            g.setColour (GlowLookAndFeel::amber);
            g.strokePath (bandPath, juce::PathStrokeType (2.0f));
        }
        else
        {
            // fill fades from the curve towards the 0 dB line
            juce::ColourGradient fill (col.withAlpha (0.30f), 0.0f, yOf (12.0f), col.withAlpha (0.04f), 0.0f, yOf (0.0f), false);
            juce::ColourGradient fillDown (col.withAlpha (0.30f), 0.0f, yOf (-12.0f), col.withAlpha (0.04f), 0.0f, yOf (0.0f), false);
            g.saveState();
            g.reduceClipRegion (juce::Rectangle<float> (r.getX(), r.getY(), r.getWidth(), yOf (0.0f) - r.getY()).toNearestInt());
            g.setGradientFill (fill);
            g.fillPath (fillUnder (path));
            g.restoreState();
            g.saveState();
            g.reduceClipRegion (juce::Rectangle<float> (r.getX(), yOf (0.0f), r.getWidth(), r.getBottom() - yOf (0.0f)).toNearestInt());
            g.setGradientFill (fillDown);
            g.fillPath (fillUnder (path));
            g.restoreState();
            g.setColour (col.withAlpha (0.2f));
            g.strokePath (path, juce::PathStrokeType (5.0f));
            g.setColour (shown.on ? GlowLookAndFeel::text.interpolatedWith (col, 0.55f) : col);
            g.strokePath (path, juce::PathStrokeType (1.8f));
        }

        // dynamic bands: the live curve, plus a bar from each point to where its range can take it
        if (shown.on && ! solo)
        {
            bool moving = false;
            EqSettings live = shown;
            for (int b = 0; b < EqSettings::kBands; ++b)
            {
                live.gain[b] += shownDyn[b];
                moving = moving || std::abs (shownDyn[b]) > 0.05f;
                if (! exists (shown, b) || ! shown.bandOn[b] || std::abs (shown.dynRange[b]) < 0.05f) continue;
                const float x = xOf (shown.freq[b]), y0 = yOf (shown.gain[b]), y1 = yOf (shown.gain[b] + shown.dynRange[b]);
                g.setColour (GlowLookAndFeel::yellow.withAlpha (0.45f));
                g.drawLine (x, y0, x, y1, 2.0f);
                g.drawLine (x - 5.0f, y1, x + 5.0f, y1, 2.0f);
                g.setColour (GlowLookAndFeel::yellow);
                g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, yOf (live.gain[b]) }));
            }
            if (moving)
            {
                g.setColour (GlowLookAndFeel::yellow.withAlpha (0.9f));
                g.strokePath (curvePath (live), juce::PathStrokeType (1.4f));
            }
        }

        // band handles (bigger when hovered or dragged), with a readout for the active one
        for (size_t bi = 0; bi < bands.size(); ++bi)
        {
            const int b = bands[bi];
            if (! exists (shown, b)) continue;
            const float x = xOf (shown.freq[b]), y = yOf (shown.gain[b]);
            const bool active = solo ? b == dragBand : (b == hover || b == dragBand);
            const bool greyed = solo && b != dragBand;
            const bool bypassed = ! shown.bandOn[b];
            const float rad = active ? 8.0f : 6.0f;
            const auto hc = active ? GlowLookAndFeel::text : (greyed || bypassed) ? GlowLookAndFeel::textDim.withAlpha (bypassed ? 0.6f : 0.35f) : col;
            g.setColour (hc);
            if (bypassed)
            {
                // bypassed band: hollow ring with its number, so it's clearly out but still grabbable
                g.setColour (GlowLookAndFeel::bg.withAlpha (0.85f));
                g.fillEllipse (x - rad, y - rad, 2.0f * rad, 2.0f * rad);
                g.setColour (hc);
                g.drawEllipse (x - rad + 0.75f, y - rad + 0.75f, 2.0f * rad - 1.5f, 2.0f * rad - 1.5f, 1.5f);
            }
            else
            {
                // a flat band is a grey dot; a band that's doing something glows amber
                const bool flat = std::abs (shown.gain[b]) < 0.05f;
                const auto fc = active ? GlowLookAndFeel::text : (greyed || ! shown.on || flat) ? juce::Colour (0xffa8a29a).withAlpha (greyed ? 0.4f : 1.0f) : col;
                if (! greyed && ! flat && shown.on)
                {
                    g.setGradientFill (juce::ColourGradient (col.withAlpha (0.45f), x, y, col.withAlpha (0.0f), x + rad * 2.4f, y, true));
                    g.fillEllipse (x - rad * 2.4f, y - rad * 2.4f, rad * 4.8f, rad * 4.8f);
                }
                g.setColour (fc);
                g.fillEllipse (x - rad, y - rad, 2.0f * rad, 2.0f * rad);
                g.setColour (juce::Colours::black.withAlpha (0.55f));
                g.drawEllipse (x - rad, y - rad, 2.0f * rad, 2.0f * rad, 1.2f);
            }
            if (b == selected) { g.setColour (GlowLookAndFeel::text.withAlpha (0.8f)); g.drawEllipse (x - rad - 3.0f, y - rad - 3.0f, 2.0f * rad + 6.0f, 2.0f * rad + 6.0f, 1.2f); }
            g.setColour (bypassed ? hc : GlowLookAndFeel::bg);
            g.setFont (juce::FontOptions (active ? 10.0f : 8.5f, juce::Font::bold));
            if (axisOutside && ! active && ! bypassed) continue;   // main panel: clean dots, the name shows on hover
            g.drawText (bi < names.size() ? names[bi] : bands.size() == 3 ? juce::String::charToString ("LMH"[bi]) : juce::String (b + 1),
                        juce::Rectangle<float> (x - rad, y - rad, 2.0f * rad, 2.0f * rad), juce::Justification::centred);
            if (active)
            {
                const juce::String txt = (shown.freq[b] >= 1000.0f ? juce::String (shown.freq[b] / 1000.0f, 2) + " kHz" : juce::String ((int) shown.freq[b]) + " Hz")
                                         + "   " + (shown.gain[b] > 0.05f ? "+" : "") + juce::String (shown.gain[b], 1) + " dB"
                                         + (qParam[b] != nullptr ? "   Q " + juce::String (shown.q[b], 2) : juce::String())
                                         + (bypassed ? "   OFF" : "")
                                         + (soloing && b == dragBand ? "   SOLO" : "");
                auto box = juce::Rectangle<float> (x - 80.0f, y - rad - 22.0f, 160.0f, 16.0f).constrainedWithin (r.reduced (2.0f));
                g.setColour (juce::Colours::black.withAlpha (0.7f));
                g.fillRoundedRectangle (box, 3.0f);
                g.setColour (GlowLookAndFeel::text);
                g.setFont (juce::FontOptions (10.5f));
                g.drawText (txt, box, juce::Justification::centred);
            }
        }
        if (hpfOn())
        {
            const auto pt = hpPoint();
            const bool active = hover == kHp || dragBand == kHp;
            const float rad = active ? 9.0f : 7.5f;
            g.setColour (GlowLookAndFeel::bg.withAlpha (0.9f));
            g.fillEllipse (pt.x - rad, pt.y - rad, 2.0f * rad, 2.0f * rad);
            g.setColour (GlowLookAndFeel::text);
            g.drawEllipse (pt.x - rad + 0.75f, pt.y - rad + 0.75f, 2.0f * rad - 1.5f, 2.0f * rad - 1.5f, 1.5f);
            g.setFont (juce::FontOptions (7.5f, juce::Font::bold));
            g.drawText ("HP", juce::Rectangle<float> (pt.x - rad, pt.y - rad, 2.0f * rad, 2.0f * rad), juce::Justification::centred);
            if (active)
            {
                const float hz = hpfHz();
                auto box = juce::Rectangle<float> (pt.x - 40.0f, pt.y - rad - 22.0f, 80.0f, 16.0f).constrainedWithin (r.reduced (2.0f));
                g.setColour (juce::Colours::black.withAlpha (0.7f));
                g.fillRoundedRectangle (box, 3.0f);
                g.setColour (GlowLookAndFeel::text);
                g.setFont (juce::FontOptions (10.5f));
                g.drawText ("HPF " + juce::String ((int) std::round (hz)) + " Hz", box, juce::Justification::centred);
            }
        }
    }

private:
    void paintClean (juce::Graphics& g) const
    {
        using L = GlowLookAndFeel;
        const auto r = getLocalBounds().toFloat();
        auto xOf = [&r] (double f) { return r.getX() + r.getWidth() * (float) (std::log (f / 20.0) / std::log (1000.0)); };
        auto yOf = [&r] (float db) { return r.getCentreY() - r.getHeight() * 0.45f * juce::jlimit (-1.1f, 1.1f, db / 20.0f); };
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff15130f), 0.0f, r.getY(), juce::Colour (0xff0b0a09), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, 6.0f);

        // quiet grid; labels only along the bottom and the right edge
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            g.setColour (juce::Colours::white.withAlpha (0.035f));
            g.drawVerticalLine ((int) xOf (f), r.getY(), r.getBottom());
        }
        for (float db : { -12.0f, -6.0f, 6.0f, 12.0f }) g.drawHorizontalLine ((int) yOf (db), r.getX(), r.getRight());
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.drawHorizontalLine ((int) yOf (0.0f), r.getX(), r.getRight());

        g.setOpacity (1.0f);
        paintAnalyser (g, r);

        g.setFont (juce::FontOptions (10.0f));
        g.setColour (L::textDim.withAlpha (0.75f));
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            g.drawText (f >= 1000.0 ? juce::String ((int) (f / 1000.0)) + "k" : juce::String ((int) f), juce::Rectangle<float> (xOf (f) - 20.0f, r.getBottom() - 16.0f, 40.0f, 12.0f), juce::Justification::centred);
        for (int db : { -12, -6, 0, 6, 12 })
            g.drawText ((db > 0 ? "+" : "") + juce::String (db), juce::Rectangle<float> (r.getRight() - 34.0f, yOf ((float) db) - 14.0f, 28.0f, 12.0f), juce::Justification::centredRight);

        // every band's own shape, then the sum
        constexpr int N = 241;
        std::array<double, N> f;
        for (int i = 0; i < N; ++i) f[(size_t) i] = 20.0 * std::pow (1000.0, (double) i / (N - 1));
        using Curve = std::array<float, N>;
        auto lineOf = [&] (const Curve& c, bool start, juce::Path& path, bool backwards = false)
        {
            for (int k = 0; k < N; ++k)
            {
                const int i = backwards ? N - 1 - k : k;
                const juce::Point<float> pt (xOf (f[(size_t) i]), yOf (c[(size_t) i]));
                if (k == 0 && start) path.startNewSubPath (pt); else path.lineTo (pt);
            }
        };
        const Curve flat {};
        Curve total {}, livec {};
        bool moving = false;
        const bool solo = soloing && dragBand >= 0;
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            if (! exists (shown, b) || ! shown.bandOn[b]) continue;
            Curve c {}, e {}, now {};
            FourBandEQ::addBandResponse (shown, b, f.data(), c.data(), N, sampleRate);
            EqSettings t = shown;
            const bool dyn = std::abs (shown.dynRange[b]) > 0.05f;
            if (dyn) { t.gain[b] = shown.gain[b] + shown.dynRange[b]; FourBandEQ::addBandResponse (t, b, f.data(), e.data(), N, sampleRate); }
            if (std::abs (shownDyn[b]) > 0.05f)
            {
                moving = true;
                t.gain[b] = shown.gain[b] + shownDyn[b];
                FourBandEQ::addBandResponse (t, b, f.data(), now.data(), N, sampleRate);
            }
            else now = c;
            for (int i = 0; i < N; ++i) { total[(size_t) i] += c[(size_t) i]; livec[(size_t) i] += now[(size_t) i]; }
            if (! working (shown, b)) continue;

            const bool hot = b == selected || b == hover || b == dragBand;
            const float dim = ! shown.on ? 0.3f : solo && b != dragBand ? 0.25f : 1.0f;
            const auto col = bandColour (b);
            juce::Path area;   // from flat to the band's curve
            lineOf (c, true, area); lineOf (flat, false, area, true); area.closeSubPath();
            g.setColour (col.withAlpha ((hot ? 0.24f : 0.11f) * dim));
            g.fillPath (area);
            if (dyn)   // where the dynamics can take it: a stronger band between the two extremes
            {
                juce::Path reach;
                lineOf (c, true, reach); lineOf (e, false, reach, true); reach.closeSubPath();
                // (a spectral band only reaches down in places, so its area is fainter)
                g.setColour (col.withAlpha ((hot ? 0.42f : 0.26f) * dim * (shown.dynSpectral[b] ? 0.45f : 1.0f)));
                g.fillPath (reach);
            }
            juce::Path edge;
            lineOf (dyn ? e : c, true, edge);
            g.setColour (col.withAlpha ((hot ? 0.8f : 0.4f) * dim));
            g.strokePath (edge, juce::PathStrokeType (1.0f));
        }
        // spectral cuts: hang them off the live curve, and show them on their own from the 0 line
        Curve spec {};
        bool cutting = false;
        for (int i = 0; i < N; ++i)
        {
            const double at = std::log2 (f[(size_t) i] / 20.0) * SpectralSuppressor::kPerOct;
            const int k = juce::jlimit (0, SpectralSuppressor::kNodes - 2, (int) at);
            const float t = (float) juce::jlimit (0.0, 1.0, at - k);
            spec[(size_t) i] = shownSpec[k] + t * (shownSpec[k + 1] - shownSpec[k]);
            cutting = cutting || spec[(size_t) i] < -0.1f;
            livec[(size_t) i] += spec[(size_t) i];
        }
        if (cutting && shown.on)
        {
            moving = true;
            juce::Path teeth;
            lineOf (spec, true, teeth); lineOf (flat, false, teeth, true); teeth.closeSubPath();
            g.setColour (L::yellow.withAlpha (0.30f));
            g.fillPath (teeth);
        }
        juce::Path sum;
        lineOf (moving ? livec : total, true, sum);
        g.setColour (L::text.withAlpha (shown.on ? 0.12f : 0.04f));
        g.strokePath (sum, juce::PathStrokeType (5.0f));
        g.setColour (shown.on ? L::text : L::textDim.withAlpha (0.6f));
        g.strokePath (sum, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));

        // points: small dots, no numbers. A band that isn't doing anything yet is only a hint.
        for (int b = 0; b < EqSettings::kBands; ++b)
        {
            if (! exists (shown, b)) continue;
            const bool hot = b == hover || b == dragBand, sel = b == selected, idle = ! working (shown, b) && ! hot && ! sel;
            const juce::Point<float> pt (xOf (shown.freq[b]), yOf (shown.gain[b]));
            const auto col = bandColour (b).withMultipliedAlpha (shown.on ? 1.0f : 0.5f);
            const float rad = idle ? 3.5f : hot || sel ? 7.0f : 5.5f;
            const auto dot = juce::Rectangle<float> (2.0f * rad, 2.0f * rad).withCentre (pt);
            if (idle) { g.setColour (L::textDim.withAlpha (0.55f)); g.fillEllipse (dot); continue; }
            if (sel || hot) { g.setColour (L::text.withAlpha (sel ? 0.95f : 0.5f)); g.drawEllipse (dot.expanded (3.0f), 1.6f); }
            if (shown.bandOn[b]) { g.setColour (col); g.fillEllipse (dot); }
            else { g.setColour (L::bg); g.fillEllipse (dot); g.setColour (L::textDim); g.drawEllipse (dot.reduced (0.7f), 1.4f); }
            if (std::abs (shownDyn[b]) > 0.05f)   // where it is right now
            {
                g.setColour (col.brighter (0.5f));
                g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ pt.x, yOf (shown.gain[b] + shownDyn[b]) }));
            }
            if (hot)
            {
                const auto txt = (shown.freq[b] >= 1000.0f ? juce::String (shown.freq[b] / 1000.0f, 2) + " kHz" : juce::String ((int) shown.freq[b]) + " Hz")
                                 + "   " + (shown.gain[b] > 0.05f ? "+" : "") + juce::String (shown.gain[b], 1) + " dB" + (solo && b == dragBand ? "   SOLO" : "");
                const auto box = juce::Rectangle<float> (pt.x - 62.0f, pt.y - 32.0f, 124.0f, 17.0f).constrainedWithin (r.reduced (3.0f));
                g.setColour (juce::Colours::black.withAlpha (0.75f)); g.fillRoundedRectangle (box, 4.0f);
                g.setColour (L::text); g.setFont (juce::FontOptions (10.5f)); g.drawText (txt, box, juce::Justification::centred);
            }
        }
        bool any = false;
        for (int b = 0; b < EqSettings::kBands; ++b) any = any || working (shown, b);
        if (! any && selected < 0)
        {
            g.setColour (L::textDim.withAlpha (0.8f)); g.setFont (juce::FontOptions (12.5f));
            g.drawText ("Double-click anywhere to add a band", r.withTrimmedTop (r.getHeight() * 0.62f).withHeight (20.0f), juce::Justification::centred);
        }
    }

    // One averaged spectrum: 4096-point FFT, falls back slowly so it reads like a meter
    struct Spectrum
    {
        static constexpr int kOrder = 12, kN = 1 << kOrder;
        juce::dsp::FFT fft { kOrder };
        std::vector<float> ring = std::vector<float> ((size_t) kN, 0.0f), work = std::vector<float> ((size_t) kN * 2, 0.0f), db = std::vector<float> ((size_t) kN / 2, -120.0f);
        int pos = 0, idle = 1000;
        double sr = 48000.0;
        void clear() { std::fill (ring.begin(), ring.end(), 0.0f); std::fill (db.begin(), db.end(), -120.0f); idle = 1000; }
        bool pull (SpectrumTap& tap, double rate)
        {
            int got = 0;
            tap.pull ([&] (float v) { ring[(size_t) pos] = v; pos = (pos + 1) % kN; ++got; });
            sr = rate;
            if (got == 0 && ++idle > 60) return false;   // nothing playing: let it fall, then rest
            if (got > 0) idle = 0;
            for (int i = 0; i < kN; ++i)
                work[(size_t) i] = got > 0 ? ring[(size_t) ((pos + i) % kN)] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) kN)) : 0.0f;
            std::fill (work.begin() + kN, work.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (work.data(), true);
            for (int k = 0; k < kN / 2; ++k)   // 0 dB = a full-scale sine
            {
                const float v = juce::Decibels::gainToDecibels (work[(size_t) k] * 4.0f / (float) kN, -120.0f);
                auto& d = db[(size_t) k];
                d += (v > d ? 0.55f : 0.12f) * (v - d);
            }
            return true;
        }
        // level around f, tilted 4.5 dB/oct about 1 kHz so a balanced mix looks level
        float at (double f, double ratio) const
        {
            const double k = f * kN / sr;
            const int k0 = juce::jlimit (1, kN / 2 - 2, (int) k), k1 = juce::jlimit (k0, kN / 2 - 2, (int) (k * ratio));
            float v = db[(size_t) k0] + (float) juce::jlimit (0.0, 1.0, k - k0) * (db[(size_t) k0 + 1] - db[(size_t) k0]);
            for (int i = k0 + 1; i <= k1; ++i) v = juce::jmax (v, db[(size_t) i]);
            return v + 4.5f * (float) std::log2 (f / 1000.0);
        }
    };

    void paintAnalyser (juce::Graphics& g, juce::Rectangle<float> r) const
    {
        if (pre == nullptr) return;
        auto path = [&r] (const Spectrum& s)
        {
            juce::Path sp;
            constexpr int N = 240;
            for (int i = 0; i <= N; ++i)
            {
                const double f = 20.0 * std::pow (1000.0, (double) i / N);
                const float y = juce::jmap (juce::jlimit (-90.0f, 0.0f, s.at (f, std::pow (1000.0, 1.0 / N))), -90.0f, 0.0f, r.getBottom(), r.getY());
                const float x = r.getX() + r.getWidth() * (float) i / N;
                if (i == 0) sp.startNewSubPath (x, y); else sp.lineTo (x, y);
            }
            return sp;
        };
        g.saveState();
        g.reduceClipRegion (r.toNearestInt());
        if (scFft.idle < 60) { g.setColour (GlowLookAndFeel::green.withAlpha (0.5f)); g.strokePath (path (scFft), juce::PathStrokeType (1.0f)); }
        if (preFft.idle < 60) { g.setColour (GlowLookAndFeel::textDim.withAlpha (0.45f)); g.strokePath (path (preFft), juce::PathStrokeType (1.0f)); }
        if (postFft.idle < 60)
        {
            auto p2 = path (postFft);
            p2.lineTo (r.getBottomRight()); p2.lineTo (r.getBottomLeft()); p2.closeSubPath();
            g.setGradientFill (juce::ColourGradient (GlowLookAndFeel::text.withAlpha (0.20f), 0.0f, r.getY(), GlowLookAndFeel::text.withAlpha (0.05f), 0.0f, r.getBottom(), false));
            g.fillPath (p2);
        }
        g.restoreState();
    }

    juce::Point<float> hpPoint() const
    {
        const auto r = getLocalBounds().toFloat();
        const float x = r.getX() + r.getWidth() * std::log (hpfHz() / 20.0f) / std::log (1000.0f);
        const float y = r.getCentreY() - r.getHeight() * 0.5f * (-3.0f / 20.0f) * 0.9f;
        return { x, y };
    }

    int hitBand (juce::Point<float> pos) const
    {
        const auto r = getLocalBounds().toFloat();
        int best = -1;
        float bestD = 14.0f;   // grab radius, px
        if (hpfOn() && pos.getDistanceFrom (hpPoint()) < bestD) { bestD = pos.getDistanceFrom (hpPoint()); best = kHp; }
        for (int b : bands)
        {
            if (! exists (shown, b)) continue;
            const float x = r.getX() + r.getWidth() * std::log (shown.freq[b] / 20.0f) / std::log (1000.0f);
            const float y = r.getCentreY() - r.getHeight() * 0.5f * juce::jlimit (-1.0f, 1.0f, shown.gain[b] / 20.0f) * 0.9f;
            const float d = pos.getDistanceFrom ({ x, y });
            if (d < bestD) { bestD = d; best = b; }
        }
        return best;
    }

    float gainOf (int b) const { return gainParam[b]->convertFrom0to1 (gainParam[b]->getValue()); }

    static void setParam (juce::RangedAudioParameter* prm, float v)
    {
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    }

    juce::AudioProcessorValueTreeState& state;
    juce::String p;
    std::vector<int> bands;
    EqSettings shown;
    juce::RangedAudioParameter* freqParam[EqSettings::kBands] {}, * gainParam[EqSettings::kBands] {}, * qParam[EqSettings::kBands] {};
    juce::RangedAudioParameter* bandOnParam[EqSettings::kBands] {};
    juce::RangedAudioParameter* rangeParam[EqSettings::kBands] {};
    float shownDyn[EqSettings::kBands] {};
    float shownSpec[SpectralSuppressor::kNodes] {};
    Spectrum preFft, postFft, scFft;
    SpectrumTap* pre = nullptr, * post = nullptr, * side = nullptr;
    double sampleRate = 48000.0;
    juce::RangedAudioParameter* onParam = nullptr;
    juce::RangedAudioParameter* hpfParam = nullptr;
    std::atomic<float>* slopeP = nullptr, * keepP = nullptr, * linkP = nullptr;
    float shownHpf = -1.0f, shownSlope = -1.0f, shownKeep = -1.0f, shownLink = -1.0f;
    int hover = -1, dragBand = -1;
    // relative-drag anchor (re-taken whenever the modifier mode changes)
    juce::Point<float> anchorPos;
    float anchorF = 1000.0f, anchorG = 0.0f, anchorQ = 1.0f;
    int anchorMode = -1;
    bool soloing = false;

    float valueOf (juce::RangedAudioParameter* prm) const { return prm->convertFrom0to1 (prm->getValue()); }
    void anchor (const juce::MouseEvent& e)
    {
        anchorPos = e.position;
        anchorF = valueOf (freqParam[dragBand]);
        anchorG = valueOf (gainParam[dragBand]);
        anchorQ = qParam[dragBand] != nullptr ? valueOf (qParam[dragBand]) : 1.0f;
        anchorMode = e.mods.isCommandDown() ? 2 : (e.mods.isAltDown() ? 1 : 0);
    }
    void updateSolo (bool want)
    {
        want = want && dragBand >= 0 && dragBand != kHp;
        if (want == soloing) return;
        soloing = want;
        if (onSolo) onSolo (want ? dragBand : -1);
        repaint();
    }
};

//==============================================================================
class EqPanel : public ModulePanel
{
public:
    // what the panel reads from the running plug-in
    struct Live
    {
        SpectrumTap* pre, * post, * sidechain;
        double sampleRate;
        std::function<float (int)> dynGain, spectralCut;
        std::function<bool()> hasSidechain;
        bool* showAnalyser;
    };

    void setSoloHandler (std::function<void (int)> f) override { curve.onSolo = std::move (f); }
    EqPanel (juce::AudioProcessorValueTreeState& s, const juce::String& prefix, const juce::String& pathName, Live l)
        : ModulePanel (s, juce::String::fromUTF8 ("GLOW  \xe2\x80\x94  ") + pathName + " EQUALIZER", prefix + "EqOn"),
          state (s), p (prefix), live (std::move (l)), curve (s, prefix), voice (s, prefix + "EqVoice", EqVoice::count)
    {
        voice.tip ("EQ circuit. CLASSIC: Glow's original digital curves. OPEN: the same EQ with a true analog-shaped top end (no squeezing near 20 kHz). "
                   "PUNCH: American console style, bells get narrower the harder you push (Q reads true at 6 dB). "
                   "PASSIVE: broad tube-program-EQ curves; boosting the low shelf also scoops the low mids just above it (band 1 Q sets how much).");
        addAndMakeVisible (voice);
        headerExtra = &voice;
        headerExtraW = 344;
        curve.clean = true;
        addAndMakeVisible (curve);
        curve.setTooltip ("Double-click an empty spot: add a band (up to 8). Drag a point: frequency and gain. Cmd-drag or scroll: Q. Option-drag: frequency only. "
                          "Hold Shift while dragging: solo that band. Double-click a point: bypass it. Option-double-click: gain to 0. Right-click a point: remove it.");
        curve.onSelect = [this] (int b) { select (b); };
        curve.dynNow = live.dynGain;
        curve.specNow = live.spectralCut;

        analyser.setButtonText ("ANALYSER");
        analyser.setClickingTogglesState (true);
        analyser.setToggleState (*live.showAnalyser, juce::dontSendNotification);
        analyser.setTooltip ("Live spectrum behind the curve. Filled: after the EQ and comp. Thin line: before. Green: the sidechain, when something is routed to it.");
        analyser.onClick = [this] { *live.showAnalyser = analyser.getToggleState(); applyAnalyser(); };
        addAndMakeVisible (analyser);

        addChildComponent (strip);
        for (auto* b : { &prev, &next, &dynamic, &spectral, &remove }) strip.addAndMakeVisible (b);
        prev.setTooltip ("Previous band"); next.setTooltip ("Next band");
        prev.onClick = [this] { step (-1); }; next.onClick = [this] { step (1); };
        remove.setTooltip ("Remove this band");
        remove.onClick = [this] { if (sel >= 0) curve.removeBand (sel); };
        dynamic.setTooltip ("Make this band dynamic: it moves only when that part of the sound gets loud. Opens Range, Threshold, Attack and Release.");
        spectral.setTooltip ("Spectral suppressor: finds the frequencies inside this band that stick out (rings, harshness, whistles) and cuts only those, "
                             "leaving the rest of the band alone. Range = deepest cut, Sensitivity = how little it takes. The band's shape sets where it may work.");
        dynamic.onClick = [this] { setMode (isDynamic() && ! isSpectral() ? 0 : 1); };
        spectral.onClick = [this] { setMode (isSpectral() ? 0 : 2); };
        applyAnalyser();
        const auto e = curve.read();   // open on the first band that's doing something
        for (int b = 0; b < EqSettings::kBands && sel < 0; ++b) if (EqCurve::working (e, b)) select (b);
    }
    ~EqPanel() override { tapsOn (false); }

    void refresh() override
    {
        curve.refresh();
        if (sel < 0) return;
        if (isDynamic() != stripDynamic || isSpectral() != stripSpectral) layoutStrip();
        const bool lost = ext.button.getToggleState() && ! live.hasSidechain();
        ext.button.setButtonText (lost ? "NO INPUT" : "SIDECHAIN");
        dodge();
    }

    void select (int b)
    {
        if (b == sel) return;
        sel = b;
        curve.selected = b;
        strip.setVisible (b >= 0);
        // let go of the old band's parameters before the knobs move
        for (auto* k : { &freq, &gain, &q, &range, &thresh, &sens, &attack, &release }) k->attach.reset();
        ext.attach.reset(); shelf.attach.reset(); power.attach.reset();
        if (b < 0) { curve.repaint(); return; }

        const juce::String n (b + 1), B = "Band " + n + ": ";
        const EqSettings def;
        strip.colour = EqCurve::bandColour (b);
        strip.title = n;
        freq.setup (strip, state, p + "EqFreq" + n, "FREQ", def.freq[b], 10.0f);
        gain.setup (strip, state, p + "EqGain" + n, "GAIN", 0.0, 10.0f);
        q.setup (strip, state, p + "EqQ" + n, "Q", def.q[b], 10.0f);
        range.setup (strip, state, p + "EqDynRange" + n, "RANGE", 0.0, 10.0f);
        thresh.setup (strip, state, p + "EqDynThresh" + n, "THRESHOLD", def.dynThresh[b], 10.0f);
        sens.setup (strip, state, p + "EqDynSens" + n, "SENSITIVITY", 50.0, 10.0f);
        attack.setup (strip, state, p + "EqDynAttack" + n, "ATTACK", def.dynAttack[b], 10.0f);
        release.setup (strip, state, p + "EqDynRelease" + n, "RELEASE", def.dynRelease[b], 10.0f);
        ext.setup (strip, state, p + "EqDynExt" + n, "SIDECHAIN");
        power.setup (strip, state, p + "EqBand" + n + "On", "ON");
        if (b == 0 || b == 3) shelf.setup (strip, state, p + (b == 0 ? "EqLowShelf" : "EqHighShelf"), "SHELF");
        freq.tip (B + "frequency");
        gain.tip (B + "boost or cut");
        q.tip (B + "width: low Q = broad, high Q = narrow");
        range.tip (B + "how far it moves when that part of the sound gets loud: down = it ducks, up = it expands");
        thresh.tip (B + "how loud that part of the spectrum has to get before the band starts moving");
        sens.tip (B + "how little a frequency has to stick out from its surroundings before it gets cut. Low = only what really rings, high = nearly everything.");
        attack.tip (B + "how fast it moves");
        release.tip (B + "how fast it comes back");
        power.button.setTooltip (B + "in or out");
        ext.button.setTooltip (B + "listen to the external sidechain instead of this track. Route the kick to Glow's sidechain input, and this band ducks whenever the kick hits.");
        shelf.button.setTooltip (B + "shelf (on) or bell (off)");
        layoutStrip();
        curve.repaint();
    }

protected:
    void layoutContent (juce::Rectangle<int> r) override
    {
        curve.setBounds (r);
        analyser.setBounds (r.getX() + 10, r.getY() + 10, 92, 22);
        layoutStrip();
    }

private:
    // the floating controls for the selected point
    struct Strip : public juce::Component
    {
        juce::Colour colour;
        juce::String title;
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (1.0f);
            g.setColour (juce::Colour (0xee1a1814));
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (GlowLookAndFeel::edge.brighter (0.25f));
            g.drawRoundedRectangle (r, 9.0f, 1.0f);
            g.setColour (colour);
            g.fillEllipse (juce::Rectangle<float> (20.0f, 20.0f).withCentre ({ 58.0f, 23.0f }));
            g.setColour (GlowLookAndFeel::bg);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (title, juce::Rectangle<float> (20.0f, 20.0f).withCentre ({ 58.0f, 23.0f }), juce::Justification::centred);
        }
    };

    bool isDynamic() const { return sel >= 0 && std::abs (state.getRawParameterValue (p + "EqDynRange" + juce::String (sel + 1))->load()) > 0.05f; }

    bool isSpectral() const { return isDynamic() && state.getRawParameterValue (p + "EqDynSpectral" + juce::String (sel + 1))->load() > 0.5f; }

    void setMode (int m)   // 0 = static, 1 = dynamic (the whole band moves), 2 = spectral
    {
        if (sel < 0) return;
        auto* rp = state.getParameter (p + "EqDynRange" + juce::String (sel + 1));
        auto* sp = state.getParameter (p + "EqDynSpectral" + juce::String (sel + 1));
        const float now = rp->convertFrom0to1 (rp->getValue());
        if (std::abs (now) > 0.05f) lastRange[sel] = now;
        EqCurve::gesture (sp, m == 2 ? 1.0f : 0.0f);
        EqCurve::gesture (rp, m == 0 ? 0.0f : m == 2 ? -std::abs (lastRange[sel]) : lastRange[sel]);
        layoutStrip();
    }

    void step (int dir)
    {
        const auto e = curve.read();
        for (int i = 1; i <= EqSettings::kBands; ++i)
        {
            const int b = (sel + dir * i + 8 * EqSettings::kBands) % EqSettings::kBands;
            if (EqCurve::working (e, b)) { select (b); return; }
        }
    }

    void layoutStrip()
    {
        if (sel < 0 || curve.getWidth() <= 0) return;
        const bool dyn = stripDynamic = isDynamic(), spec = stripSpectral = isSpectral();
        constexpr int H = 116, kw = 78;
        const int W = 108 + 3 * kw + 112 + (dyn ? 4 * kw : 0) + 28;
        strip.setSize (W, H);
        prev.setBounds (12, 13, 26, 20); next.setBounds (78, 13, 26, 20);
        const bool canShelf = sel == 0 || sel == 3;
        power.button.setBounds (12, 46, 92, 24);
        shelf.button.setVisible (canShelf); shelf.button.setBounds (12, 76, 92, 24);
        int x = 110;
        for (auto* k : { &freq, &gain, &q }) { k->place ({ x, 10, kw, H - 18 }, 14); x += kw; }
        dynamic.setBounds (x + 6, 14, 98, 24);
        spectral.setBounds (x + 6, 45, 98, 24);
        dynamic.setToggleState (dyn && ! spec, juce::dontSendNotification);
        spectral.setToggleState (spec, juce::dontSendNotification);
        ext.button.setVisible (dyn); ext.button.setBounds (x + 6, 76, 98, 24);
        x += 112;
        auto* second = spec ? &sens : &thresh;
        auto* unused = spec ? &thresh : &sens;
        unused->slider.setVisible (false); unused->label.setVisible (false);
        for (auto* k : { &range, second, &attack, &release })
        {
            k->slider.setVisible (dyn); k->label.setVisible (dyn);
            if (dyn) { k->place ({ x, 10, kw, H - 18 }, 14); x += kw; }
        }
        remove.setBounds (W - 26, 8, 18, 18);
        atTop = false;
        placeStrip();
        dodge();
        strip.repaint();
    }
    void placeStrip()
    {
        const auto c = curve.getBounds();
        strip.setTopLeftPosition (c.getCentreX() - strip.getWidth() / 2, atTop ? c.getY() + 10 : c.getBottom() - 24 - strip.getHeight());
    }
    // sits at the bottom, and hops to the top while the selected point is underneath it
    void dodge()
    {
        const auto at = curve.getPosition().toFloat();
        const auto c = curve.getBounds();
        const auto low = strip.getBounds().withY (c.getBottom() - 24 - strip.getHeight()).toFloat();
        const auto zone = low.expanded (atTop ? 26.0f : 12.0f);
        const bool want = zone.contains (curve.pointOf (sel) + at) || zone.contains (curve.pointOf (sel, true) + at);
        if (want != atTop) { atTop = want; placeStrip(); }
    }

    void tapsOn (bool on) { for (auto* t : { live.pre, live.post, live.sidechain }) t->setOn (on); }
    void applyAnalyser()
    {
        const bool on = *live.showAnalyser;
        tapsOn (on);
        if (on) curve.setAnalyser (live.pre, live.post, live.sidechain, live.sampleRate);
        else curve.setAnalyser (nullptr, nullptr, nullptr, live.sampleRate);
    }

    juce::AudioProcessorValueTreeState& state;
    juce::String p;
    Live live;
    EqCurve curve;
    ChoiceButtons voice;
    juce::TextButton analyser;
    Strip strip;
    juce::TextButton prev { "<" }, next { ">" }, dynamic { "DYNAMIC" }, spectral { "SPECTRAL" }, remove { "x" };
    Knob freq, gain, q, range, thresh, sens, attack, release;
    ToggleParam ext, shelf, power;
    float lastRange[EqSettings::kBands] { -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f };
    int sel = -1;
    bool stripDynamic = false, stripSpectral = false, atTop = false;
};

//==============================================================================
// Horizontal gain-reduction meter, 0 to -20 dB, drawn from the right.
class GrMeter : public juce::Component, public juce::SettableTooltipClient
{
public:
    void set (float grDb)
    {
        const float v = juce::jlimit (0.0f, 20.0f, -grDb);
        shown = v > shown ? v : shown * 0.85f + v * 0.15f;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (r, 3.0f);
        auto bar = r.reduced (2.0f);
        g.setColour (GlowLookAndFeel::amber);
        g.fillRect (bar.withLeft (bar.getRight() - bar.getWidth() * shown / 20.0f));
        g.setColour (GlowLookAndFeel::textDim);
        g.setFont (juce::FontOptions (9.0f));
        for (int db : { 1, 3, 6, 10, 15 })
        {
            const float x = bar.getRight() - bar.getWidth() * (float) db / 20.0f;
            g.drawVerticalLine ((int) x, bar.getY(), bar.getY() + 4.0f);
        }
        g.setColour (GlowLookAndFeel::text);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("GR  " + (shown < 0.05f ? juce::String ("0.0") : juce::String (-shown, 1)) + " dB", getLocalBounds().reduced (6, 0), juce::Justification::centredLeft);
    }

private:
    float shown = 0.0f;
};

//==============================================================================
class CompPanel : public ModulePanel
{
public:
    CompPanel (juce::AudioProcessorValueTreeState& s, const juce::String& prefix, const juce::String& pathName,
               std::function<float()> grSource, std::function<float()> makeupSource, std::function<bool()> sidechainPresent)
        : ModulePanel (s, juce::String::fromUTF8 ("GLOW  \xe2\x80\x94  ") + pathName + " COMPRESSOR", prefix + "CompOn"),
          ratio (s, prefix + "CompRatio", 4), colour (s, prefix + "CompColour", 3), voice (s, prefix + "CompVoice", CompVoice::count), getGr (std::move (grSource)), getMakeup (std::move (makeupSource)), hasSc (std::move (sidechainPresent))
    {
        input.setup (*this, s, prefix + "CompInput", "INPUT", 0.0);
        attack.setup (*this, s, prefix + "CompAttack", "ATTACK", 5.0);
        release.setup (*this, s, prefix + "CompRelease", "RELEASE", 200.0);
        output.setup (*this, s, prefix + "CompOutput", "OUTPUT", 0.0);
        mix.setup (*this, s, prefix + "CompMix", "MIX", 100.0);   // parallel blend (phase-exact)
        input.tip ("How hard you hit the compressor. There's no threshold knob: more Input = more compression.");
        output.tip ("Level after the compressor (on top of Auto Makeup, if that's on)");
        attack.tip ("How fast it clamps down on peaks. Slower lets more transient punch through.");
        release.tip ("How fast it lets go after a peak. Short = pumpy and loud, long = smooth.");
        mix.tip ("Parallel compression: blends the uncompressed signal back in. 100% = fully compressed.");
        ratio.tip ("Ratio: how hard it compresses once it's working. The knee gets harder as the ratio goes up; NUKE is a brickwall.");
        colour.tip ("Distortion colour: CLEAN, DIST 2 (2nd harmonic, warm and thick) or DIST 3 (3rd harmonic, edgier)");
        voice.tip ("Compressor circuit. CLASSIC: Glow's original. STRESS: hardware-style. Every ratio has its own knee (very wide at 2:1), "
                   "10:1 is an optical type that lets go slowly after long compression, NUKE releases fast then slow, and the distortion modes mix 2nd and 3rd harmonics.");
        addAndMakeVisible (voice);
        headerExtra = &voice;
        headerExtraW = 180;
        emph.setup (*this, s, prefix + "CompEmph", "DETECTOR 6K");
        emph.button.setTooltip ("Detector emphasis: the compressor reacts more to harsh upper mids (around 6 kHz), so it tames bite and sibilance first");
        ext.setup (*this, s, prefix + "CompExt", "SIDECHAIN");
        ext.button.setTooltip ("Listen to the external sidechain instead of this track: route the kick to Glow's sidechain input and the kick turns this path down. "
                               "INPUT then sets how hard the sidechain hits (your track's own level stays put), and Auto Makeup stands aside.");
        hpf.button.setTooltip ("Detector high-pass: stops kick and bass from pumping the compressor");
        gr.setTooltip ("Gain reduction: how much the compressor is turning things down");
        addAndMakeVisible (ratio);
        addAndMakeVisible (colour);
        hpf.setup (*this, s, prefix + "CompHpf", "DETECTOR HPF");
        autoMakeup.setup (*this, s, prefix + "CompAuto", "AUTO MAKEUP");
        autoMakeup.button.setTooltip ("Automatic makeup gain: measures what the compressor takes away (averaged over ~1.5 s) and gives it back, so the level stays put at any Input setting. Output trims on top.");
        makeupReadout.setJustificationType (juce::Justification::centred);
        makeupReadout.setFont (juce::FontOptions (10.5f));
        makeupReadout.setColour (juce::Label::textColourId, GlowLookAndFeel::textDim);
        addAndMakeVisible (makeupReadout);
        pAuto = s.getRawParameterValue (prefix + "CompAuto");
        for (auto* l : { &ratioLabel, &colourLabel })
        {
            l->setFont (juce::FontOptions (11.0f, juce::Font::bold));
            l->setColour (juce::Label::textColourId, GlowLookAndFeel::textDim);
            addAndMakeVisible (*l);
        }
        ratioLabel.setText ("RATIO", juce::dontSendNotification);
        colourLabel.setText ("DISTORTION", juce::dontSendNotification);
        addAndMakeVisible (gr);
    }

    void refresh() override
    {
        gr.set (getGr ? getGr() : 0.0f);
        const bool sc = ext.button.getToggleState();
        ext.button.setButtonText (sc && ! hasSc() ? "NO SIDECHAIN" : "SIDECHAIN");
        autoMakeup.button.setAlpha (sc ? 0.45f : 1.0f);
        // the makeup AUTO MAKEUP is applying right now (measured from the audio)
        juce::String t;
        if (pAuto->load() > 0.5f)
        {
            const float m = getMakeup ? getMakeup() : 0.0f;
            t = "makeup " + juce::String (m > 0.05f ? "+" : "") + juce::String (std::abs (m) < 0.05f ? 0.0f : m, 1) + " dB";
        }
        if (t != makeupReadout.getText()) makeupReadout.setText (t, juce::dontSendNotification);
    }

protected:
    void layoutContent (juce::Rectangle<int> r) override
    {
        // INPUT / OUTPUT over ATTACK / RELEASE, with MIX on its own at the end of the row
        auto knobs = r.removeFromLeft (r.getWidth() * 3 / 5);
        const int colW = knobs.getWidth() / 3;
        auto mixCol = knobs.removeFromRight (colW);
        auto top = knobs.removeFromTop (knobs.getHeight() / 2).withTrimmedBottom (8);
        input.place (top.removeFromLeft (top.getWidth() / 2).reduced (6, 0));
        output.place (top.reduced (6, 0));
        attack.place (knobs.removeFromLeft (knobs.getWidth() / 2).reduced (6, 0));
        release.place (knobs.reduced (6, 0));
        mix.place (mixCol.withSizeKeepingCentre (mixCol.getWidth(), top.getHeight()).reduced (6, 0));

        r.removeFromLeft (16);
        gr.setBounds (r.removeFromTop (26));
        r.removeFromTop (10);
        ratioLabel.setBounds (r.removeFromTop (16));
        ratio.setBounds (r.removeFromTop (64));
        r.removeFromTop (8);
        colourLabel.setBounds (r.removeFromTop (16));
        colour.setBounds (r.removeFromTop (32));
        r.removeFromTop (10);
        auto row = r.removeFromTop (28);
        hpf.button.setBounds (row.removeFromLeft (140));
        emph.button.setBounds (hpf.button.getBounds().translated (0, 31).withHeight (26));
        row.removeFromLeft (8);
        autoMakeup.button.setBounds (row.removeFromLeft (140));
        ext.button.setBounds (autoMakeup.button.getBounds().translated (148, 0).withWidth (juce::jmin (132, r.getRight() - autoMakeup.button.getRight() - 8)));
        makeupReadout.setBounds (autoMakeup.button.getBounds().translated (0, 30).withHeight (16));
    }

private:
    Knob input, attack, release, output, mix;
    ChoiceButtons ratio, colour, voice;
    ToggleParam hpf, autoMakeup, emph, ext;
    juce::Label makeupReadout;
    std::atomic<float>* pAuto = nullptr;
    juce::Label ratioLabel, colourLabel;
    GrMeter gr;
    std::function<float()> getGr, getMakeup;
    std::function<bool()> hasSc;
};
