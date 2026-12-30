#pragma once
// Το παράθυρο στο Mac. Το ακίνητο μέρος είναι η εικόνα panel.png, τα controls μπαίνουν στις θέσεις του panel.json.
class Panel : public Component, private Timer
{
public:
    explicit Panel (Processor& p) : proc (p)
    {
        const auto layout = json ("panel.json");
        width = (int) layout["width"]; height = (int) layout["height"];
        back = picture ("panel.png");
        for (const auto& c : *layout["cells"].getArray())
        {
            const int spec = proc.find (c["key"].toString()), x = (int) c["x"], y = (int) c["y"];
            const bool bender = c["kind"].toString() == "bender";
            cells.push_back ({ { x - 55, y + 22, 110, 158 }, x, y, spec, -1.0f, bender ? Image() : strip (c["strip"].toString()), bender });
        }
        for (const auto& b : *layout["buttons"].getArray())
        {
            const int w = (int) b["w"], h = (int) b["h"], x = (int) b["x"], y = (int) b["y"];
            const bool led = (bool) b["led"];
            buttons.push_back ({ { x - w / 2, led ? y + 18 : y - h / 2, w, h }, { x - 9, y - 9, 18, 18 }, proc.find (b["key"].toString()), (int) b["value"], led, -1 });
        }
        const auto s = layout["steps"];
        stepsBox = { (int) s[0], (int) s[1], (int) s[2], (int) s[3] };
        setSize (width, height);
        setOpaque (true);
        startTimerHz (60);
    }

    void paint (Graphics& g) override
    {
        g.drawImageAt (back, 0, 0);
        for (const auto& c : cells)
        {
            if (! g.clipRegionIntersects (c.area)) continue;
            const auto& s = proc.specs[(size_t) c.spec];
            const float v = s.param->getValue();
            if (c.bender)
            {
                g.setColour (Colour (0xff0e0e10)); g.fillRoundedRectangle ((float) c.x - 22, (float) c.y + 30, 44, 112, 10);
                g.setColour (Colour (0xff3a3b3e));
                for (int j = 0; j < 13; ++j) g.fillRect (c.x - 17, c.y + 39 + j * 8, 34, 3);
                g.setColour (Colour (0xfff8f6e8)); g.fillRect ((float) c.x - 19, (float) c.y + 84 - (v - 0.5f) * 96.0f, 38.0f, 5.0f);
            }
            else
                g.drawImage (c.strip, c.x - 55, c.y + 24, 110, 124, 0, roundToInt (v * 63.0f) * 124, 110, 124);
            g.setColour (cream); g.setFont (FontOptions (15.0f, Font::bold));
            g.drawFittedText (s.param->getText (v, 16), c.x - 55, c.y + 154, 110, 26, Justification::centred, 1);
        }
        for (const auto& b : buttons)
        {
            const bool on = lit (b);
            if (b.led)
            {
                if (g.clipRegionIntersects (b.lamp))
                {
                    g.setColour (Colour (0xff717171)); g.fillEllipse (b.lamp.toFloat().reduced (2));
                    g.setColour (on ? Colour (0xffff330e) : Colour (0xff4a1c1b)); g.fillEllipse (b.lamp.toFloat().reduced (3.5f));
                }
                g.setColour (Colour (0xff958b78)); g.fillRoundedRectangle (b.area.toFloat().translated (0, 3), 6);
                g.setColour (on ? Colour (0xffe3dac6) : Colour (0xfff7f0db)); g.fillRoundedRectangle (b.area.toFloat().translated (0, on ? 2.0f : 0.0f), 6);
            }
            else
            {
                const bool top = b.area.getY() < 100;
                g.setColour (on ? Colour (top ? 0xff242528 : 0xfff1e4c9) : Colour (top ? 0xffc9cacd : 0xff292a2c));
                g.fillRoundedRectangle (b.area.toFloat(), 5);
                g.setColour (on == top ? cream : Colour (0xff19191c)); g.setFont (FontOptions (top ? 17.0f : 14.0f, Font::bold));
                g.drawText (proc.specs[(size_t) b.spec].options[b.value], b.area, Justification::centred);
            }
        }
        key (g, prevBox, {}); arrow (g, prevBox, -1.0f); key (g, nextBox, {}); arrow (g, nextBox, 1.0f); key (g, initBox, "INIT");
        const auto& pre = proc.specs[(size_t) proc.find ("preset")];
        const int n = roundToInt (pre.value());
        g.setColour (Colour (0xff370e0b)); g.fillRoundedRectangle (nameBox.toFloat(), 8.0f);
        g.setColour (red); g.setFont (FontOptions (34.0f, Font::bold));
        g.drawText (String (n).paddedLeft ('0', 2), nameBox.withTrimmedLeft (22), Justification::centredLeft);
        g.setFont (FontOptions (28.0f, Font::bold));
        g.drawText (pre.param->getCurrentValueAsText(), nameBox.withTrimmedLeft (70), Justification::centred);
        g.setFont (FontOptions (26.0f, Font::bold));
        g.drawText (String (proc.stepsShown.load()).paddedLeft ('0', 2) + " / 100", stepsBox, Justification::centredRight);
        if (g.clipRegionIntersects (scopeBox)) drawScope (g);
    }

