// UI test hooks (see TestUiHooks.h). Nothing here runs in a normal session.

#include "DockableWindow.h"
#include "TestUiHooks.h"

#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstring>

#if JUCE_MAC
#include <objc/message.h>
#include <objc/runtime.h>
#endif

bool uiTestHooksRequested()
{
    const char* v = std::getenv("REABEAT_TEST_API");
    return v && std::strcmp(v, "1") == 0;
}

// Read access to the private widgets of MainComponent (declared as a friend)
struct UiTestAccess
{
    using MC = MainComponent;

    static MC* content()
    {
        auto* win = getReaBeatWindow();
        return win && win->getHwnd() ? win->getContent() : nullptr;
    }

    // Physical client pixels per unit of the peer's coordinate space. Points on
    // macOS (SWELL client sizes are points as well), DPI scale elsewhere.
    static float platformScale(const juce::ComponentPeer& peer)
    {
#if JUCE_MAC
        juce::ignoreUnused(peer);
        return 1.0f;
#else
        const auto s = static_cast<float>(peer.getPlatformScaleFactor());
        return s > 0 ? s : 1.0f;
#endif
    }

    // Where a control is PAINTED, in physical client pixels: its position in the
    // top-level component times the UI scale times the platform scale. This does
    // not go through JUCE's hit-test mapping - the test compares the two.
    static juce::Rectangle<float> painted(MC& mc, const juce::Component& c)
    {
        auto r = c.getLocalBounds().toFloat();
        for (const juce::Component* p = &c; p != nullptr && p != &mc; p = p->getParentComponent())
            r += p->getPosition().toFloat();
        float s = mc.getUiScale();
        if (auto* peer = mc.getPeer()) s *= platformScale(*peer);
        return r * s;
    }

    static juce::String rect(const juce::Rectangle<float>& r)
    {
        return juce::String(r.getX(), 1) + "," + juce::String(r.getY(), 1) + ","
             + juce::String(r.getWidth(), 1) + "," + juce::String(r.getHeight(), 1);
    }

    static juce::String control(MC& mc, const juce::Component& c)
    {
        return c.isShowing() && !c.getBounds().isEmpty() ? rect(painted(mc, c)) : juce::String("-");
    }

    // The ids the tests use. A test never depends on a position or a label text.
    struct Control { const char* id; const juce::Component* component; };
    static std::vector<Control> controls(MC& mc)
    {
        return {
            {"title", &mc.titleLabel}, {"version", &mc.versionLabel}, {"options", &mc.optionsButton},
            {"support", &mc.supportButton}, {"sourceRect", &mc.sourceLabel}, {"detect", &mc.detectButton},
            {"progress", mc.progressBar.get()}, {"progressRect", &mc.progressLabel},
            {"emptyError", &mc.emptyErrorLabel}, {"empty", &mc.emptyLabel},
            {"wave", &mc.waveformView}, {"help", &mc.helpLabel}, {"gaps", &mc.gapLabel},
            {"bpmLabel", &mc.bpmLabel}, {"half", &mc.bpmHalfBtn}, {"bpm", &mc.bpmEditor},
            {"double", &mc.bpmDoubleBtn}, {"setsession", &mc.setSessionTempoBtn},
            {"metronome", &mc.metronomeBtn}, {"timesig", &mc.timeSigCombo},
            {"beatCount", &mc.beatCountLabel}, {"confidence", &mc.confidenceLabel}, {"bpmHint", &mc.bpmHintLabel},
            {"match", &mc.matchTempoRadio}, {"matchLabel", &mc.matchRefLabel}, {"matchref", &mc.matchRefCombo},
            {"targetLabel", &mc.targetBpmLabel}, {"target", &mc.targetBpmEditor},
            {"align", &mc.alignCheckbox}, {"refNote", &mc.refNoteLabel},
            {"tempomap", &mc.tempoMapRadio}, {"tempoLabel", &mc.tempoModeLabel}, {"tempomode", &mc.tempoMapModeCombo},
            {"midiLabel", &mc.midiLabel}, {"midi", &mc.midiCombo},
            {"stretch", &mc.stretchRadio}, {"densityLabel", &mc.markerModeLabel}, {"density", &mc.markerModeCombo},
            {"quantizeLabel", &mc.quantizeLabel}, {"quantize", &mc.quantizeCombo},
            {"strengthLabel", &mc.strengthLabel}, {"strength", &mc.strengthSlider},
            {"qualityLabel", &mc.stretchQualityLabel}, {"quality", &mc.stretchQualityCombo},
            {"click", &mc.clickTrackRadio}, {"hint", &mc.hintLabel},
            {"apply", &mc.applyButton}, {"statusRect", &mc.statusLabel},
        };
    }

    static juce::String nameOf(MC& mc, const juce::Component* c)
    {
        if (c == &mc.viewport_.getVerticalScrollBar()) return "scrollbar";
        const auto known = controls(mc);
        for (; c != nullptr && c != &mc; c = c->getParentComponent())
            for (auto& k : known)
                if (k.component == c) return k.id;
        return c == nullptr ? "none" : "background";
    }

