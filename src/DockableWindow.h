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
    bool isDocked() const { return isDocked_; }
    MainComponent* getContent() const { return content_.get(); }
    HWND getHwnd() const { return hwnd_; }

    // After a UI scale change: a floating window grows or shrinks with the
    // content (otherwise the Apply button ends up below the window edge), a
    // docked one keeps the size the docker gives it.
    void relayoutContent()
    {
        const float scale = contentScale();
        if (hwnd_ && !isDocked_ && scale != appliedScale_)
        {
            RECT client{}, outer{};
            GetClientRect(hwnd_, &client);
            GetWindowRect(hwnd_, &outer);
            const float k = scale / appliedScale_ - 1.0f;
            const int dw = juce::roundToInt(static_cast<float>(client.right - client.left) * k);
            const int dh = juce::roundToInt(static_cast<float>(client.bottom - client.top) * k);
            outer.right += dw;
#ifdef __APPLE__
            outer.top -= dh;     // y points up: keep the title bar in place
#else
            outer.bottom += dh;
#endif
            fitToWorkArea(outer);
            SetWindowPos(hwnd_, nullptr, outer.left, outer.top,
                         outer.right - outer.left, outer.bottom - outer.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        appliedScale_ = scale;
        resizeJuceToFit();
    }

private:
    HWND hwnd_ = nullptr;
    std::unique_ptr<MainComponent> content_;  // survives hiding, docking and undocking
    bool isDocked_ = false;
    float appliedScale_ = 1.0f;  // UI scale the window size was made for

    // Designed client size at 100%
    static constexpr int kBaseW = 500;
    static constexpr int kBaseH = 660;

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
        saveFloatingBounds();
        ShowWindow(hwnd_, SW_HIDE);
        content_->setHostVisible(false);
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

    // Floating window size and position, kept across sessions as
    // "left top width height scale" (outer rect; the scale it was sized for)
    void saveFloatingBounds()
    {
        if (!hwnd_ || isDocked_ || !IsWindowVisible(hwnd_)) return;
#ifdef _WIN32
        if (IsIconic(hwnd_)) return;
#endif
        RECT r{};
        GetWindowRect(hwnd_, &r);
        if (r.right - r.left < 50 || r.bottom - r.top < 50) return;
        char buf[96];
        snprintf(buf, sizeof(buf), "%d %d %d %d %.2f", (int)r.left, (int)r.top,
                 (int)(r.right - r.left), (int)(r.bottom - r.top), appliedScale_);
        SetExtState("ReaBeat", "floatpos", buf, true);
    }

    static bool loadFloatingBounds(RECT& r, float scale)
    {
        const char* s = GetExtState("ReaBeat", "floatpos");
        int x = 0, y = 0, w = 0, h = 0;
        float savedScale = 0;
        if (!s || sscanf(s, "%d %d %d %d %f", &x, &y, &w, &h, &savedScale) != 5) return false;
        if (w < 100 || h < 100 || w > 20000 || h > 20000) return false;
        // The scale may have been changed while the window was docked
        if (savedScale >= 1.0f && savedScale <= 2.0f)
        {
            w = juce::roundToInt(static_cast<float>(w) * scale / savedScale);
            h = juce::roundToInt(static_cast<float>(h) * scale / savedScale);
        }
        r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
        return true;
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

        const float scale = contentScale();
        appliedScale_ = scale;

        if (isDocked_)
        {
            SetWindowPos(hwnd_, nullptr, 0, 0, kBaseW, kBaseH,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        else
        {
            RECT r{};
            int flags = SWP_NOZORDER | SWP_NOACTIVATE;
            if (!loadFloatingBounds(r, scale))
            {
                // Designed client size times the UI scale. SetWindowPos sets the
                // OUTER rect, so on Windows grow it by the window frame first.
                RECT size = {0, 0, juce::roundToInt(kBaseW * scale), juce::roundToInt(kBaseH * scale)};
#ifdef _WIN32
                AdjustWindowRect(&size, static_cast<DWORD>(GetWindowLongPtr(hwnd_, GWL_STYLE)), FALSE);
#endif
                GetWindowRect(hwnd_, &r);
#ifdef __APPLE__
                r.top = r.bottom - (size.bottom - size.top);
#else
                r.bottom = r.top + (size.bottom - size.top);
#endif
                r.right = r.left + (size.right - size.left);
#if defined(__linux__) || defined(__FreeBSD__)
                flags |= SWP_NOMOVE;  // first time: let the window manager place it
#endif
            }
            fitToWorkArea(r);
            SetWindowPos(hwnd_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, flags);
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
