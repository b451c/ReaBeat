#pragma once

// Dockable window for ReaBeat: native dialog + embedded JUCE component.
// Docked: WS_CHILD dialog + DockWindowAddEx (REAPER manages the container)
// Floating: WS_POPUP dialog + ShowWindow (standalone window with frame)
// Linux: SWELL_CreateXBridgeWindow bridges SWELL HWND to X11 Window ID for JUCE

#include <juce_gui_basics/juce_gui_basics.h>
#include "MainComponent.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ReaperApi.h"  // REAPER API (minimal function set)


#ifndef _WIN32
#include "swell-dlggen.h"
#ifndef GWLP_USERDATA
#define GWLP_USERDATA GWL_USERDATA
#endif
#ifndef SetWindowLongPtr
#define SetWindowLongPtr SetWindowLong
#endif
#ifndef GetWindowLongPtr
#define GetWindowLongPtr GetWindowLong
#endif
#endif

class DockableWindow
{
public:
    DockableWindow() = default;
    ~DockableWindow() { destroy(); }

    void create()
    {
        if (hwnd_) return;

        // Check saved dock state
        isDocked_ = false;
        if (GetExtState)
        {
            const char* docked = GetExtState("ReaBeat", "docked");
            if (docked && docked[0] == '1')
                isDocked_ = true;
        }

        createWindow();
    }

    void destroy()
    {
        destroyWindow();
        content_.reset();
    }

    void toggleVisibility()
    {
        if (!hwnd_)
            create();
        else if (!IsWindowVisible(hwnd_))
        {
            // Hidden floating window, or a docker tab in the background
            ShowWindow(hwnd_, SW_SHOW);
            if (isDocked_)
                DockWindowActivate(hwnd_);
            resizeJuceToFit();
            content_->setHostVisible(true);
        }
        else
            hide();
    }

    void toggleDock()
    {
        if (!hwnd_ || !content_) return;
        destroyWindow();
        isDocked_ = !isDocked_;
        SetExtState("ReaBeat", "docked", isDocked_ ? "1" : "0", true);
        createWindow();
    }

    bool isVisible() const { return hwnd_ && IsWindowVisible(hwnd_); }

#if defined(__linux__) || defined(__FreeBSD__)
    // After a click that comes from another window GTK takes the focus for its
    // own frame, some 20 ms after JUCE got it, and when JUCE gets it back the
    // keys go to whatever had them before the click. Menus would close at once
    // and typed text would be lost, so right after a click both are put right.
    void keepFocusAfterClick()
    {
        auto* peer = content_ ? content_->getPeer() : nullptr;
        if (!peer) return;
        const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        const auto age = juce::Time::getCurrentTime() - mouse.getLastMouseDownTime();
        if (age > juce::RelativeTime::milliseconds(500)) return;

        POINT pt;
        RECT rc;
        GetCursorPos(&pt);
        ScreenToClient(hwnd_, &pt);
        GetClientRect(hwnd_, &rc);
        if (!PtInRect(&rc, pt)) return;  // on its way to another window

        bool focused = false;
        for (int i = juce::ComponentPeer::getNumPeers(); --i >= 0;)
            focused = focused || juce::ComponentPeer::getPeer(i)->isFocused();
        if (!focused) peer->grabFocus();

        content_->giveKeysTo(mouse.getComponentUnderMouse(), true);
    }
#endif
    bool isDocked() const { return isDocked_; }
    MainComponent* getContent() const { return content_.get(); }
    HWND getHwnd() const { return hwnd_; }

    // After a UI scale change: a floating window grows or shrinks with the
    // content (otherwise the Apply button ends up below the window edge), a
    // docked one keeps the size the docker gives it.
    void relayoutContent()
    {
        if (hwnd_ && !isDocked_)
        {
            noteUserSize();  // still at the old scale
            RECT outer{};
            GetWindowRect(hwnd_, &outer);
            appliedScale_ = contentScale();
            sizeFloatingWindow(true, outer.left, topEdge(outer));
        }
        appliedScale_ = contentScale();
        resizeJuceToFit();
    }

private:
    HWND hwnd_ = nullptr;
    std::unique_ptr<MainComponent> content_;  // survives hiding, docking and undocking
    bool isDocked_ = false;
    // Designed client size at 100%
    static constexpr int kBaseW = 500;
    static constexpr int kBaseH = 710;
    // The user cannot drag it smaller than this
    static constexpr int kMinW = 380;
    static constexpr int kMinH = 300;