    // Part of a control that is really on screen, "-" when it is scrolled away
    static juce::String visiblePart(MC& mc, const juce::Component& c)
    {
        if (!c.isShowing()) return "-";
        auto r = painted(mc, c);
        for (auto* p = c.getParentComponent(); p != nullptr; p = p->getParentComponent())
            r = r.getIntersection(painted(mc, *p));
        return r.isEmpty() ? juce::String("-") : rect(r);
    }

    // For comparing: no spaces, and ligatures (one glyph for "fi") on both sides
    static juce::String letters(const juce::String& s)
    {
        return s.removeCharacters(" \t\r\n").replace("ff", "f").replace("fi", "f").replace("fl", "f");
    }

    // Would this text be cut, or squeezed more than its label allows? Asks JUCE
    // to set it into the same box as when painting, and reads back the letters.
    static bool fits(const juce::String& text, const juce::Font& font, juce::Rectangle<int> box, float minScale)
    {
        const int lines = std::max(1, static_cast<int>(static_cast<float>(box.getHeight()) / font.getHeight()));
        if (lines == 1)
            return juce::GlyphArrangement::getStringWidth(font, text.trimEnd()) * (minScale > 0 ? minScale : 1.0f)
                   <= static_cast<float>(box.getWidth()) + 0.5f && static_cast<float>(box.getHeight()) + 1.5f >= font.getHeight();
        juce::GlyphArrangement ga;
        ga.addFittedText(font, text, 0, 0, static_cast<float>(box.getWidth()), static_cast<float>(box.getHeight()),
                         juce::Justification::topLeft, lines, minScale);
        juce::String set;
        for (auto& glyph : ga) set << juce::String::charToString(glyph.getCharacter());
        return letters(set) == letters(text)
            && ga.getBoundingBox(0, -1, false).getHeight() <= static_cast<float>(box.getHeight()) + 1.5f;
    }

    static bool textFits(MC& mc, const juce::Component& c)
    {
        auto labelFits = [](const juce::Label& l)
        {
            return l.getText().isEmpty()
                || fits(l.getText(), l.getFont(), l.getBorderSize().subtractedFrom(l.getLocalBounds()), l.getMinimumHorizontalScale());
        };
        if (auto* label = dynamic_cast<const juce::Label*>(&c)) return labelFits(*label);
        if (auto* b = dynamic_cast<const juce::TextButton*>(&c))
            return fits(b->getButtonText(), mc.lookAndFeel_.getTextButtonFont(const_cast<juce::TextButton&>(*b), b->getHeight()),
                        b->getLocalBounds().reduced(4, 0), 1.0f);
        if (auto* t = dynamic_cast<const juce::ToggleButton*>(&c))
            return fits(t->getButtonText(), juce::FontOptions(15.0f), t->getLocalBounds().withTrimmedLeft(24), 1.0f);
        if (auto* e = dynamic_cast<const juce::TextEditor*>(&c))
            return fits(e->getText(), e->getFont(), e->getLocalBounds().reduced(2), 1.0f);
        for (auto* child : c.getChildren())  // the text part of a list or a slider
            if (auto* label = dynamic_cast<const juce::Label*>(child); label && !labelFits(*label)) return false;
        return true;
    }

    // Entries of a list, "|" between them, "(off)" after a disabled one
    static juce::String entries(const juce::ComboBox& combo)
    {
        juce::String s;
        for (int i = 0; i < combo.getNumItems(); ++i)
            s << (i ? "|" : "") << combo.getItemText(i) << (combo.isItemEnabled(combo.getItemId(i)) ? "" : " (off)");
        return s;
    }

    static juce::String part(MC& mc, bool markers)
    {
        const auto r = mc.waveformView.switchPart(markers);
        if (r.isEmpty() || !mc.waveformView.isShowing()) return "-";
        const float scale = painted(mc, mc.waveformView).getWidth() / static_cast<float>(mc.waveformView.getWidth());
        return rect(r.toFloat() * scale + painted(mc, mc.waveformView).getPosition());
    }

#if JUCE_MAC
    static void* send(void* obj, const char* sel)
    { return obj ? reinterpret_cast<void* (*)(void*, SEL)>(objc_msgSend)(obj, sel_registerName(sel)) : nullptr; }
    static double number(void* obj, const char* sel)
    { return obj ? reinterpret_cast<double (*)(void*, SEL)>(objc_msgSend)(obj, sel_registerName(sel)) : 0.0; }
#endif

    // The display the window is on: "x,y,w,h" (y down) in the units of "popups",
    // and pixels per point as the window and the layer JUCE draws to have them
    static void display(juce::StringPairArray& s, HWND hwnd, juce::ComponentPeer& peer)
    {
        // The bounds of an embedded peer are relative to its parent window
        const auto centre = peer.localToGlobal(peer.getBounds().withZeroOrigin().getCentre().toFloat()).roundToInt();
        if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(centre))
            s.set("display", rect(d->totalArea.toFloat() * platformScale(peer)));
#if JUCE_MAC
        s.set("backing", juce::String(number(send(hwnd, "window"), "backingScaleFactor"), 2));
        s.set("layerScale", juce::String(number(send(peer.getNativeHandle(), "layer"), "contentsScale"), 2));
#else
        juce::ignoreUnused(hwnd);
#endif
    }

    // Smallest client size the window accepts, as the system sees it
    static juce::String minSize(HWND hwnd)
    {
        RECT c{}, o{};
        GetClientRect(hwnd, &c);
        GetWindowRect(hwnd, &o);
        long w = 0, h = 0;
#if JUCE_MAC
        if (void* window = send(hwnd, "window"))
        {
            // As a drag of the window's edge does: AppKit asks for minSize
            struct Size { double w, h; };
            const auto size = reinterpret_cast<Size (*)(void*, SEL)>(objc_msgSend)(window, sel_registerName("minSize"));
            w = std::lround(size.w);
            h = std::lround(size.h);
        }
#else
        MINMAXINFO info{};
        SendMessage(hwnd, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&info));
        w = info.ptMinTrackSize.x;
        h = info.ptMinTrackSize.y;
