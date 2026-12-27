// Views for the chord, bass and loop sections, and the mixer strip
struct ChordView : Component, Timer
{
    Arp& a; TextButton mode[5]; ComboBox filter; Slider knob[7];
    std::atomic<int>* value[7];
    ChordView(Arp& p) : a(p), value { &p.desk.cfCut, &p.desk.cfRes, &p.desk.flange, &p.desk.flRate, &p.desk.chorus, &p.desk.phaser, &p.desk.duck }
    {
        const char* n[] = { "Pad", "Strum: quarters", "Strum: eighths", "Strum: pop", "Off" };
        for (int i = 0; i < 5; ++i)
        {
            mode[i].setButtonText(n[i]); addAndMakeVisible(mode[i]);
            mode[i].onClick = [this, i] { a.chordMode = i; };
        }
        filter.addItemList({ "Filter off", "Low pass", "High pass" }, 1); addAndMakeVisible(filter);
        filter.onChange = [this] { a.desk.cfType = filter.getSelectedItemIndex(); };
        for (int i = 0; i < 7; ++i)
        {
            knob[i].setSliderStyle(Slider::RotaryHorizontalVerticalDrag); knob[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            knob[i].setRange(0, 100, 1); addAndMakeVisible(knob[i]);
            knob[i].getProperties().set("led", (int64) partHue[P_CHORD]);
            knob[i].onValueChange = [this, i] { value[i]->store((int) knob[i].getValue()); };
        }
        startTimerHz(10);
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        for (int i = 0; i < 5; ++i) mode[i].setToggleState(a.chordMode.load() == i, dontSendNotification);
        filter.setSelectedItemIndex(a.desk.cfType.load(), dontSendNotification);
        for (int i = 0; i < 7; ++i) if (!knob[i].isMouseButtonDown()) knob[i].setValue(value[i]->load(), dontSendNotification);
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(20).removeFromTop(36);
        for (auto& b : mode) b.setBounds(r.removeFromLeft(150).reduced(4, 0));
        auto fx = getLocalBounds().reduced(20).removeFromBottom(86);
        filter.setBounds(fx.removeFromLeft(150).withSizeKeepingCentre(140, 32));
        const int w = fx.getWidth() / 7;
        for (auto& k : knob) k.setBounds(fx.removeFromLeft(w).withTrimmedTop(16));
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        const int id = a.shownChord.load() - 1;
        g.setColour(Colour(partHue[P_CHORD])); g.setFont(displayFont(52.0f));
        g.drawText(id < 0 ? String("-") : roots[id / 6] + quals[id % 6], getLocalBounds().withTrimmedTop(60).withTrimmedBottom(130), Justification::centred);
        g.setFont(uiFont(11.0f, true)); g.setColour(dim);
        const char* names[] = { "CUTOFF", "RESONANCE", "FLANGER", "RATE", "CHORUS", "PHASER", "SIDECHAIN" };
        for (int i = 0; i < 7; ++i) g.drawText(names[i], knob[i].getX(), knob[i].getY() - 16, knob[i].getWidth(), 14, Justification::centred);
    }
};

struct BassView : Component, Timer
{
    Arp& a; TextButton follow { "Follow chord" }, lane { "Velocity" }, draw { "Draw" }, cut { "Split" }, rubber { "Erase" }, shorter { "Shorter" }, longer { "Longer" };
    ComboBox style, slide; Slider vol, pan;
    static constexpr int BAR = 68, RULER = 16, TOP = BAR + RULER, LEFT = 46, NROWS = 24, LANE = 70;
    struct Note { int row = 0, art = 0, slide = 0, vel = 100, pan = 64, start = 0, length = 1; };
    struct Snapshot { int bass[STEPS], tie[STEPS], art[STEPS], sl[STEPS], vel[STEPS], pan[STEPS]; } before;
    enum { NONE, CREATE, MOVE, RESIZE, VALUE };
    int tool = 0, drag = NONE, anchor = 0, grab = 0, selected = -1;
    Note moving;
    bool panLane = false;
    BassView(Arp& p) : a(p)
    {
        for (Component* c : std::initializer_list<Component*> { &follow, &lane, &draw, &cut, &rubber, &shorter, &longer, &style, &slide, &vol, &pan }) addAndMakeVisible(c);
        follow.onClick = [this] { a.bassFollow = !a.bassFollow.load(); };
        lane.onClick = [this] { panLane = !panLane; lane.setButtonText(panLane ? "Pan" : "Velocity"); repaint(); };
        draw.onClick = [this] { tool = 0; }; cut.onClick = [this] { tool = 1; }; rubber.onClick = [this] { tool = 2; };
        shorter.onClick = [this] { stretch(-1); }; longer.onClick = [this] { stretch(1); };
        style.addItemList({ "Fingers: alternate", "Middle finger", "Index finger", "Ghost note", "Harmonic", "Percussive right hand",
                            "Tapping", "Slap", "Pop", "Ghost slap", "Percussive left hand" }, 1);
        slide.addItemList({ "No slide", "Slide", "Smooth slide (legato)", "Slide in", "Slide out", "Grace note up", "Grace note down" }, 1);
        style.setSelectedItemIndex(0, dontSendNotification); slide.setSelectedItemIndex(0, dontSendNotification);
        style.onChange = [this] { if (selected >= 0) a.bart[selected] = style.getSelectedItemIndex(); };
        slide.onChange = [this] { if (selected >= 0) a.bslide[selected] = slide.getSelectedItemIndex(); };
        for (auto* s : { &vol, &pan })
        {
            s->setSliderStyle(Slider::LinearHorizontal); s->setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            s->setColour(Slider::thumbColourId, Colour(partHue[P_BASS]));
        }
        vol.setRange(0, 100, 1); pan.setRange(-100, 100, 1); vol.setDoubleClickReturnValue(true, 80); pan.setDoubleClickReturnValue(true, 0);
        vol.onValueChange = [this] { a.pVol[P_BASS] = (int) vol.getValue(); };
        pan.onValueChange = [this] { a.desk.knob[P_BASS][K_PAN] = (int) pan.getValue(); };
        startTimerHz(30);
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        follow.setToggleState(a.bassFollow.load(), dontSendNotification);
        draw.setToggleState(tool == 0, dontSendNotification); cut.setToggleState(tool == 1, dontSendNotification); rubber.setToggleState(tool == 2, dontSendNotification);
        if (!vol.isMouseButtonDown()) vol.setValue(a.pVol[P_BASS].load(), dontSendNotification);
        if (!pan.isMouseButtonDown()) pan.setValue(a.desk.knob[P_BASS][K_PAN].load(), dontSendNotification);
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().removeFromTop(34).reduced(4, 4);
        follow.setBounds(r.removeFromLeft(110)); r.removeFromLeft(10);
        style.setBounds(r.removeFromLeft(200)); r.removeFromLeft(8);
        slide.setBounds(r.removeFromLeft(200)); r.removeFromLeft(40);
        const int w = jmax(60, (r.getWidth() - 46) / 2);
        vol.setBounds(r.removeFromLeft(w)); r.removeFromLeft(46);
        pan.setBounds(r.removeFromLeft(w));
        auto t = getLocalBounds().withTrimmedTop(34).removeFromTop(34).reduced(4, 4);
        for (auto* b : { &draw, &cut, &rubber }) { b->setBounds(t.removeFromLeft(74)); t.removeFromLeft(4); }
        t.removeFromLeft(20);
        for (auto* b : { &shorter, &longer, &lane }) { b->setBounds(t.removeFromLeft(86)); t.removeFromLeft(4); }
    }
    // ---- grid: same timing as playback, so quantize and MIDI grids show
    int length() const { return jmax(1, a.get("length")); }
    double timeOf(int k) const { return a.stepStart(k, speedLen[a.get("speed")], 0.0); }
    float xOf(int k) const { return LEFT + (float) ((getWidth() - LEFT) * (timeOf(k) - timeOf(0)) / jmax(0.001, timeOf(length()) - timeOf(0))); }
    float ch() const { return (getHeight() - TOP - LANE) / (float) NROWS; }
    int stepAt(int x) const { int k = 0; while (k + 1 < length() && xOf(k + 1) <= x) ++k; return k; }
    int rowAt(int y) const { return jlimit(0, NROWS - 1, NROWS - 1 - (int) ((y - TOP) / ch())); }
    // ---- notes are stored per step
    int startOf(int s) const { while (s > 0 && a.btie[s].load()) --s; return s; }
    int lengthOf(int s) const { int n = 1; while (s + n < STEPS && a.bass[s + n].load() && a.btie[s + n].load()) ++n; return n; }
    Note read(int s) const { return { a.bass[s].load() - 1, a.bart[s].load(), a.bslide[s].load(), a.bvel[s].load(), a.bpan[s].load(), s, lengthOf(s) }; }
    void clearStep(int s) { a.bass[s] = 0; a.btie[s] = 0; a.bart[s] = 0; a.bslide[s] = 0; a.bvel[s] = 100; a.bpan[s] = 64; }
    void removeNote(int s) { for (int k = lengthOf(s) - 1; k >= 0; --k) clearStep(s + k); }
    void write(Note n)   // one voice: whatever it covers is replaced
    {
        n.start = jlimit(0, length() - 1, n.start); n.length = jlimit(1, length() - n.start, n.length);
        for (int k = 0; k < n.length; ++k)
        {
            const int s = n.start + k;
            clearStep(s);
            a.bass[s] = n.row + 1; a.btie[s] = k > 0 ? 1 : 0;
        }
        for (int s = n.start + n.length; s < STEPS && a.btie[s].load(); ++s) clearStep(s);   // tail of a covered note
        a.bart[n.start] = n.art; a.bslide[n.start] = n.slide; a.bvel[n.start] = n.vel; a.bpan[n.start] = n.pan;
        selected = n.start;
    }
    void stretch(int by)
    {
        if (selected < 0 || a.bass[selected].load() == 0) return;
        auto n = read(selected);
        n.length = jmax(1, n.length + by);
        removeNote(n.start); write(n); repaint();
    }
    void keep() { for (int i = 0; i < STEPS; ++i) { before.bass[i] = a.bass[i]; before.tie[i] = a.btie[i]; before.art[i] = a.bart[i]; before.sl[i] = a.bslide[i]; before.vel[i] = a.bvel[i]; before.pan[i] = a.bpan[i]; } }
    void restore() { for (int i = 0; i < STEPS; ++i) { a.bass[i] = before.bass[i]; a.btie[i] = before.tie[i]; a.bart[i] = before.art[i]; a.bslide[i] = before.sl[i]; a.bvel[i] = before.vel[i]; a.bpan[i] = before.pan[i]; } }
    void show(int s)
    {
        selected = s;
        style.setSelectedItemIndex(a.bart[s].load(), dontSendNotification); slide.setSelectedItemIndex(a.bslide[s].load(), dontSendNotification);
    }
    // the note under the pointer, or -1
    int noteUnder(Point<int> p) const
    {
        const int s = stepAt(p.x);
        return a.bass[s].load() == rowAt(p.y) + 1 ? startOf(s) : -1;
    }
    bool onEdge(int start, int x) const { return x > xOf(start + lengthOf(start)) - jmin(8.0f, (xOf(start + 1) - xOf(start)) * 0.35f); }
    void mouseMove(const MouseEvent& e) override
    {
        const int s = e.x >= LEFT && e.y >= TOP && e.y < getHeight() - LANE ? noteUnder(e.getPosition()) : -1;
        setMouseCursor(tool != 0 || s < 0 ? MouseCursor::NormalCursor : onEdge(s, e.x) ? MouseCursor::LeftRightResizeCursor : MouseCursor::DraggingHandCursor);
    }
    void setLane(const MouseEvent& e)
    {
        const int s = startOf(stepAt(e.x));
        if (a.bass[s].load() == 0) return;
        const float v = jlimit(0.0f, 1.0f, (getHeight() - e.y) / (float) (LANE - 8));
        if (panLane) a.bpan[s] = roundToInt(v * 127); else a.bvel[s] = jmax(1, roundToInt(v * 127));
        repaint();
    }
    void mouseDown(const MouseEvent& e) override
    {
        drag = NONE;
        if (e.x < LEFT || e.y < TOP) return;
        if (e.y >= getHeight() - LANE) { drag = VALUE; setLane(e); return; }
        const int s = stepAt(e.x), hit = noteUnder(e.getPosition());
        if (tool == 2 || e.mods.isPopupMenu() || e.getNumberOfClicks() > 1)
        {
            if (hit >= 0) { removeNote(hit); if (selected == hit) selected = -1; }
            return;
        }
        if (tool == 1)   // cut a long note in two at the clicked step
        {
            if (hit >= 0 && s > hit) { a.btie[s] = 0; a.bart[s] = a.bart[hit].load(); a.bvel[s] = a.bvel[hit].load(); a.bpan[s] = a.bpan[hit].load(); a.bslide[s] = 0; show(s); }
            return;
        }
        keep();
        if (hit >= 0)
        {
            show(hit); moving = read(hit); grab = s - hit;
            drag = onEdge(hit, e.x) ? RESIZE : MOVE;
            return;
        }
        drag = CREATE; anchor = s;
        write({ rowAt(e.y), style.getSelectedItemIndex(), slide.getSelectedItemIndex(), 100, 64, s, 1 });
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (drag == VALUE) { if (e.x >= LEFT) setLane(e); return; }
        if (drag == NONE) return;
        const int s = stepAt(jmax((int) LEFT, e.x));
        restore();
        if (drag == CREATE) write({ rowAt((int) (TOP + (NROWS - 1 - rowAt(e.getMouseDownY())) * ch() + 1)), style.getSelectedItemIndex(), slide.getSelectedItemIndex(), 100, 64,
                                    jmin(s, anchor), std::abs(s - anchor) + 1 });
        else
        {
            auto n = moving;
            removeNote(moving.start);
            if (drag == RESIZE) n.length = jmax(1, s - n.start + 1);
            else { n.start = jlimit(0, jmax(0, length() - n.length), s - grab); n.row = rowAt(e.y); }
            write(n);
        }
        repaint();
    }
    void mouseUp(const MouseEvent&) override { drag = NONE; }
    void paint(Graphics& g) override
    {
        g.fillAll(bg);
        const int n = length(), now = a.playStep.load(), bottom = getHeight() - LANE, m = a.get("meter");
        const Colour hue(partHue[P_BASS]);
        const double beat = 4.0 / meterDen[m], bar = beat * meterNum[m];
        auto onLine = [](double t, double unit) { return std::abs(t / unit - std::round(t / unit)) < 0.001; };
        g.setColour(dim); g.setFont(uiFont(10.0f, true));
        g.drawText("VOL", vol.getX() - 34, vol.getY(), 32, vol.getHeight(), Justification::centredRight);
        g.drawText("PAN", pan.getX() - 34, pan.getY(), 32, pan.getHeight(), Justification::centredRight);
        for (int r = 0; r < NROWS; ++r)
        {
            const float y = TOP + (NROWS - 1 - r) * ch();
            g.setColour(String("010100101010")[r % 12] == '1' ? panel.darker(0.5f) : panel);
            g.fillRect((float) LEFT, y, (float) (getWidth() - LEFT), ch() - 1);
            g.setColour(text); g.setFont(uiFont(10.0f));
            g.drawText(roots[r % 12] + String(1 + r / 12), 0, (int) y, LEFT - 6, (int) ch(), Justification::centredRight);
        }
        g.setColour(panel); g.fillRect(LEFT, bottom + 4, getWidth() - LEFT, LANE - 4);
        g.setColour(dim); g.setFont(uiFont(10.0f, true)); g.drawText(panLane ? "PAN" : "VEL", 0, bottom, LEFT - 6, LANE, Justification::centredRight);
        for (int s = 0; s < n; ++s)
        {
            const float x = xOf(s);
            const double at = timeOf(s);
            const bool isBar = onLine(at, bar), isBeat = onLine(at, beat);
            if (s == now) { g.setColour(hue.withAlpha(0.18f)); g.fillRect(x, (float) TOP, xOf(s + 1) - x, (float) (getHeight() - TOP)); }
            g.setColour(isBar ? Colours::white.withAlpha(0.55f) : isBeat ? Colours::white.withAlpha(0.28f) : Colours::white.withAlpha(0.12f));
            g.fillRect(x, (float) (isBar ? BAR : TOP), isBar ? 1.5f : 1.0f, (float) (getHeight() - (isBar ? BAR : TOP)));
            if (isBar) { g.setColour(text); g.setFont(uiFont(10.0f, true)); g.drawText(String((int) std::round(at / bar) + 1), (int) x + 4, BAR, 30, RULER, Justification::centredLeft); }
        }
        const char* mark[] = { "", "M", "I", "GH", "HA", "PR", "TAP", "SL", "POP", "GS", "PL" };
        const char* arrow[] = { "", " /", " ~", " <", " >", " +", " -" };
        for (int s = 0; s < n; ++s)
        {
            const int b = a.bass[s].load();
            if (b <= 0 || a.btie[s].load()) continue;
            const float x = xOf(s);
            const Rectangle<float> note(x + 1.5f, TOP + (NROWS - b) * ch() + 1, xOf(jmin(n, s + lengthOf(s))) - x - 3, ch() - 3);
            g.setColour(hue.withMultipliedBrightness(0.5f + 0.5f * a.bvel[s].load() / 127.0f)); g.fillRoundedRectangle(note, 2.0f);
            if (s == selected) { g.setColour(Colours::white); g.drawRoundedRectangle(note, 2.0f, 1.5f); }
            g.setColour(Colours::black); g.fillRect(note.getRight() - 4, note.getY() + 2, 1.5f, note.getHeight() - 4);   // stretch handle
            g.setFont(uiFont(9.0f, true));
            g.drawText(String(mark[jlimit(0, 10, a.bart[s].load())]) + arrow[jlimit(0, 6, a.bslide[s].load())], note.toNearestInt().reduced(2, 0), Justification::centredLeft);
            g.setColour(hue);
            if (panLane)
            {
                const float mid = bottom + 4 + (LANE - 4) * 0.5f, off = (a.bpan[s].load() - 64) / 64.0f * (LANE - 10) * 0.5f;
                g.fillRect(x + 3, jmin(mid, mid - off), 5.0f, jmax(2.0f, std::abs(off)));
            }
            else
            {
                const float h = a.bvel[s].load() / 127.0f * (LANE - 8);
                g.fillRect(x + 3, getHeight() - h, 5.0f, h);
            }
        }
    }
};

// keyboard split for live lead playing
struct SoloView : Component, Timer
{
    static constexpr int LOW = 24, HIGH = 108;   // seven octaves
    Arp& a; TextButton on, learn; ComboBox at;
    TextButton pick[LEADS], load[LEADS], open[LEADS], remove[LEADS];
    ComboBox sound[LEADS]; Slider vol[LEADS];
    std::function<void(int)> onLoad, onOpen;
    SoloView(Arp& p) : a(p)
    {
        addAndMakeVisible(on); addAndMakeVisible(learn); addAndMakeVisible(at);
        for (int n = LOW; n <= HIGH; ++n) at.addItem(MidiMessage::getMidiNoteName(n, true, true, 3), n);
        on.onClick = [this] { a.splitOn = !a.splitOn.load(); timerCallback(); };
        learn.onClick = [this] { a.splitLearn = !a.splitLearn.load(); timerCallback(); };
        at.onChange = [this] { if (at.getSelectedId() > 0) a.splitNote = at.getSelectedId(); };
        for (int i = 0; i < LEADS; ++i)
        {
            for (Component* c : std::initializer_list<Component*> { &pick[i], &sound[i], &load[i], &open[i], &remove[i], &vol[i] }) addAndMakeVisible(c);
            pick[i].setButtonText("SOUND " + String(i + 1)); open[i].setButtonText("Open"); remove[i].setButtonText("Remove");
            for (int k = 0; k < LEADS; ++k) sound[i].addItem(leadSoundName[k], k + 1);
            vol[i].setSliderStyle(Slider::LinearHorizontal); vol[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0); vol[i].setRange(0, 100, 1);
            vol[i].setColour(Slider::thumbColourId, Colour(partHue[P_SOLO]));
            pick[i].onClick = [this, i] { a.leadSlot = i; };
            sound[i].onChange = [this, i] { a.leadSound[i] = sound[i].getSelectedItemIndex(); };
            vol[i].onValueChange = [this, i] { a.leadVol[i] = (int) vol[i].getValue(); };
            load[i].onClick = [this, i] { if (onLoad) onLoad(i); };
            open[i].onClick = [this, i] { if (onOpen) onOpen(i); };
            remove[i].onClick = [this, i] { a.removeInstrument(Arp::leadHost(i)); };
        }
        startTimerHz(30);
    }
    void timerCallback() override
    {
        for (int i = 0; i < LEADS; ++i)
        {
            auto* inst = a.host[Arp::leadHost(i)].inst.get();
            pick[i].setToggleState(a.leadSlot.load() == i, dontSendNotification);
            sound[i].setSelectedItemIndex(a.leadSound[i].load(), dontSendNotification); sound[i].setEnabled(inst == nullptr);
            load[i].setButtonText(inst != nullptr ? "VST: " + inst->getName() : String("Load VST..."));
            open[i].setEnabled(inst != nullptr); remove[i].setEnabled(inst != nullptr);
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(a.leadVol[i].load(), dontSendNotification);
        }
        on.setButtonText(a.splitOn.load() ? "Split: ON" : "Split: OFF"); on.setToggleState(a.splitOn.load(), dontSendNotification);
        learn.setButtonText(a.splitLearn.load() ? "Press a key..." : "Set split from keyboard"); learn.setToggleState(a.splitLearn.load(), dontSendNotification);
        at.setSelectedId(a.splitNote.load(), dontSendNotification);
        if (isVisible()) repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(20).withTrimmedTop(-8).removeFromTop(32);
        on.setBounds(r.removeFromLeft(130)); r.removeFromLeft(10);
        at.setBounds(r.removeFromLeft(110)); r.removeFromLeft(10);
        learn.setBounds(r.removeFromLeft(210));
        const int h = jmin(40, (getHeight() - 196) / LEADS);
        for (int i = 0; i < LEADS; ++i)
        {
            auto row = Rectangle<int>(20, 190 + i * h, getWidth() - 40, h - 4);
            pick[i].setBounds(row.removeFromLeft(110)); row.removeFromLeft(8);
            sound[i].setBounds(row.removeFromLeft(160)); row.removeFromLeft(8);
            load[i].setBounds(row.removeFromLeft(250)); row.removeFromLeft(8);
            open[i].setBounds(row.removeFromLeft(80)); row.removeFromLeft(8);
            remove[i].setBounds(row.removeFromLeft(80)); row.removeFromLeft(16);
            vol[i].setBounds(row);
        }
    }
    Rectangle<float> keys() const { return getLocalBounds().toFloat().reduced(20).withTrimmedTop(52).withHeight(88); }
    static bool black(int n) { return String("010100101010")[n % 12] == '1'; }
    static int whitesBelow(int n) { int c = 0; for (int k = LOW; k < n; ++k) if (!black(k)) ++c; return c; }
    Rectangle<float> keyRect(int n) const
    {
        const auto k = keys();
        const float w = k.getWidth() / (float) whitesBelow(HIGH + 1);
        const float x = k.getX() + whitesBelow(n) * w;
        return black(n) ? Rectangle<float>(x - w * 0.32f, k.getY(), w * 0.64f, k.getHeight() * 0.62f) : Rectangle<float>(x, k.getY(), w - 1, k.getHeight());
    }
    void mouseDown(const MouseEvent& e) override
    {
        for (int pass = 0; pass < 2; ++pass)   // black keys lie on top
            for (int n = LOW; n <= HIGH; ++n)
                if (black(n) == (pass == 0) && keyRect(n).contains(e.position)) { a.splitNote = n; a.splitOn = true; timerCallback(); return; }
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        const int split = a.splitNote.load();
        const bool active = a.splitOn.load();
        const Colour left(partHue[P_CHORD]), right(partHue[P_SOLO]);
        for (int pass = 0; pass < 2; ++pass)
            for (int n = LOW; n <= HIGH; ++n)
            {
                if (black(n) != (pass == 1)) continue;
                const Colour zone = active && n >= split ? right : left;
                Colour c = black(n) ? zone.withMultipliedBrightness(0.28f) : zone.withMultipliedSaturation(0.45f).withMultipliedBrightness(0.85f);
                if (a.soloLit[n].load()) c = Colours::white;
                g.setColour(c); g.fillRoundedRectangle(keyRect(n), 2.0f);
                if (n % 12 == 0) { g.setColour(Colours::black); g.setFont(uiFont(9.0f, true)); g.drawText("C" + String(n / 12 - 2), keyRect(n).withTrimmedTop(62).toNearestInt(), Justification::centred); }
            }
        const auto k = keys();
        g.setFont(uiFont(13.0f, true));
        g.setColour(left); g.drawText("CHORDS / ACCOMPANIMENT", k.withY(k.getBottom() + 4).withHeight(20).toNearestInt(), Justification::centredLeft);
        if (active)
        {
            g.setColour(right); g.drawText("LEAD", k.withY(k.getBottom() + 4).withHeight(20).toNearestInt(), Justification::centredRight);
            const float x = keyRect(split).getX();
            g.setColour(Colours::white); g.fillRect(x - 1, k.getY() - 6, 2.0f, k.getHeight() + 12);
        }
    }
};

struct LoopView : Component, Timer
{
    Arp& a; TextButton load { "Import WAV / MP3" }, remove { "Remove" }; ComboBox beats;
    std::unique_ptr<FileChooser> chooser;
    String error;
    LoopView(Arp& p) : a(p)
    {
        addAndMakeVisible(load); addAndMakeVisible(remove); addAndMakeVisible(beats);
        for (int n : { 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 128 }) beats.addItem(String(n) + " beats", n);
        beats.onChange = [this] { if (beats.getSelectedId() > 0) a.curLoop().beats = beats.getSelectedId(); };
        remove.onClick = [this] { a.curLoop().clear(); repaint(); };
        load.onClick = [this]
        {
            chooser = std::make_unique<FileChooser>("Import loop", File(), "*.wav;*.mp3");
            chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (f == File()) return;
                error = a.curLoop().load(f) ? String() : String("Could not read this file (WAV or MP3, up to 2 minutes).");
                repaint();
            });
        };
        startTimerHz(10);
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        const int n = a.curLoop().beats.load();
        if (beats.indexOfItemId(n) < 0) beats.addItem(String(n) + " beats", n);
        beats.setSelectedId(n, dontSendNotification);
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(16).removeFromTop(32);
        load.setBounds(r.removeFromLeft(170)); r.removeFromLeft(8);
        remove.setBounds(r.removeFromLeft(90)); r.removeFromLeft(8);
        beats.setBounds(r.removeFromLeft(130));
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        auto area = getLocalBounds().reduced(16).withTrimmedTop(70);
        g.setColour(text); g.setFont(uiFont(13.0f));
        auto& loop = a.curLoop();
        const char* scenes[] = { "INTRO", "VAR 1", "VAR 2", "VAR 3", "VAR 4", "FILL 1", "FILL 2", "FILL 3", "FILL 4", "ENDING" };
        g.drawText("Loop of " + String(scenes[a.scene.load()]) + "  -  drag a WAV or MP3 file here",
                   getLocalBounds().reduced(16).withTrimmedTop(40).withHeight(22), Justification::centredLeft);
        const auto& b = loop.source;
        if (error.isNotEmpty() || b.getNumSamples() == 0)
        {
            g.drawText(error.isNotEmpty() ? error : loop.path.isNotEmpty() ? "File not found: " + loop.path : String("No loop loaded"),
                       area, Justification::centred);
            return;
        }
        const double original = loop.beats.load() * 60.0 * loop.sourceRate / b.getNumSamples();
        g.drawText(File(loop.path).getFileName() + "   |   loop " + String(original, 1) + " BPM  ->  project "
                   + String(a.bpmNow.load(), 1) + " BPM", area.removeFromTop(24), Justification::centredLeft);
        g.setColour(noteCol);
        const int w = area.getWidth(), per = jmax(1, b.getNumSamples() / jmax(1, w));
        for (int x = 0; x < w && x * per < b.getNumSamples(); ++x)
        {
            const float m = jmin(1.0f, b.getMagnitude(x * per, jmin(per, b.getNumSamples() - x * per)));
            g.fillRect((float) (area.getX() + x), area.getCentreY() - m * area.getHeight() * 0.45f, 1.0f, jmax(1.0f, m * area.getHeight() * 0.9f));
        }
    }
};