    // Floating window: the client size the user wants, in logical units (at
    // 100%). The real size is this times the scale, limited to the screen; a
    // limited size must not become the new wish, or going to 200% and back on
    // a small screen would leave a window that is too low.
    float wantedW_ = kBaseW, wantedH_ = kBaseH;
    float appliedScale_ = 1.0f;     // the scale the window was last sized for
    int sizedW_ = 0, sizedH_ = 0;   // client size right after we sized it

#if defined(__linux__) || defined(__FreeBSD__)
    HWND xbridgeHwnd_ = nullptr;
#endif

    void hide()
    {
        if (isDocked_)
        {
            // Hiding only the dialog would leave an empty tab in the docker
            destroyWindow();
            return;
        }
#if defined(__linux__) || defined(__FreeBSD__)
        // SWELL destroys the GTK window when it is hidden and makes a new one to
        // show it. The bridge notices that only by the new pointer: when memory
        // gave the same address again, the window came back empty and dead.
        destroyWindow();
#else
        saveFloatingBounds();
        ShowWindow(hwnd_, SW_HIDE);
        content_->setHostVisible(false);
#endif
    }

    // Removes the native window; the content and its state stay
    void destroyWindow()
    {
        saveFloatingBounds();
        detachContent();
        if (!hwnd_) return;
        if (isDocked_)
            DockWindowRemove(hwnd_);
        if (hwnd_)
            DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    void detachContent()
    {
        if (content_)
        {
            content_->setHostVisible(false);
            content_->removeFromDesktop();
        }
#if defined(__linux__) || defined(__FreeBSD__)
        xbridgeHwnd_ = nullptr;
#endif
    }

    float contentScale() const
    {
        const float s = content_ ? content_->getUiScale() : 1.0f;
        return s > 0 ? s : 1.0f;
    }

    // Shrinks and moves an outer window rect so that it lies inside the work
    // area of the monitor it is (mostly) on
    static void fitToWorkArea(RECT& r)
    {
        RECT wa{};
        my_getViewport(&wa, &r, true);
        // SWELL on macOS may return top > bottom; only the span matters here
        const int waTop = std::min(wa.top, wa.bottom), waBottom = std::max(wa.top, wa.bottom);
        const int waW = wa.right - wa.left, waH = waBottom - waTop;
        if (waW <= 0 || waH <= 0) return;

        const int w = std::min<int>(r.right - r.left, waW);
        const int h = std::min<int>(r.bottom - r.top, waH);
        r.left = std::clamp<int>(r.left, wa.left, wa.right - w);
        r.top = std::clamp<int>(r.top, waTop, waBottom - h);
        r.right = r.left + w;
        r.bottom = r.top + h;
    }

    // Screen y points up on macOS: the title bar edge is the larger value
    static int topEdge(const RECT& r)
    {
#ifdef __APPLE__
        return r.bottom;
#else
        return r.top;
#endif
    }

    // A client size other than the one we set was made by the user
    void noteUserSize()
    {
        RECT c{};
        GetClientRect(hwnd_, &c);
        const int w = c.right - c.left, h = c.bottom - c.top;
        if (w < 50 || h < 50 || (w == sizedW_ && h == sizedH_)) return;
        wantedW_ = static_cast<float>(w) / appliedScale_;
        wantedH_ = static_cast<float>(h) / appliedScale_;
        sizedW_ = w;
        sizedH_ = h;
    }

    // Wanted size x scale, inside the work area, title bar corner at left/top
    // (or wherever the window is now)
    void sizeFloatingWindow(bool move, int left, int top)
    {
        RECT client{}, r{};
        GetClientRect(hwnd_, &client);
        GetWindowRect(hwnd_, &r);
        if (!move) { left = r.left; top = topEdge(r); }
        const int frameW = (r.right - r.left) - (client.right - client.left);
        const int frameH = (r.bottom - r.top) - (client.bottom - client.top);
        const int w = juce::roundToInt(wantedW_ * appliedScale_) + frameW;
        const int h = juce::roundToInt(wantedH_ * appliedScale_) + frameH;
        r.left = left;
        r.right = left + w;
#ifdef __APPLE__
        r.bottom = top;
        r.top = top - h;
#else
        r.top = top;
        r.bottom = top + h;
#endif
        fitToWorkArea(r);

        int flags = SWP_NOZORDER | SWP_NOACTIVATE;
#if defined(__linux__) || defined(__FreeBSD__)
        if (!move) flags |= SWP_NOMOVE;  // first time: the window manager places it
#endif
        SetWindowPos(hwnd_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, flags);

        GetClientRect(hwnd_, &client);
        sizedW_ = client.right - client.left;
        sizedH_ = client.bottom - client.top;
    }

    // Floating window position and size, kept across sessions as
    // "left top width height": title bar corner and wanted size (logical)
    void saveFloatingBounds()
    {
        if (!hwnd_ || isDocked_ || !IsWindowVisible(hwnd_)) return;
#ifdef _WIN32
        if (IsIconic(hwnd_)) return;
#endif
        noteUserSize();
        RECT r{};
        GetWindowRect(hwnd_, &r);
        char buf[96];
        snprintf(buf, sizeof(buf), "%d %d %d %d", static_cast<int>(r.left), topEdge(r),
                 juce::roundToInt(wantedW_), juce::roundToInt(wantedH_));
        SetExtState("ReaBeat", "floatpos", buf, true);
    }

    // False when nothing (usable) was saved yet
    bool loadFloatingBounds(int& left, int& top)
    {
        const char* s = GetExtState("ReaBeat", "floatpos");
        int w = 0, h = 0;
        if (!s || sscanf(s, "%d %d %d %d", &left, &top, &w, &h) != 4) return false;
        if (w < 50 || h < 50 || w > 10000 || h > 10000) return false;
        wantedW_ = static_cast<float>(std::max(w, kMinW));
        wantedH_ = static_cast<float>(std::max(h, kMinH));
        return true;
    }

    // Smallest outer size: the minimum client size at this scale plus the frame
    void limitSize(MINMAXINFO& info) const
    {
        RECT client{}, r{};
        GetClientRect(hwnd_, &client);
        GetWindowRect(hwnd_, &r);
        info.ptMinTrackSize.x = juce::roundToInt(kMinW * appliedScale_)
            + (r.right - r.left) - (client.right - client.left);
        info.ptMinTrackSize.y = juce::roundToInt(kMinH * appliedScale_)
            + std::abs(r.bottom - r.top) - std::abs(client.bottom - client.top);
    }

    void createWindow()
    {
        if (!content_)
        {
            content_ = std::make_unique<MainComponent>();
            content_->setOpaque(true);
        }
        content_->setSize(kBaseW, kBaseH);

        hwnd_ = createNativeDialog(GetMainHwnd(), dlgProc, (LPARAM)this, isDocked_);
        if (!hwnd_) return;
        SetWindowText(hwnd_, "ReaBeat");  // the Windows dialog template has no title

        appliedScale_ = contentScale();
        if (isDocked_)
        {
            SetWindowPos(hwnd_, nullptr, 0, 0, kBaseW, kBaseH,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        else
        {
            int left = 0, top = 0;
            const bool saved = loadFloatingBounds(left, top);
            sizeFloatingWindow(saved, left, top);
        }

        // Embed JUCE as child
        embedJuceComponent();

        if (isDocked_)
        {
            // Docked: register with REAPER's docker and activate the tab so
            // the user actually sees ReaBeat after toggling it on.
            if (DockWindowAddEx)
                DockWindowAddEx(hwnd_, "ReaBeat", "ReaBeat_dock", true);
            if (DockWindowActivate)
                DockWindowActivate(hwnd_);
        }
        else
        {
            // Floating: just show the popup window
            ShowWindow(hwnd_, SW_SHOW);
        }

        resizeJuceToFit();
        content_->setHostVisible(true);
    }

    void embedJuceComponent()
    {
#if defined(__linux__) || defined(__FreeBSD__)
        // Linux: SWELL HWND is not an X11 Window - JUCE needs a real X11 Window ID.
        // Use SWELL_CreateXBridgeWindow to create a native X11 child window inside
        // the SWELL dialog, then embed JUCE into that X11 window.
        if (SWELL_CreateXBridgeWindow)
        {
            RECT rc;
            GetClientRect(hwnd_, &rc);
            void* xwindow = nullptr;
            xbridgeHwnd_ = SWELL_CreateXBridgeWindow(hwnd_, &xwindow, &rc);
            if (xbridgeHwnd_ && xwindow)
            {
                content_->addToDesktop(0, xwindow);
                content_->setVisible(true);
                return;
            }
        }
        // Fallback: try direct embedding (may not render on Linux)
        content_->addToDesktop(0, (void*)hwnd_);
#else
        // macOS/Windows: SWELL HWND (NSView*/real HWND) works directly as parent
        content_->addToDesktop(0, (void*)hwnd_);
#endif
        content_->setVisible(true);
    }

    void resizeJuceToFit()
    {
        if (!hwnd_ || !content_) return;
        RECT rc;
        GetClientRect(hwnd_, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) return;

        // The component works in logical units: physical client size / scale
        const float scale = contentScale();
        const int lw = juce::roundToInt(static_cast<float>(w) / scale);
        const int lh = juce::roundToInt(static_cast<float>(h) / scale);

#if defined(__linux__) || defined(__FreeBSD__)
        if (xbridgeHwnd_)
            SetWindowPos(xbridgeHwnd_, NULL, 0, 0, w, h, SWP_NOZORDER | SWP_NOMOVE);
#endif

#ifdef _WIN32
        if (auto* peer = content_->getPeer())
        {
            HWND juceHwnd = (HWND)peer->getNativeHandle();
            if (juceHwnd)
                MoveWindow(juceHwnd, 0, 0, w, h, TRUE);
        }
        content_->setSize(lw, lh);
#else
        content_->setBounds(0, 0, lw, lh);
        // When window and scale change together the logical size stays the same
        // and setBounds() does nothing, so tell the native view explicitly
        if (auto* peer = content_->getPeer())
            peer->updateBounds();
#endif
    }

    static INT_PTR CALLBACK dlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        auto* self = reinterpret_cast<DockableWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));

        if (msg == WM_INITDIALOG)
        {
            self = reinterpret_cast<DockableWindow*>(lParam);
            SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)self);
            return 0;
        }

        if (!self) return 0;

        switch (msg)
        {
            case WM_SIZE:
                self->resizeJuceToFit();
                return 0;

            case WM_GETMINMAXINFO:
                if (self->hwnd_ && !self->isDocked_)
                    self->limitSize(*reinterpret_cast<MINMAXINFO*>(lParam));
                return 0;

            case WM_CLOSE:
                self->hide();
                return 0;

            case WM_DESTROY:
                // The docker can destroy the dialog without going through
                // destroy() - a stale hwnd_ would later be handed to
                // ShowWindow/DockWindowRemove/DestroyWindow (and the HWND
                // value can be reused by an unrelated window). The JUCE peer
                // lives inside this window: without detaching it the next
                // open would find a peer, skip creating one and stay blank.
                self->hwnd_ = nullptr;
                self->detachContent();
                SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
                return 0;
        }

        return 0;
    }