#endif
        return juce::String(static_cast<int>(w - (o.right - o.left) + (c.right - c.left))) + ","
             + juce::String(static_cast<int>(h - std::abs(o.bottom - o.top) + std::abs(c.bottom - c.top)));
    }

    static juce::String firstTimes(const std::vector<float>& v)
    {
        juce::String t;
        for (size_t i = 0; i < std::min<size_t>(v.size(), 5); ++i)
            t << (i ? "," : "") << juce::String(v[i], 3);
        return t;
    }

    static juce::ComboBox* combo(MC& mc, const juce::String& name)
    {
        if (name == "meter")     return &mc.timeSigCombo;
        if (name == "matchto")   return &mc.matchRefCombo;
        if (name == "tempomode") return &mc.tempoMapModeCombo;
        if (name == "midi")      return &mc.midiCombo;
        if (name == "quantize")  return &mc.quantizeCombo;
        if (name == "density")   return &mc.markerModeCombo;
        if (name == "quality")   return &mc.stretchQualityCombo;
        return nullptr;
    }

    static bool setResult(MC& mc, const char* beats, const char* downbeats, double bpm, int num, int denom)
    {
        if (!mc.detected_) return false;  // needs the peaks of a real detection
        auto parse = [](const char* csv)
        {
            std::vector<float> v;
            for (auto& s : juce::StringArray::fromTokens(csv, ",", "")) v.push_back(s.getFloatValue());
            return v;
        };
        auto result = mc.detection_;
        result.beats = parse(beats);
        result.downbeats = parse(downbeats);
        result.tempo = static_cast<decltype(result.tempo)>(bpm);
        result.timeSigNum = num;
        result.timeSigDenom = denom;
        mc.onDetectionComplete(result, mc.currentItem_);
        return true;
    }

    static void status(MC& mc, const juce::String& text) { mc.setStatus(text, MC::Colors::warning); }

    // Menus and combo lists: separate desktop windows, reported also when the
    // ReaBeat window is hidden or gone
    static juce::String popups(const MC* mc)
    {
        juce::String popups;
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr) return "-";  // no window yet
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
        {
            auto* c = desktop.getComponent(i);
            if (c == nullptr || c == mc || !c->isVisible() || c->getPeer() == nullptr) continue;
            const auto b = c->getPeer()->getBounds().toFloat() * platformScale(*c->getPeer());
            popups << (popups.isEmpty() ? "" : "|") << rect(b);
        }
        return popups.isEmpty() ? juce::String("-") : popups;
    }

    static void state(juce::StringPairArray& s, DockableWindow& win, MC& mc)
    {
        RECT cr{}, wr{};
        GetClientRect(win.getHwnd(), &cr);
        GetWindowRect(win.getHwnd(), &wr);
        s.set("client", juce::String(cr.right - cr.left) + "," + juce::String(std::abs(cr.bottom - cr.top)));
        s.set("window", juce::String(wr.left) + "," + juce::String(wr.top) + ","
                      + juce::String(wr.right - wr.left) + "," + juce::String(std::abs(wr.bottom - wr.top)));
        s.set("uiScale", juce::String(mc.getUiScale(), 2));
        s.set("content", juce::String(mc.getWidth()) + "," + juce::String(mc.getHeight()));
        if (auto* peer = mc.getPeer())
        {
            const auto ps = platformScale(*peer);
            s.set("platformScale", juce::String(ps, 2));
            const auto b = peer->getBounds().toFloat() * ps;
            s.set("peer", juce::String(juce::roundToInt(b.getWidth())) + ","
                        + juce::String(juce::roundToInt(b.getHeight())));
            s.set("focused", peer->isFocused() ? "1" : "0");
            const auto* keys = juce::Component::getCurrentlyFocusedComponent();
            s.set("keysTo", keys == nullptr ? "-" : keys == &mc ? "window" : keys == &mc.waveformView ? "waveform"
                            : keys == &mc.bpmEditor ? "bpm" : keys == &mc.targetBpmEditor ? "target" : "other");
            display(s, win.getHwnd(), *peer);
        }

        // Full rect of every control, also when it is (partly) scrolled out of
        // view, and with the prefix "vis." the part that can be seen and clicked
        juce::String cut;
        for (auto& c : controls(mc))
        {
            s.set(c.id, control(mc, *c.component));
            s.set("vis." + juce::String(c.id), visiblePart(mc, *c.component));
            if (c.component->isShowing() && !c.component->getBounds().isEmpty() && !textFits(mc, *c.component))
                cut << (cut.isEmpty() ? "" : " ") << c.id;
        }
        s.set("cut", cut);  // controls whose text does not fit
        s.set("switchBeats",   part(mc, false));
        s.set("switchMarkers", part(mc, true));
        s.set("minSize",       minSize(win.getHwnd()));
        // Scrolled part: its window, position and full height (100% units)
        s.set("viewport", control(mc, mc.viewport_));
        s.set("scrollY",  juce::String(mc.viewport_.getViewPositionY()));
        s.set("viewH",    juce::String(mc.viewport_.getViewHeight()));
        s.set("contentH", juce::String(mc.scrollBody_.getHeight()));

        s.set("detectText",    mc.detectButton.getButtonText());
        s.set("detectEnabled", mc.detectButton.isEnabled() ? "1" : "0");
        s.set("detecting",     mc.detecting_ ? "1" : "0");
        s.set("detected",      mc.detected_ ? "1" : "0");
        s.set("markerMode",    mc.waveformView.isMarkerEditMode() ? "1" : "0");
        s.set("mode",          juce::String(static_cast<int>(mc.actionMode_)));
        s.set("bpmText",       mc.bpmEditor.getText());
        s.set("strengthValue", juce::String(mc.strengthSlider.getValue(), 1));
        // The state behind the fields, and what the last action really received
        s.set("bpmExact",      juce::String(mc.bpm_, 6));
        s.set("detectedBpm",   juce::String(static_cast<double>(mc.detection_.tempo), 6));
        s.set("targetExact",   juce::String(mc.targetBpm_, 6));
        s.set("targetTyped",   mc.targetTyped_ ? "1" : "0");
        s.set("ranBpm",        juce::String(mc.lastRun_.userBpm, 6));
        s.set("ranTarget",     juce::String(mc.lastRun_.targetBpm, 6));
        s.set("matchTo",       mc.matchRefCombo.getText());
        s.set("matchItems",    juce::String(mc.matchRefCombo.getNumItems()));
        s.set("meterId",       juce::String(mc.meterId_));
        s.set("meterText",     mc.timeSigCombo.getText());
        s.set("downbeats",     juce::String(static_cast<int>(mc.detection_.downbeats.size())));
        s.set("firstBeats",    firstTimes(mc.detection_.beats));
        s.set("firstDownbeats", firstTimes(mc.detection_.downbeats));
        s.set("part",          juce::String(mc.detection_.from, 3) + "," + juce::String(mc.detection_.to, 3));
        s.set("shown",         juce::String(mc.shown_.from, 3) + "," + juce::String(mc.shown_.to, 3));
        s.set("view",          juce::String(mc.waveformView.viewStart_, 3) + ","
                             + juce::String(mc.waveformView.viewDuration_, 3));
        juce::StringArray bars;  // the numbers painted over the bar lines
        for (int n : mc.waveformView.barNumbers_) bars.add(juce::String(n));
        s.set("barNumbers",    bars.joinIntoString(","));
        s.set("bpmHintText",   mc.bpmHintLabel.getText());
        s.set("hintText",      mc.hintLabel.isShowing() ? mc.hintLabel.getText() : "-");
        s.set("helpText",      mc.helpLabel.isVisible() ? mc.helpLabel.getText() : "-");
        s.set("gapText",       mc.gapLabel.isVisible() ? mc.gapLabel.getText() : "-");
        s.set("beatCountText", mc.beatCountLabel.getText());
        s.set("confidenceText", mc.confidenceLabel.getText());
        s.set("emptyText",     mc.emptyLabel.isShowing() ? mc.emptyLabel.getText() : "-");
        s.set("emptyErrorText", mc.emptyErrorLabel.isShowing() ? mc.emptyErrorLabel.getText() : "-");
        s.set("applyText",     mc.applyButton.getButtonText());
        s.set("detectGold",    mc.detectButton.findColour(juce::TextButton::buttonColourId) == MC::Colors::accent ? "1" : "0");
        s.set("statusColour",  mc.statusLabel.findColour(juce::Label::textColourId).toDisplayString(false));
        s.set("edited",        mc.waveformView.isEdited() ? "1" : "0");
        s.set("matchEntries",  entries(mc.matchRefCombo));
        s.set("quantizeEntries", entries(mc.quantizeCombo));
        s.set("choices",       juce::String(mc.tempoMapModeCombo.getSelectedId()) + ","
                             + juce::String(mc.markerModeCombo.getSelectedId()) + ","
                             + juce::String(mc.quantizeCombo.getSelectedId()) + ","
                             + juce::String(mc.stretchQualityCombo.getSelectedId()) + ","
                             + juce::String(mc.alignCheckbox.getToggleState() ? 1 : 0));
        s.set("tooltipsOn",    mc.tooltipWindow_ ? "1" : "0");
        s.set("targetText",    mc.targetBpmEditor.getText());
        s.set("beats",         juce::String(static_cast<int>(mc.detection_.beats.size())));
        s.set("source",        mc.sourceLabel.getText());

        s.set("tooltip", mc.tooltipWindow_ ? control(mc, *mc.tooltipWindow_) : juce::String("-"));
        s.set("status", mc.statusLabel.getText());
    }

    static juce::TextEditor* focusedEditor()
    {
        return dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent());
    }

    static juce::String help(MC& mc) { return mc.helpLabel.getText(); }
    static juce::TextEditor& bpmField(MC& mc) { return mc.bpmEditor; }
};