    void mouseDown (const MouseEvent& e) override
    {
        drag = -1;
        const auto p = e.getPosition();
        if (prevBox.contains (p)) { step (-1); return; }
        if (nextBox.contains (p)) { step (1); return; }
        if (initBox.contains (p)) { choose ("init", 1); return; }
        for (const auto& b : buttons)
            if (b.area.contains (p) || (b.led && b.lamp.contains (p)))
            {
                auto& s = proc.specs[(size_t) b.spec];
                if (s.key == "arp") choose (s, lit (b) ? 0.0f : (float) b.value);
                else if (s.key == "clock" || s.key == "quality") choose (s, (float) b.value);
                else if (s.key == "rest") choose (s, 1);
                else choose (s, lit (b) ? 0.0f : 1.0f);
                repaint();
                return;
            }
        const auto* c = at (e);
        if (c == nullptr) return;
        drag = c->spec; moved = false;
        dragStart = proc.specs[(size_t) drag].param->getValue();
        proc.specs[(size_t) drag].param->beginChangeGesture();
    }
    void mouseDrag (const MouseEvent& e) override
    {
        if (drag < 0 || std::abs (e.getDistanceFromDragStartY()) < 3) return;
        moved = true;
        proc.specs[(size_t) drag].param->setValueNotifyingHost (jlimit (0.0f, 1.0f, dragStart - (float) e.getDistanceFromDragStartY() / (e.mods.isShiftDown() ? 900.0f : 180.0f)));
    }
    void mouseUp (const MouseEvent&) override
    {
        if (drag < 0) return;
        auto& s = proc.specs[(size_t) drag];
        if (s.key == "pitch") s.param->setValueNotifyingHost (0.5f);       // ο μοχλός γυρίζει στη μέση
        else if (! moved && ! s.options.isEmpty() && s.key != "preset")    // κλικ: επόμενη θέση του διακόπτη
            s.param->setValueNotifyingHost (s.param->convertTo0to1 ((float) ((roundToInt (s.value()) + 1) % s.options.size())));
        s.param->endChangeGesture();
        drag = -1;
    }
    void mouseDoubleClick (const MouseEvent& e) override
    {
        const auto* c = at (e);
        if (c != nullptr && proc.specs[(size_t) c->spec].options.isEmpty())
            proc.specs[(size_t) c->spec].param->setValueNotifyingHost (proc.specs[(size_t) c->spec].param->getDefaultValue());
    }
    void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
    {
        const auto* c = at (e);
        if (c == nullptr || w.deltaY == 0 || c->bender) return;
        auto& s = proc.specs[(size_t) c->spec];
        const float delta = w.isReversed ? -w.deltaY : w.deltaY;
        if (s.options.isEmpty())        // συνεχής: ανάλογα με το πόσο κινήθηκε το δάχτυλο ή η ροδέλα
        {
            choose (s, s.param->convertFrom0to1 (jlimit (0.0f, 1.0f, s.param->getValue() + delta * (e.mods.isShiftDown() ? 0.05f : 0.25f))));
            return;
        }
        if (w.isInertial) return;       // διακόπτης: ένα βήμα κάθε φορά, χωρίς την «ορμή» του trackpad
        if (c->spec != wheelSpec || delta * wheelSum < 0) wheelSum = 0;
        wheelSpec = c->spec;
        wheelSum += delta;
        if (std::abs (wheelSum) < 0.08f) return;
        const float d = (wheelSum > 0 ? 1.0f : -1.0f) / (float) (s.options.size() - 1);
        wheelSum = 0;
        choose (s, s.param->convertFrom0to1 (jlimit (0.0f, 1.0f, s.param->getValue() + d)));
    }

    int width = 1760, height = 970;

private:
    std::map<String, Image> strips;
    Image strip (const String& file)
    {
        auto& i = strips[file];
        if (! i.isValid()) i = picture (file);
        return i;
    }
    struct Cell { Rectangle<int> area; int x, y, spec; float shown; Image strip; bool bender; };
    struct Button { Rectangle<int> area, lamp; int spec, value; bool led; int shown; };
    Processor& proc;
    std::vector<Cell> cells;
    std::vector<Button> buttons;
    Image back;
    Rectangle<int> stepsBox;
    const Colour cream { 0xfffff2d6 }, red { 0xffff5738 };
    const Rectangle<int> prevBox { 560, 23, 50, 44 }, nameBox { 624, 18, 400, 56 }, nextBox { 1038, 23, 50, 44 }, initBox { 1104, 23, 100, 44 }, scopeBox { 1460, 14, 276, 64 };
    int drag = -1, shownSteps = -1, wheelSpec = -1;
    float wheelSum = 0;
    float dragStart = 0;
    bool moved = false, scopeQuiet = false;
    String shownName;

