// UI test hooks (see TestUiHooks.h). Nothing here runs in a normal session.

#include "DockableWindow.h"
#include "TestUiHooks.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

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

    static juce::String nameOf(MC& mc, const juce::Component* c)
    {
        const std::pair<const juce::Component*, const char*> known[] = {
            {&mc.detectButton, "detect"}, {&mc.applyButton, "apply"},
            {&mc.matchTempoRadio, "match"}, {&mc.tempoMapRadio, "tempomap"},
            {&mc.stretchRadio, "stretch"}, {&mc.bpmEditor, "bpm"},
            {&mc.targetBpmEditor, "target"}, {&mc.waveformView, "wave"},
            {&mc.titleLabel, "title"}, {&mc.supportButton, "support"},
            {&mc.quantizeCombo, "quantize"}, {&mc.timeSigCombo, "timesig"},
            {&mc.bpmHalfBtn, "half"}, {&mc.bpmDoubleBtn, "double"},
            {&mc.tooltipCheckbox, "tooltips"}, {&mc.clickTrackRadio, "click"},
        };
        for (; c != nullptr && c != &mc; c = c->getParentComponent())
            for (auto& k : known)
                if (k.first == c) return k.second;
        return c == nullptr ? "none" : "background";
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
        if (name == "quantize")  return &mc.quantizeCombo;
        return nullptr;
    }

    static void status(MC& mc, const juce::String& text) { mc.setStatus(text, MC::Colors::warning); }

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
        }

        s.set("detect",   control(mc, mc.detectButton));
        s.set("apply",    control(mc, mc.applyButton));
        s.set("match",    control(mc, mc.matchTempoRadio));
        s.set("tempomap", control(mc, mc.tempoMapRadio));
        s.set("stretch",  control(mc, mc.stretchRadio));
        s.set("bpm",      control(mc, mc.bpmEditor));
        s.set("target",   control(mc, mc.targetBpmEditor));
        s.set("wave",     control(mc, mc.waveformView));
        s.set("title",    control(mc, mc.titleLabel));
        s.set("support",  control(mc, mc.supportButton));
        s.set("quantize", control(mc, mc.quantizeCombo));
        s.set("half",     control(mc, mc.bpmHalfBtn));
        s.set("double",   control(mc, mc.bpmDoubleBtn));
        s.set("click",    control(mc, mc.clickTrackRadio));
        s.set("hint",     control(mc, mc.clickTrackHint));
        s.set("lastOption", control(mc, mc.stretchQualityCombo));
        s.set("statusRect", control(mc, mc.statusLabel));

        s.set("detectText",    mc.detectButton.getButtonText());
        s.set("detectEnabled", mc.detectButton.isEnabled() ? "1" : "0");
        s.set("detecting",     mc.detecting_ ? "1" : "0");
        s.set("detected",      mc.detected_ ? "1" : "0");
        s.set("markerMode",    mc.waveformView.isMarkerEditMode() ? "1" : "0");
        s.set("mode",          juce::String(static_cast<int>(mc.actionMode_)));
        s.set("bpmText",       mc.bpmEditor.getText());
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
        s.set("view",          juce::String(mc.waveformView.viewStart_, 3) + ","
                             + juce::String(mc.waveformView.viewDuration_, 3));
        s.set("hintText",      mc.bpmOriginalLabel.isVisible() ? mc.bpmOriginalLabel.getText() : "-");
        s.set("targetText",    mc.targetBpmEditor.getText());
        s.set("beats",         juce::String(static_cast<int>(mc.detection_.beats.size())));
        s.set("source",        mc.sourceLabel.getText());

        // Menus and combo lists open as separate desktop windows
        juce::String popups;
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
        {
            auto* c = desktop.getComponent(i);
            if (c == nullptr || c == &mc || !c->isVisible() || c->getPeer() == nullptr) continue;
            const auto b = c->getPeer()->getBounds().toFloat() * platformScale(*c->getPeer());
            popups << (popups.isEmpty() ? "" : "|") << rect(b);
        }
        s.set("popups", popups.isEmpty() ? juce::String("-") : popups);
        s.set("status", mc.statusLabel.getText());
    }

    static juce::TextEditor* focusedEditor()
    {
        return dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent());
    }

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
juce::String g_lastHit = "none";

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
    }

    juce::String line;
    for (auto& k : s.getAllKeys())
        line << (line.isEmpty() ? "" : ";") << k << "="
             << s[k].replaceCharacter(';', ',').replaceCharacters("\r\n", "  ");
    line.copyToUTF8(buf, static_cast<size_t>(bufSize));
}

// On Windows JUCE asks the system which window is at a point, so a window of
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
#else
    juce::ignoreUnused(x, y);
    return {};