#ifdef _WIN32
    // docked=true:  WS_CHILD | DS_CONTROL (for DockWindowAddEx)
    // docked=false: WS_POPUP with frame (standalone floating window)
    static HWND createNativeDialog(HWND parent, DLGPROC proc, LPARAM param, bool docked)
    {
        #pragma pack(push, 4)
        struct { DLGTEMPLATE tmpl; WORD menu; WORD wndClass; WORD title; } dlg = {};
        #pragma pack(pop)

        if (docked)
        {
            dlg.tmpl.style = WS_CHILD | DS_CONTROL;
        }
        else
        {
            dlg.tmpl.style = WS_POPUP | WS_CAPTION | WS_SIZEBOX | WS_SYSMENU
                           | DS_MODALFRAME | WS_VISIBLE;
        }
        dlg.tmpl.cx = 500;
        dlg.tmpl.cy = 660;
        return CreateDialogIndirectParam(
            GetModuleHandle(nullptr), &dlg.tmpl, parent, proc, param);
    }
#else
    static void noopCreateFunc(HWND, int) {}

    static HWND createNativeDialog(HWND parent, DLGPROC proc, LPARAM param, bool /*docked*/)
    {
        static SWELL_DialogResourceIndex res = {
            nullptr, "ReaBeat",
            SWELL_DLG_WS_FLIPPED | SWELL_DLG_WS_OPAQUE | SWELL_DLG_WS_RESIZABLE,
            noopCreateFunc, 500, 660, nullptr
        };
        return SWELL_CreateDialog(&res, nullptr, parent, proc, param);
    }
#endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DockableWindow)
};