    bool lit (const Button& b) const
    {
        const auto& s = proc.specs[(size_t) b.spec];
        if (s.key == "load") return s.value() > 0.45f;
        return roundToInt (s.value()) == b.value;
    }
    void key (Graphics& g, Rectangle<int> b, const String& label)
    {
        g.setColour (Colour (0xff958b78)); g.fillRoundedRectangle (b.toFloat().translated (0, 3), 6);
        g.setColour (Colour (0xfff1e4c9)); g.fillRoundedRectangle (b.toFloat(), 6);
        g.setColour (Colour (0xff19191c)); g.setFont (FontOptions (21.0f, Font::bold));
        g.drawText (label, b, Justification::centred);
    }
    void arrow (Graphics& g, Rectangle<int> b, float d)
    {
        const auto m = b.getCentre().toFloat();
        Path p;
        p.addTriangle (m.x + d * 9.0f, m.y, m.x - d * 7.0f, m.y - 11.0f, m.x - d * 7.0f, m.y + 11.0f);
        g.setColour (Colour (0xff19191c)); g.fillPath (p);
    }
    void drawScope (Graphics& g)
    {
        const auto frame = scopeBox.toFloat();
        g.setColour (Colour (0xff0b1013)); g.fillRoundedRectangle (frame, 8.0f);
        constexpr int shown = 1024, window = 2048;
        std::array<float, (size_t) window> v {};
        const uint32 w = proc.scopePos.load (std::memory_order_acquire);
        float peak = 0.0f;
        for (int i = 0; i < window; ++i)
        {
            v[(size_t) i] = proc.scope[(w - (uint32) window + (uint32) i) % Processor::scopeSize].load (std::memory_order_relaxed);
            peak = jmax (peak, std::abs (v[(size_t) i]));
        }
        int start = window - shown;
        for (int i = window - shown; i > 0; --i)
            if (v[(size_t) i - 1] <= 0.0f && v[(size_t) i] > 0.0f) { start = i; break; }
        const float gain = 24.0f / jmax (0.1f, peak);
        const auto box = frame.reduced (12.0f, 4.0f);
        Path p;
        for (int i = 0; i < shown; i += 2)
        {
            const float x = box.getX() + box.getWidth() * (float) i / (float) (shown - 1);
            const float y = box.getCentreY() - v[(size_t) (start + i)] * gain;
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (red); g.strokePath (p, PathStrokeType (2.0f));
    }
    void timerCallback() override
    {
        for (auto& c : cells)
        {
            const float v = proc.specs[(size_t) c.spec].param->getValue();
            if (approximatelyEqual (v, c.shown)) continue;
            c.shown = v;
            repaint (c.area);
        }
        for (auto& b : buttons)
            if (const int on = lit (b) ? 1 : 0; on != b.shown) { b.shown = on; repaint (b.area.getUnion (b.lamp).expanded (4)); }
        const String name = proc.specs[(size_t) proc.find ("preset")].param->getCurrentValueAsText();
        if (name != shownName) { shownName = name; repaint (nameBox); }
        if (proc.stepsShown.load() != shownSteps) { shownSteps = proc.stepsShown.load(); repaint (stepsBox); }
        float peak = 0.0f;
        for (const auto& x : proc.scope) peak = jmax (peak, std::abs (x.load (std::memory_order_relaxed)));
        const bool quiet = peak < 1.0e-4f;
        if (! (quiet && scopeQuiet)) repaint (scopeBox);
        scopeQuiet = quiet;
    }
    const Cell* at (const MouseEvent& e) const
    {
        for (const auto& c : cells) if (c.area.contains (e.getPosition())) return &c;
        return nullptr;
    }
    void choose (Spec& s, float v)
    {
        s.param->beginChangeGesture();
        s.param->setValueNotifyingHost (s.param->convertTo0to1 (v));
        s.param->endChangeGesture();
    }
    void choose (const char* k, float v) { choose (proc.specs[(size_t) proc.find (k)], v); }
    void step (int d)        // προηγούμενος / επόμενος ήχος
    {
        auto& s = proc.specs[(size_t) proc.find ("preset")];
        const int count = s.options.size();
        choose (s, (float) ((roundToInt (s.value()) + d + count) % count));
    }
};

class Editor : public AudioProcessorEditor
{
public:
    explicit Editor (Processor& p) : AudioProcessorEditor (p), panel (p)
    {
        addAndMakeVisible (panel);
        setResizable (true, true);
        getConstrainer()->setFixedAspectRatio ((double) panel.width / panel.height);
        setResizeLimits (panel.width / 2, panel.height / 2, panel.width * 3 / 2, panel.height * 3 / 2);
        setSize (panel.width * 3 / 4, panel.height * 3 / 4);
    }
    void resized() override { panel.setTransform (AffineTransform::scale ((float) getWidth() / (float) panel.width)); }
private:
    Panel panel;
};