#endif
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
    if (g_lastHit.isNotEmpty()) return 2;

    g_lastHit = "none";
    for (int i = 0; i < std::max(1, clicks); ++i)
    {
        if (mc == nullptr || !inject(*mc, pos, up, clock)) return 0;
        if (i == 0)
        {
            if (auto* src = findSource())
                g_lastHit = UiTestAccess::nameOf(*mc, src->getComponentUnderMouse());
        }
        if (!inject(*mc, pos, down, clock + 10)) return 0;
        if (mc == nullptr || !inject(*mc, pos, up, clock + 40)) return 0;
        clock += 120;
    }
    if (mc != nullptr)
        inject(*mc, juce::MouseInputSource::offscreenMousePos, up, clock);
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
// the native window uses, into a PNG of the peer's physical size.
int uiSnapshot(const char* pngPath)
{
    auto* mc = UiTestAccess::content();
    if (!mc || !pngPath || !mc->getPeer()) return 0;
    auto& peer = *mc->getPeer();
    const auto ps = UiTestAccess::platformScale(peer);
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

int toInt(void* p) { return static_cast<int>(reinterpret_cast<intptr_t>(p)); }
void* fromInt(int v) { return reinterpret_cast<void*>(static_cast<intptr_t>(v)); }

void* vaState(void** a, int n)    { if (n >= 2) uiState(static_cast<char*>(a[0]), toInt(a[1])); return nullptr; }
void* vaClick(void** a, int n)    { return fromInt(n >= 4 ? uiClick(toInt(a[0]), toInt(a[1]), toInt(a[2]), toInt(a[3])) : 0); }
void* vaScale(void** a, int n)    { return fromInt(n >= 1 ? uiSetScale(toInt(a[0])) : 0); }
void* vaDock(void** a, int n)     { return fromInt(n >= 1 ? uiDock(toInt(a[0])) : 0); }
void* vaResize(void** a, int n)   { return fromInt(n >= 2 ? uiResize(toInt(a[0]), toInt(a[1])) : 0); }
void* vaCombo(void** a, int n)    { return fromInt(n >= 2 ? uiCombo((const char*)a[0], toInt(a[1])) : 0); }
void* vaStatus(void** a, int n)   { return fromInt(n >= 1 ? uiStatus((const char*)a[0]) : 0); }
void* vaType(void** a, int n)     { return fromInt(n >= 1 ? uiType(static_cast<const char*>(a[0])) : 0); }
void* vaSnapshot(void** a, int n) { return fromInt(n >= 1 ? uiSnapshot(static_cast<const char*>(a[0])) : 0); }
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
         "int\0int,int,int,int\0x,y,button,clicks\0Test only: click at physical client pixels (button 1=left, 2=right, 3=middle)."},
        {"API_ReaBeat_Test_UiSetScale", (void*)uiSetScale, "APIvararg_ReaBeat_Test_UiSetScale", (void*)vaScale,
         "APIdef_ReaBeat_Test_UiSetScale",
         "int\0int\0percent\0Test only: set the UI scale."},
        {"API_ReaBeat_Test_UiDock", (void*)uiDock, "APIvararg_ReaBeat_Test_UiDock", (void*)vaDock,
         "APIdef_ReaBeat_Test_UiDock",
         "int\0int\0dock\0Test only: dock (1) or undock (0) the window."},
        {"API_ReaBeat_Test_UiResize", (void*)uiResize, "APIvararg_ReaBeat_Test_UiResize", (void*)vaResize,
         "APIdef_ReaBeat_Test_UiResize",
         "int\0int,int\0width,height\0Test only: resize the floating window to a client size."},
        {"API_ReaBeat_Test_UiCombo", (void*)uiCombo, "APIvararg_ReaBeat_Test_UiCombo", (void*)vaCombo,
         "APIdef_ReaBeat_Test_UiCombo",
         "int\0const char*,int\0name,id\0Test only: select a list entry (meter, matchto, tempomode, quantize)."},
        {"API_ReaBeat_Test_UiStatus", (void*)uiStatus, "APIvararg_ReaBeat_Test_UiStatus", (void*)vaStatus,
         "APIdef_ReaBeat_Test_UiStatus",
         "int\0const char*\0text\0Test only: show a text in the status line."},
        {"API_ReaBeat_Test_UiType", (void*)uiType, "APIvararg_ReaBeat_Test_UiType", (void*)vaType,
         "APIdef_ReaBeat_Test_UiType",
         "int\0const char*\0text\0Test only: type text into the focused field."},
        {"API_ReaBeat_Test_UiSnapshot", (void*)uiSnapshot, "APIvararg_ReaBeat_Test_UiSnapshot", (void*)vaSnapshot,
         "APIdef_ReaBeat_Test_UiSnapshot",
         "int\0const char*\0pngPath\0Test only: render the window to a PNG file."},
    };

    for (auto& e : entries)
    {
        rec->Register(e.api, e.fn);
        rec->Register(e.vararg, e.va);
        rec->Register(e.apidef, (void*)e.def);
    }
}
