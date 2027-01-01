#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <functional>
#include "BeatGaps.h"
#include "SourceRange.h"

// Interactive waveform editor with beat markers, zoom/scroll, and beat editing.
// Professional musicians can add, delete, drag beats, and toggle downbeat status.
//
// Navigation:
//   Scroll wheel        = zoom (centered on cursor)
//   Shift + scroll      = horizontal pan
//   Trackpad swipe      = horizontal pan
//   Click               = seek to position in REAPER
//
// Beat editing:
//   Hover near beat     = highlight + resize cursor
//   Drag beat           = adjust position (ghost shows original)
//   Double-click empty  = add new beat
//   Double-click beat   = toggle downbeat status
//   Right-click beat    = delete beat

class WaveformView : public juce::Component,
                     public juce::Timer,
                     public juce::TooltipClient
{
public:
    WaveformView();

    void setData(const std::vector<float>& peaks,  // RMS envelope (100/sec, 0-1)
                 const std::vector<float>& beats,
                 const std::vector<float>& downbeats,
                 float from, float to,         // the part of the source that is shown
                 int meterId = 1,
                 bool edited = false);  // the beats were changed by hand before
    // New bars for the same beats (time signature changed). Keeps zoom, mode
    // and undo history; the change itself can be undone if it is a step of its
    // own. meterId is the owner's name for the meter and comes back through
    // onStepRestored.
    void setMeter(const std::vector<float>& downbeats, int meterId, bool undoStep = true);

    // The item plays less of it now: only that part is shown, hit and searched for gaps.
    // Nothing is lost, the item can become longer again.
    void setShown(float from, float to);

    void setItemInfo(double itemPos, double takeOffset, double playrate);
    // Set REAPER stretch markers for display + seek correction.
    // srcPositions: source time (for display), pairs: src/dst (for seek interpolation)
    void setReaperMarkers(const std::vector<float>& srcPositions,
                          const std::vector<std::pair<double,double>>& pairs);
    void clear();
    // The playhead timer runs only while active (window visible) and data is shown
    void setActive(bool active);
    void zoomToFit();

    // Callback: playhead crossed a beat during playback (param: isDownbeat)
    std::function<void(bool)> onBeatCrossed;

    // Callback: user edited beats - receives updated beats and downbeats (beat mode)
    std::function<void(const std::vector<float>&, const std::vector<float>&)> onBeatsEdited;

    // Undo/redo brought back beats of another meter; onBeatsEdited follows
    // Undo and redo, before onBeatsEdited: beats, downbeats, meterId and the
    // BPM (setBarsBpm) the restored bars were counted at
    std::function<void(const std::vector<float>&, const std::vector<float>&, int, double)> onStepRestored;
    // Cmd+Z / Cmd+Shift+Z, asked before the edit history. True = the owner
    // undid (redid) something newer than the edits made here.
    std::function<bool(bool redo)> onUndoRequested;
    std::function<void(bool redo, bool done)> onUndoDone;   // done = false: there was nothing

    // Callbacks: direct REAPER stretch marker editing (marker mode)
    std::function<void(float srcTime)> onMarkerAdd;
    std::function<void(float oldSrc, float newSrc)> onMarkerMove;
    std::function<void(float srcTime)> onMarkerDelete;

    // Callback: user pressed Enter in waveform (triggers Apply)
    std::function<void()> onApplyRequested;

    // Navigate to the next gap (N key, see BeatGaps.h). Returns false if there is none.
    bool scrollToNextGap();
    std::function<void()> onNoGaps;  // N was pressed, but there is none
    int numGaps() const { return static_cast<int>(gaps().size()); }

    // Callback: mode, mouse or gaps changed, i.e. what the help line says
    std::function<void()> onHelpChanged;
    bool isOverBeat() const { return hoveredBeatIdx_ >= 0; }

    // The beats differ from what the detection (or setMeter) gave
    bool isEdited() const { return beatsEdited_; }
    // Is there a step left in the edit history shown now?
    bool canRestore(bool redo) const { return markerEditMode_ || !(redo ? redoStack_ : undoStack_).empty(); }

    // Flash at position (visual feedback after marker add/delete)
    void triggerFlash(float position);

    // BPM for grid overlay in marker mode (set after detection)
    void setGridBpm(float bpm, float firstBeat);
    void setBarsBpm(double bpm) { barsBpm_ = bpm; }  // kept in every undo step

    // Snap time to nearest RMS peak within +/-windowSec
    float snapToPeak(float time, float windowSec = 0.030f) const;

    // Marker edit mode: after Apply, edits go directly to REAPER markers. The
    // BEATS | MARKERS switch in the corner changes it as well.
    void setMarkerEditMode(bool enabled);
    bool isMarkerEditMode() const { return markerEditMode_; }
    bool isDraggingMarker() const { return dragMarkerIdx_ >= 0; }

    // True from mouseDown near a beat/marker until mouseUp - includes the
    // pre-threshold phase before a drag commits. External marker re-reads
    // must be deferred while this is true, or the pending drag index goes
    // stale against a replaced vector (out-of-bounds on drag start).
    bool isMouseGestureActive() const
    {
        return dragMarkerIdx_ >= 0 || dragBeatIdx_ >= 0 || potentialDragIdx_ >= 0;
    }

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    void mouseExit(const juce::MouseEvent& e) override;
    juce::String getTooltip() override;
    bool keyPressed(const juce::KeyPress& key) override;
    void timerCallback() override;

private:
    friend struct UiTestAccess;  // automated UI tests (TestUiHooks.cpp)

    // Audio data
    std::vector<float> peaks_;
    std::vector<float> beats_;       // mutable: user can edit
    std::vector<float> downbeats_;   // mutable: user can edit
    // REAPER stretch markers: source positions (for display) + pairs (for seek)
    std::vector<float> reaperMarkers_;
    struct StretchPair { double src; double dst; };
    std::vector<StretchPair> stretchPairs_; // sorted by src
    float from_ = 0, to_ = 0;  // what is shown when zoomed out, in source time
    double length() const { return static_cast<double>(to_) - from_; }
    bool isZoomed() const { return hasData_ && viewDuration_ < length() - 0.01; }
    bool isShown(float time) const { return time >= firstShown() && time <= to_ + 0.001f; }
    // A beat just before the item belongs to it and is drawn at its start (timeToX)
    float firstShown() const { return from_ - static_cast<float>(kJustBefore); }
    float firstVisible() const { return viewStart_ <= from_ ? firstShown() : static_cast<float>(viewStart_ - 0.01); }
    std::vector<int> barNumbers_;  // as painted, for the UI tests
    float peaksFrom_ = 0, peaksTo_ = 0;  // the part the peaks cover
    double peaksPerSec() const { return static_cast<double>(peaks_.size()) / (static_cast<double>(peaksTo_) - peaksFrom_); }
    // The view inside from_..to_
    double clampedStart(double start) const { return std::max(std::min(start, to_ - viewDuration_), static_cast<double>(from_)); }
    bool hasData_ = false;
    bool active_ = false;
    void updateTimer();

    // Item timeline (REAPER seek + playhead)
    double itemPos_ = 0;
    double takeOffset_ = 0;
    double playrate_ = 1.0;
    float playheadPos_ = -1;
    int lastBeatIdx_ = -1;

    // Zoom and scroll
    double viewStart_ = 0.0;
    double viewDuration_ = 0.0;
    bool followPlayhead_ = true;  // auto-scroll to keep playhead visible
    bool wasPlaying_ = false;     // for play-start edge detection
    bool beatsCulled_ = false;    // paint hid beat lines (too dense) - block hit-tests

    // Beat interaction (beat mode)
    int hoveredBeatIdx_ = -1;
    int dragBeatIdx_ = -1;
    int dragDownbeatIdx_ = -1;
    bool dragIsDownbeat_ = false;
    float dragOriginalTime_ = 0;
    bool beatsEdited_ = false;

    // Marker interaction (marker mode)
    bool markerEditMode_ = false;
    int hoveredMarkerIdx_ = -1;
    int dragMarkerIdx_ = -1;
    float dragMarkerOriginalTime_ = 0;
    int dragStretchPairIdx_ = -1;     // corresponding stretchPairs_ entry during drag
    double dragStretchPairOrigDst_ = 0;
    float cursorX_ = -1;  // mouse cursor X for crosshair line

    // Flash feedback after marker add/delete
    float flashPosition_ = -1;
    uint32_t flashTimestamp_ = 0;

    // Grid overlay (marker mode)
    float gridBpm_ = 0;
    float gridFirstBeat_ = 0;

    // Click vs drag disambiguation (3px threshold)
    int potentialDragIdx_ = -1;
    float mouseDownX_ = 0;
    float mouseDownY_ = 0;
    bool didDrag_ = false;

    // View navigation gestures (middle-mouse pan, scrollbar thumb drag)
    bool middlePanning_ = false;
    bool scrollbarDragging_ = false;
    float navStartX_ = 0;
    double navStartViewStart_ = 0;

    // BEATS | MARKERS switch, there when the take has stretch markers
    bool hasSwitch() const { return hasData_ && (markerEditMode_ || !stretchPairs_.empty()); }
    juce::Rectangle<int> switchPart(bool markers) const;  // empty without a switch
    juce::Rectangle<int> switchArea() const { return switchPart(false).getUnion(switchPart(true)); }
    bool overSwitch_ = false;     // the mouse is over it
    bool onSwitch_ = false;       // the pressed button went down on it
    void setHoveredBeat(int idx);

    // Undo/redo for beat edits
    struct BeatSnapshot { std::vector<float> beats, downbeats; int meterId; double bpm; bool edited; };
    double barsBpm_ = 0.0;
    int meterId_ = 1;
    void restoreFrom(std::vector<BeatSnapshot>& from, std::vector<BeatSnapshot>& to);
    std::vector<BeatSnapshot> undoStack_;
    std::vector<BeatSnapshot> redoStack_;
    static constexpr int kMaxUndo = 50;
    void pushUndoState();

    // Helpers
    float timeToX(double time) const;
    double xToTime(float x) const;
    int findNearestBeat(float x, float maxDistPx = 8.0f) const;
    bool isBeatDownbeat(int beatIdx) const;
    void repaintColumn(float x, float halfWidth = 2.0f);  // a full-height strip

    // Suspected missing beats (BeatGaps.h). Computed when needed after a change
    // (gapsDirty_), not on every paint.
    const std::vector<BeatGap>& gaps() const;
    mutable std::vector<BeatGap> gaps_;
    mutable bool gapsDirty_ = true;
    void notifyBeatsEdited();
    double srcTimeToTimeline(double srcTime) const; // accounts for stretch markers
    double timelineToSrcTime(double timeline) const; // inverse (playhead)
    int findNearestReaperMarker(float x, float maxDistPx = 8.0f) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WaveformView)
};