namespace
{
// Proof that JUCE's own timers and async callbacks are being delivered
struct TickCounter : juce::Timer
{
    int ticks = 0;
    void timerCallback() override { ++ticks; }
};
std::unique_ptr<TickCounter> g_ticks;
int g_asyncPosted = 0, g_asyncDone = 0;
juce::String g_lastHit = "none", g_lastHelp;  // under the pointer, and the help line with it there

// One pointer event through the native peer, i.e. the path an OS event takes:
// ComponentPeer::handleMouseEvent -> MouseInputSource -> findComponentAt.
// The pen source is used because for the mouse source JUCE re-reads the REAL
// cursor position while handling a click; on a shared test machine the physical
// cursor belongs to somebody else. The coordinate mapping is the same code.
constexpr auto kSource = juce::MouseInputSource::InputSourceType::pen;

const juce::MouseInputSource* findSource()
{
    for (auto& src : juce::Desktop::getInstance().getMouseSources())
        if (src.getType() == kSource) return &src;
    return nullptr;
}

bool inject(MainComponent& mc, juce::Point<float> peerPos, juce::ModifierKeys mods, juce::int64 time)
{
    auto* peer = mc.getPeer();
    if (!peer) return false;
    auto send = [&]
    {
        peer->handleMouseEvent(kSource, peerPos, mods, juce::MouseInputSource::defaultPressure,
                               juce::MouseInputSource::defaultOrientation, time);
    };
    if (!findSource()) send();  // JUCE only creates the source on the first event
    send();
    return true;
}

void uiState(char* buf, int bufSize)
{
    if (!buf || bufSize <= 0) return;
    buf[0] = 0;

    auto* win = getReaBeatWindow();
    auto* mc = UiTestAccess::content();
    juce::StringPairArray s;
    s.set("open", mc ? "1" : "0");
    s.set("popups", UiTestAccess::popups(mc));
    if (mc)
    {
        s.set("visible", win->isVisible() ? "1" : "0");
        s.set("docked", win->isDocked() ? "1" : "0");
        UiTestAccess::state(s, *win, *mc);

        if (!g_ticks) { g_ticks = std::make_unique<TickCounter>(); g_ticks->startTimer(20); }
        s.set("ticks", juce::String(g_ticks->ticks));
        s.set("asyncPosted", juce::String(g_asyncPosted));
        s.set("asyncDone", juce::String(g_asyncDone));
        ++g_asyncPosted;
        juce::MessageManager::callAsync([] { ++g_asyncDone; });
        s.set("hit", g_lastHit);
        s.set("hitHelp", g_lastHelp);
    }

    juce::String line;
    for (auto& k : s.getAllKeys())
        line << (line.isEmpty() ? "" : ";") << k << "="
             << s[k].replaceCharacter(';', ',').replaceCharacters("\r\n", "  ");
    line.copyToUTF8(buf, static_cast<size_t>(bufSize));
}

// On Windows and macOS JUCE asks the system which window is at a point, so a window of
// another program over ReaBeat swallows the click. Empty when nothing does.
juce::String coveringWindow(int x, int y)
{
#ifdef _WIN32
    HWND own = getReaBeatWindow()->getHwnd();
    POINT pt{x, y};
    ClientToScreen(own, &pt);
    HWND top = WindowFromPoint(pt);
    if (!top || top == own || IsChild(own, top)) return {};
    wchar_t title[128] = L"";
    GetWindowTextW(GetAncestor(top, GA_ROOT), title, 128);
    DWORD pid = 0;
    GetWindowThreadProcessId(top, &pid);
    return "covered by " + juce::String(pid == GetCurrentProcessId() ? "REAPER itself" : "pid " + juce::String((int)pid))
         + " " + juce::String(title).replaceCharacters(";=", "  ");
#elif JUCE_MAC
    auto* mc = UiTestAccess::content();
    const juce::Point<int> pos(x, y);
    if (!mc->getLocalBounds().contains((pos.toFloat() / mc->getDesktopScaleFactor()).toInt())) return {};
    return mc->getPeer()->contains(pos, true) ? juce::String() : juce::String("covered by another window");
#else
    juce::ignoreUnused(x, y);
    return {};
#endif
}

bool isCovered(int x, int y)
{
    g_lastHit = coveringWindow(x, y);
#ifdef _WIN32
    if (g_lastHit.startsWith("covered by pid"))
    {
        // Bring our own window up once, without activating it. Only when needed:
        // it can end up behind its owner, REAPER's main window, afterwards.
        HWND root = GetAncestor(getReaBeatWindow()->getHwnd(), GA_ROOT);
        for (HWND after : {HWND_TOPMOST, HWND_NOTOPMOST})
            SetWindowPos(root, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        g_lastHit = coveringWindow(x, y);
    }
#endif
    return g_lastHit.isNotEmpty();
}

// Returns 1 when delivered, 2 when another window covers the point
int uiClick(int x, int y, int button, int clicks)
{
    juce::Component::SafePointer<MainComponent> mc(UiTestAccess::content());
    if (mc == nullptr || mc->getPeer() == nullptr) return 0;

    const auto pos = juce::Point<float>(static_cast<float>(x), static_cast<float>(y))
                   / UiTestAccess::platformScale(*mc->getPeer());
    const auto down = juce::ModifierKeys(button == 2 ? juce::ModifierKeys::rightButtonModifier
                                       : button == 3 ? juce::ModifierKeys::middleButtonModifier
                                                     : juce::ModifierKeys::leftButtonModifier);
    const juce::ModifierKeys up;

    // Separate calls must not add up to a double click: start each call well
    // after the previous one in event time.
    static juce::int64 clock = 0;
    clock = std::max(clock + 5000, juce::Time::currentTimeMillis());

    if (isCovered(x, y)) return 2;

    // Point at it first
    g_lastHit = "none";
    if (!inject(*mc, pos, up, clock)) return 0;
    if (auto* src = findSource())
        g_lastHit = UiTestAccess::nameOf(*mc, src->getComponentUnderMouse());
    g_lastHelp = UiTestAccess::help(*mc);
    if (g_lastHit == "none"
        && mc->getLocalBounds().toFloat().contains(mc->getLocalPoint(nullptr, mc->getPeer()->localToGlobal(pos))))
    {
        g_lastHit = "covered by a window that has just opened";
        return 2;
    }
    for (int i = 0; i < clicks; ++i)
    {
        if (mc == nullptr || !inject(*mc, pos, up, clock)) return 0;
        if (!inject(*mc, pos, down, clock + 10)) return 0;
        if (mc == nullptr || !inject(*mc, pos, up, clock + 40)) return 0;
        clock += 120;
    }
    if (mc != nullptr)
        inject(*mc, juce::MouseInputSource::offscreenMousePos, up, clock);
    return 1;
}

// One wheel event at a client pixel, through the peer like a click. delta as
// JUCE reports it: 1.0 = one fast notch, positive = up. Returns as uiClick().
int uiWheel(int x, int y, double delta)
{
    auto* mc = UiTestAccess::content();
    if (!mc || !mc->getPeer()) return 0;
    if (!findSource()) inject(*mc, juce::MouseInputSource::offscreenMousePos, {}, juce::Time::currentTimeMillis());
    if (isCovered(x, y)) return 2;

    const auto pos = juce::Point<float>(static_cast<float>(x), static_cast<float>(y))
                   / UiTestAccess::platformScale(*mc->getPeer());
    juce::MouseWheelDetails wheel;
    wheel.deltaX = 0;
    wheel.deltaY = static_cast<float>(delta);
    wheel.isReversed = wheel.isInertial = false;
    wheel.isSmooth = true;
    mc->getPeer()->handleMouseWheel(kSource, pos, juce::Time::currentTimeMillis(), wheel);
    inject(*mc, juce::MouseInputSource::offscreenMousePos, {}, juce::Time::currentTimeMillis());
    return 1;
}

int uiSetScale(int percent)
{
    auto* mc = UiTestAccess::content();
    if (!mc) return 0;
    mc->setUiScale(static_cast<float>(percent) / 100.0f);
    return 1;
}

int uiDock(int dock)
{
    auto* win = getReaBeatWindow();
    if (!UiTestAccess::content()) return 0;
    if (win->isDocked() != (dock != 0)) win->toggleDock();
    return 1;
}

// Resizes the native window to a client size, like dragging its edge
int uiResize(int w, int h)
{
    auto* win = getReaBeatWindow();
    if (!UiTestAccess::content() || win->isDocked()) return 0;
    RECT c{}, o{};
    GetClientRect(win->getHwnd(), &c);
    GetWindowRect(win->getHwnd(), &o);
    SetWindowPos(win->getHwnd(), nullptr, 0, 0, (o.right - o.left) - (c.right - c.left) + w,
                 (o.bottom - o.top) - (c.bottom - c.top) + h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return 1;
}

// Makes REAPER's main window wider (or narrower): a docked window follows
int uiResizeMain(int dx)
{
    RECT r{};
    GetWindowRect(GetMainHwnd(), &r);
    SetWindowPos(GetMainHwnd(), nullptr, 0, 0, r.right - r.left + dx, std::abs(r.bottom - r.top),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return 1;
}

// Picks a list entry by its id, as a click in the popup list does
int uiCombo(const char* name, int id)
{
    auto* mc = UiTestAccess::content();
    auto* combo = mc && name ? UiTestAccess::combo(*mc, name) : nullptr;
    if (!combo || combo->indexOfItemId(id) < 0) return 0;
    combo->setSelectedId(id, juce::sendNotificationSync);
    return 1;
}

// Shows a text in the status line, to check that long ones are readable
int uiStatus(const char* utf8)
{
    auto* mc = UiTestAccess::content();
    if (!mc || !utf8) return 0;
    UiTestAccess::status(*mc, juce::String::fromUTF8(utf8));
    return 1;
}

// Key code of a letter as JUCE's native code reports it: as typed on Linux,
// upper case elsewhere
int letterCode(int c)
{
#if JUCE_LINUX || JUCE_BSD
    return c;
#else
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
#endif
}

// Returns 1 when the text went through the peer's key path into the focused
// component, 2 when no text field had focus and the BPM field was set directly.
// Control characters: \n = Return, \b = Backspace, \x01 = select all.
int uiType(const char* utf8)
{
    auto* mc = UiTestAccess::content();
    if (!mc || !utf8) return 0;
    const auto text = juce::String::fromUTF8(utf8);

    if (UiTestAccess::focusedEditor() == nullptr && !text.containsAnyOf("\n \bnN\x19\x1a"))
    {
        UiTestAccess::bpmField(*mc).setText(text.removeCharacters("\x01"), juce::sendNotificationSync);
        return 2;
    }

    for (auto p = text.getCharPointer(); !p.isEmpty();)
    {
        const auto ch = p.getAndAdvance();
        auto* peer = mc->getPeer();
        if (!peer) return 0;
        if (ch == '\n')      peer->handleKeyPress(juce::KeyPress(juce::KeyPress::returnKey));
        else if (ch == '\b') peer->handleKeyPress(juce::KeyPress(juce::KeyPress::backspaceKey));
        else if (ch == 26 || ch == 25)  // ^Z undo, ^Y redo (Cmd/Ctrl+Shift+Z)
            peer->handleKeyPress(juce::KeyPress(letterCode(ch == 26 ? 'z' : 'Z'), ch == 26 ? juce::ModifierKeys::commandModifier
                : juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0));
        else if (ch == 1)    peer->handleKeyPress(juce::KeyPress('a', juce::ModifierKeys::commandModifier, 0));
        else                 peer->handleKeyPress(juce::KeyPress(letterCode(static_cast<int>(ch)), {}, ch));
    }
    return 1;
}

// Renders through ComponentPeer::handlePaint, i.e. with exactly the transforms
// the native window uses, into a PNG. Only the content: no title bar, no shadow.
// The size is the peer's physical size, which on macOS means points (a Retina
// screen has two pixels per point), times zoom. Text and lines are drawn at
// that size, not enlarged.
int uiSnapshot(const char* pngPath, double* zoomInOptional)
{
    auto* mc = UiTestAccess::content();
    if (!mc || !pngPath || !mc->getPeer()) return 0;
    auto& peer = *mc->getPeer();
    const auto zoom = zoomInOptional ? std::clamp(*zoomInOptional, 0.0, 4.0) : 1.0;
    const auto ps = UiTestAccess::platformScale(peer) * static_cast<float>(zoom > 0 ? zoom : 1.0);
    const auto b = peer.getBounds();
    const int w = juce::roundToInt(static_cast<float>(b.getWidth()) * ps);
    const int h = juce::roundToInt(static_cast<float>(b.getHeight()) * ps);
    if (w <= 0 || h <= 0) return 0;

    juce::Image image(juce::Image::RGB, w, h, true, juce::SoftwareImageType());
    {
        juce::LowLevelGraphicsSoftwareRenderer context(image);
        context.addTransform(juce::AffineTransform::scale(ps));
        peer.handlePaint(context);
    }

    juce::File file(juce::String::fromUTF8(pngPath));
    file.deleteFile();
    auto out = file.createOutputStream();
    return out && juce::PNGImageFormat().writeImageToStream(image, *out) ? 1 : 0;
}

// --- ReaScript glue -------------------------------------------------------

// Shows beats as if the selected item had just been detected
int uiSetResult(const char* beatsCsv, const char* downbeatsCsv, double bpm, int num, int denom)
{
    auto* mc = UiTestAccess::content();
    return mc && beatsCsv && downbeatsCsv && UiTestAccess::setResult(*mc, beatsCsv, downbeatsCsv, bpm, num, denom) ? 1 : 0;
}

int toInt(void* p) { return static_cast<int>(reinterpret_cast<intptr_t>(p)); }
void* fromInt(int v) { return reinterpret_cast<void*>(static_cast<intptr_t>(v)); }

void* vaState(void** a, int n)    { if (n >= 2) uiState(static_cast<char*>(a[0]), toInt(a[1])); return nullptr; }
void* vaClick(void** a, int n)    { return fromInt(n >= 4 ? uiClick(toInt(a[0]), toInt(a[1]), toInt(a[2]), toInt(a[3])) : 0); }
void* vaScale(void** a, int n)    { return fromInt(n >= 1 ? uiSetScale(toInt(a[0])) : 0); }
void* vaDock(void** a, int n)     { return fromInt(n >= 1 ? uiDock(toInt(a[0])) : 0); }
void* vaResize(void** a, int n)   { return fromInt(n >= 2 ? uiResize(toInt(a[0]), toInt(a[1])) : 0); }
void* vaResizeMain(void** a, int n) { return fromInt(n >= 1 ? uiResizeMain(toInt(a[0])) : 0); }
void* vaCombo(void** a, int n)    { return fromInt(n >= 2 ? uiCombo((const char*)a[0], toInt(a[1])) : 0); }
void* vaStatus(void** a, int n)   { return fromInt(n >= 1 ? uiStatus((const char*)a[0]) : 0); }
void* vaType(void** a, int n)     { return fromInt(n >= 1 ? uiType(static_cast<const char*>(a[0])) : 0); }
void* vaWheel(void** a, int n)    { return fromInt(n >= 3 && a[2] ? uiWheel(toInt(a[0]), toInt(a[1]), *static_cast<double*>(a[2])) : 0); }
void* vaSetResult(void** a, int n)
{
    return fromInt(n >= 5 && a[2] ? uiSetResult(static_cast<const char*>(a[0]), static_cast<const char*>(a[1]),
                                                *static_cast<double*>(a[2]), toInt(a[3]), toInt(a[4])) : 0);
}
void* vaSnapshot(void** a, int n)
{
    return fromInt(n >= 1 ? uiSnapshot(static_cast<const char*>(a[0]), n >= 2 ? static_cast<double*>(a[1]) : nullptr) : 0);
}
} // namespace

void shutdownUiTestHooks()
{
    g_ticks.reset();
}

void registerUiTestHooks(reaper_plugin_info_t* rec)
{
    struct Entry { const char* api; void* fn; const char* vararg; void* va; const char* apidef; const char* def; };
    static const Entry entries[] = {
        {"API_ReaBeat_Test_UiState", (void*)uiState, "APIvararg_ReaBeat_Test_UiState", (void*)vaState,
         "APIdef_ReaBeat_Test_UiState",
         "void\0char*,int\0bufOutNeedBig,bufOutNeedBig_sz\0Test only: ReaBeat window state as key=value pairs."},
        {"API_ReaBeat_Test_UiClick", (void*)uiClick, "APIvararg_ReaBeat_Test_UiClick", (void*)vaClick,
         "APIdef_ReaBeat_Test_UiClick",
         "int\0int,int,int,int\0x,y,button,clicks\0Test only: click at physical client pixels (button 1=left, 2=right, 3=middle; clicks 0 = only move there)."},
        {"API_ReaBeat_Test_UiSetScale", (void*)uiSetScale, "APIvararg_ReaBeat_Test_UiSetScale", (void*)vaScale,
         "APIdef_ReaBeat_Test_UiSetScale",
         "int\0int\0percent\0Test only: set the UI scale."},
        {"API_ReaBeat_Test_UiDock", (void*)uiDock, "APIvararg_ReaBeat_Test_UiDock", (void*)vaDock,
         "APIdef_ReaBeat_Test_UiDock",
         "int\0int\0dock\0Test only: dock (1) or undock (0) the window."},
        {"API_ReaBeat_Test_UiResize", (void*)uiResize, "APIvararg_ReaBeat_Test_UiResize", (void*)vaResize,
         "APIdef_ReaBeat_Test_UiResize",
         "int\0int,int\0width,height\0Test only: resize the floating window to a client size."},
        {"API_ReaBeat_Test_UiResizeMain", (void*)uiResizeMain, "APIvararg_ReaBeat_Test_UiResizeMain", (void*)vaResizeMain,
         "APIdef_ReaBeat_Test_UiResizeMain",
         "int\0int\0dx\0Test only: make REAPER's main window wider (dx > 0) or narrower."},
        {"API_ReaBeat_Test_UiCombo", (void*)uiCombo, "APIvararg_ReaBeat_Test_UiCombo", (void*)vaCombo,
         "APIdef_ReaBeat_Test_UiCombo",
         "int\0const char*,int\0name,id\0Test only: select a list entry (meter, matchto, tempomode, quantize, density, quality)."},
        {"API_ReaBeat_Test_UiStatus", (void*)uiStatus, "APIvararg_ReaBeat_Test_UiStatus", (void*)vaStatus,
         "APIdef_ReaBeat_Test_UiStatus",
         "int\0const char*\0text\0Test only: show a text in the status line."},
        {"API_ReaBeat_Test_UiType", (void*)uiType, "APIvararg_ReaBeat_Test_UiType", (void*)vaType,
         "APIdef_ReaBeat_Test_UiType",
         "int\0const char*\0text\0Test only: type text into the focused field."},
        {"API_ReaBeat_Test_UiSnapshot", (void*)uiSnapshot, "APIvararg_ReaBeat_Test_UiSnapshot", (void*)vaSnapshot,
         "APIdef_ReaBeat_Test_UiSnapshot",
         "int\0const char*,double*\0pngPath,zoomInOptional\0Test only: render the window content to a PNG file. zoom 2 = Retina size."},
        {"API_ReaBeat_Test_UiSetResult", (void*)uiSetResult, "APIvararg_ReaBeat_Test_UiSetResult", (void*)vaSetResult,
         "APIdef_ReaBeat_Test_UiSetResult",
         "int\0const char*,const char*,double,int,int\0beatsCsv,downbeatsCsv,bpm,timeSigNum,timeSigDenom\0"
         "Test only: show these beats as the detection result of the selected item."},
        {"API_ReaBeat_Test_UiWheel", (void*)uiWheel, "APIvararg_ReaBeat_Test_UiWheel", (void*)vaWheel,
         "APIdef_ReaBeat_Test_UiWheel",
         "int\0int,int,double\0x,y,delta\0Test only: mouse wheel at physical client pixels (positive = up)."},
    };

    for (auto& e : entries)
    {
        rec->Register(e.api, e.fn);
        rec->Register(e.vararg, e.va);
        rec->Register(e.apidef, (void*)e.def);
    }
}