struct Mixer : Component, Timer
{
    Arp& a;
    TextButton name[PARTS], m[PARTS], s[PARTS], syn[PARTS];
    Slider vol[PARTS];
    std::function<void(int)> onSelect;
    Mixer(Arp& p) : a(p)
    {
        for (int i = 0; i < PARTS; ++i)
        {
            name[i].setButtonText(partName[i]); m[i].setButtonText("M"); s[i].setButtonText("S"); syn[i].setButtonText("SYN");
            for (auto* b : { &name[i], &m[i], &s[i], &syn[i] }) addAndMakeVisible(b);
            syn[i].setVisible(i != P_LOOP);
            syn[i].setTooltip("On: built-in sound. Off: hosted instrument / MIDI out.");
            name[i].onClick = [this, i] { if (onSelect) onSelect(i); };
            m[i].onClick = [this, i] { a.pMute[i] = !a.pMute[i].load(); };
            s[i].onClick = [this, i] { a.pSolo[i] = !a.pSolo[i].load(); };
            syn[i].onClick = [this, i] { a.pSynth[i] = !a.pSynth[i].load(); };
            vol[i].setSliderStyle(Slider::LinearHorizontal); vol[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            vol[i].setRange(0, 100, 1); addAndMakeVisible(vol[i]);
            vol[i].onValueChange = [this, i] { a.pVol[i] = (int) vol[i].getValue(); };
            vol[i].onDragStart = [this, i] { if (a.mapMode) a.mixLearn = i; };
        }
        startTimerHz(10); timerCallback();
    }
    void timerCallback() override
    {
        for (int i = 0; i < PARTS; ++i)
        {
            name[i].setToggleState(a.get("section") == i, dontSendNotification);
            const int cc = a.mixMap[i].load();
            name[i].setButtonText(!a.mapMode ? String(partName[i]) : a.mixLearn.load() == i ? String(partName[i]) + " ..." : cc < 0 ? String(partName[i]) : "CC" + String(cc));
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(a.pVol[i].load(), dontSendNotification);
            m[i].setToggleState(a.pMute[i].load(), dontSendNotification);
            s[i].setToggleState(a.pSolo[i].load(), dontSendNotification);
            syn[i].setToggleState(a.pSynth[i].load(), dontSendNotification);
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(a.pVol[i].load(), dontSendNotification);
        }
    }
    void resized() override
    {
        const int w = getWidth() / PARTS;
        for (int i = 0; i < PARTS; ++i)
        {
            Rectangle<int> c(i * w, 0, w - 6, getHeight());
            auto top = c.removeFromTop(30);
            syn[i].setBounds(top.removeFromRight(40)); s[i].setBounds(top.removeFromRight(28)); m[i].setBounds(top.removeFromRight(28));
            name[i].setBounds(top);
            vol[i].setBounds(c);
        }
    }
};
