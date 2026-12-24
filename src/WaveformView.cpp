#include "WaveformView.h"
#include "ReaperApi.h"  // REAPER API (minimal function set)

#include <algorithm>
#include <cmath>

// Layout
static constexpr float kRulerH = 16.0f;
static constexpr float kScrollH = 3.0f;
// Hit-test radius around a beat / stretch marker line in pixels.
// 8 px was too tight in clustered passages (fast BPM at low zoom) - users
// reported beats that wouldn't grab unless you clicked exactly on the line.
// 12 px keeps a reasonable click target without making picking ambiguous.
static constexpr float kBeatHitPx = 12.0f;
static constexpr double kMinViewSec = 0.5;

// Theme - matches ReaBeat dark + gold
namespace WC {
    static const juce::Colour bg         {0xff141414};
    static const juce::Colour bgRound    {0xff1a1a1a};
    static const juce::Colour waveFill   {0xff454545};
    static const juce::Colour waveEdge   {0xff585858};
    static const juce::Colour center     {0x14ffffff};
    static const juce::Colour gold       {0xffc8a040};
    static const juce::Colour goldLine   {0xa0c8a040};  // beats and markers with room between them
    static const juce::Colour goldClose  {0x88c8a040};  // close together, 3:1 on the background
    static const juce::Colour goldDense  {0x60c8a040};  // so close that they are a pattern, not lines to edit
    static const juce::Colour goldBright {0xb0c8a040};
    static const juce::Colour goldGhost  {0x18c8a040};
    static const juce::Colour ruleDiv    {0xff2a2a2a};
    static const juce::Colour ruleTick   {0xff3a3a3a};
    static const juce::Colour ruleText   {0xffa0a0a0};
    static const juce::Colour noData     {0xff383838};
    static const juce::Colour playhead   {0xddffffff};
    static const juce::Colour scrollTrack{0xff1e1e1e};
    static const juce::Colour scrollThumb{0x50c8a040};
}

// Beat <-> downbeat / marker association tolerance
static constexpr float kMatchSec = 0.025f;
// Lines closer together than this merge into a solid block: draw fewer
static constexpr int kMinLinePx = 3;
// Closer than this, lines are drawn dimmer so that the waveform stays visible
static constexpr float kDenseLinePx = 12.0f, kVeryDenseLinePx = 6.0f;
static constexpr float kDenseBarPx = 10.0f, kVeryDenseBarPx = 5.0f;

static juce::Colour lineColour(float spacing)
{
    return spacing >= kDenseLinePx ? WC::goldLine : spacing >= kVeryDenseLinePx ? WC::goldClose : WC::goldDense;
}

static juce::Font smallFont() { return juce::FontOptions(11.0f); }
static juce::Font switchFont() { return juce::FontOptions(11.0f, juce::Font::bold); }

// Index of an element within kMatchSec of t in a sorted vector, or -1
static int findMatch(const std::vector<float>& sorted, float t)
{
    auto it = std::upper_bound(sorted.begin(), sorted.end(), t - kMatchSec);
    return it != sorted.end() && std::abs(*it - t) < kMatchSec
         ? static_cast<int>(std::distance(sorted.begin(), it)) : -1;
}

// ============================================================
//  Construction / data
// ============================================================

WaveformView::WaveformView()
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setWantsKeyboardFocus(true);
}

void WaveformView::setData(const std::vector<float>& peaks,
                            const std::vector<float>& beats,
                            const std::vector<float>& downbeats,
                            float duration, int meterId, bool edited)
{
    meterId_ = meterId;
    peaks_ = peaks;
    beats_ = beats;
    downbeats_ = downbeats;
    gapsDirty_ = true;
    duration_ = duration;
    hasData_ = !peaks.empty() && duration > 0;

    viewStart_ = 0.0;
    viewDuration_ = duration;
    lastBeatIdx_ = -1;
    hoveredBeatIdx_ = -1;
    dragBeatIdx_ = -1;
    dragDownbeatIdx_ = -1;
    dragIsDownbeat_ = false;
    potentialDragIdx_ = -1;
    didDrag_ = false;
    beatsEdited_ = edited;
    updateTimer();
    markerEditMode_ = false;
    hoveredMarkerIdx_ = -1;
    dragMarkerIdx_ = -1;
    dragStretchPairIdx_ = -1;
    undoStack_.clear();
    redoStack_.clear();
    if (onHelpChanged) onHelpChanged();
    repaint();
}

void WaveformView::setMeter(const std::vector<float>& downbeats, int meterId, bool undoStep)
{
    if (undoStep) pushUndoState();
    downbeats_ = downbeats;
    meterId_ = meterId;
    repaint();
}

void WaveformView::setItemInfo(double itemPos, double takeOffset, double playrate)
{
    itemPos_ = itemPos;
    takeOffset_ = takeOffset;
    playrate_ = (playrate > 0) ? playrate : 1.0;
}

void WaveformView::setActive(bool active)
{
    active_ = active;
    updateTimer();
}

void WaveformView::updateTimer()
{
    if (!active_ || !hasData_)
        stopTimer();
    else if (!isTimerRunning())
        startTimer(50);
}

void WaveformView::setReaperMarkers(const std::vector<float>& srcPositions,
                                     const std::vector<std::pair<double,double>>& pairs)
{
    // Called about once a second in marker mode, mostly without a change
    const bool same = reaperMarkers_ == srcPositions
        && std::equal(stretchPairs_.begin(), stretchPairs_.end(), pairs.begin(), pairs.end(),
                      [](const StretchPair& a, const std::pair<double, double>& b)
                      { return a.src == b.first && a.dst == b.second; });
    if (same) return;

    reaperMarkers_ = srcPositions;
    stretchPairs_.clear();
    stretchPairs_.reserve(pairs.size());
    for (auto& [src, dst] : pairs)
        stretchPairs_.push_back({src, dst});
    repaint();
}

void WaveformView::clear()
{
    peaks_.clear();
    beats_.clear();
    downbeats_.clear();
    gapsDirty_ = true;
    reaperMarkers_.clear();
    stretchPairs_.clear();
    markerEditMode_ = false;
    hoveredMarkerIdx_ = -1;
    dragMarkerIdx_ = -1;
    duration_ = 0;
    hasData_ = false;
    playheadPos_ = -1;
    lastBeatIdx_ = -1;
    hoveredBeatIdx_ = -1;
    dragBeatIdx_ = -1;
    dragDownbeatIdx_ = -1;
    dragIsDownbeat_ = false;
    dragStretchPairIdx_ = -1;
    potentialDragIdx_ = -1;
    didDrag_ = false;
    middlePanning_ = false;
    scrollbarDragging_ = false;
    beatsEdited_ = false;
    undoStack_.clear();
    redoStack_.clear();
    viewStart_ = 0;
    viewDuration_ = 0;
    stopTimer();
    repaint();
}

void WaveformView::zoomToFit()
{
    if (duration_ > 0)
    {
        viewStart_ = 0.0;
        viewDuration_ = duration_;
        repaint();
    }
}

// ============================================================
//  Coordinate helpers
// ============================================================

float WaveformView::timeToX(double time) const
{
    if (viewDuration_ <= 0) return 0.0f;
    return static_cast<float>((time - viewStart_) / viewDuration_ * getWidth());
}

double WaveformView::xToTime(float x) const
{
    if (getWidth() <= 0) return viewStart_;
    return viewStart_ + static_cast<double>(x) / getWidth() * viewDuration_;
}

int WaveformView::findNearestBeat(float x, float maxDistPx) const
{
    int nearest = -1;
    float best = maxDistPx;
    for (int i = 0; i < static_cast<int>(beats_.size()); ++i)
    {
        float bx = timeToX(beats_[i]);
        float d = std::abs(bx - x);
        if (d < best) { best = d; nearest = i; }
    }
    if (nearest < 0) return nearest;

    // In a gap (red) the middle belongs to the missing beat, however narrow the
    // gap is on the screen: there a beat is caught only within a quarter of it
    const int other = nearest + (x < timeToX(beats_[nearest]) ? -1 : 1);
    if (other < 0 || other >= static_cast<int>(beats_.size())) return nearest;
    const auto& ends = gaps().endBeats;
    if (std::find(ends.begin(), ends.end(), std::max(nearest, other)) == ends.end()) return nearest;
    return best <= std::abs(timeToX(beats_[other]) - timeToX(beats_[nearest])) / 4 ? nearest : -1;
}

bool WaveformView::isBeatDownbeat(int beatIdx) const
{
    if (beatIdx < 0 || beatIdx >= static_cast<int>(beats_.size()))
        return false;
    return findMatch(downbeats_, beats_[beatIdx]) >= 0;
}

void WaveformView::repaintColumn(float x, float halfWidth)
{
    if (x + halfWidth < 0 || x - halfWidth > static_cast<float>(getWidth())) return;
    repaint(static_cast<int>(std::floor(x - halfWidth)), 0,
            static_cast<int>(std::ceil(halfWidth * 2)) + 2, getHeight());
}

const WaveformView::Gaps& WaveformView::gaps() const
{
    if (!gapsDirty_) return gaps_;
    gapsDirty_ = false;
    gaps_ = {};
    if (beats_.size() < 4) return gaps_;

    std::vector<float> intervals;
    intervals.reserve(beats_.size());
    for (size_t i = 1; i < beats_.size(); ++i)
        intervals.push_back(beats_[i] - beats_[i - 1]);
    auto mid = intervals.begin() + static_cast<std::ptrdiff_t>(intervals.size() / 2);
    std::nth_element(intervals.begin(), mid, intervals.end());
    gaps_.median = *mid;

    const float threshold = gaps_.median * 1.35f;
    for (size_t i = 1; i < beats_.size(); ++i)
        if (beats_[i] - beats_[i - 1] > threshold)
            gaps_.endBeats.push_back(static_cast<int>(i));
    return gaps_;
}

void WaveformView::notifyBeatsEdited()
{
    beatsEdited_ = true;
    gapsDirty_ = true;
    if (onBeatsEdited) onBeatsEdited(beats_, downbeats_);
    if (onHelpChanged) onHelpChanged();
}

juce::Rectangle<int> WaveformView::switchPart(bool markers) const
{
    if (!hasSwitch()) return {};
    const auto font = switchFont();
    const int beatsW = juce::GlyphArrangement::getStringWidthInt(font, "BEATS") + 14;
    const int markersW = juce::GlyphArrangement::getStringWidthInt(font, "MARKERS") + 14;
    const juce::Rectangle<int> all(getWidth() - 6 - beatsW - markersW, 5, beatsW + markersW, 18);
    return markers ? all.withTrimmedLeft(beatsW) : all.withWidth(beatsW);
}

juce::String WaveformView::getTooltip()
{
    return overSwitch_ ? "BEATS: edit the detected beats, then Apply again. "
                         "MARKERS: edit the stretch markers in REAPER directly."
                       : juce::String();
}

void WaveformView::setHoveredBeat(int idx)
{
    if (idx == hoveredBeatIdx_) return;
    hoveredBeatIdx_ = idx;
    if (onHelpChanged) onHelpChanged();
    repaint();
}

int WaveformView::findNearestReaperMarker(float x, float maxDistPx) const
{
    int nearest = -1;
    float best = maxDistPx;
    for (int i = 0; i < static_cast<int>(reaperMarkers_.size()); ++i)
    {
        float mx = timeToX(reaperMarkers_[i]);
        float d = std::abs(mx - x);
        if (d < best) { best = d; nearest = i; }
    }
    return nearest;
}

void WaveformView::setMarkerEditMode(bool enabled)
{
    // Mode can change mid-gesture (Enter triggers Apply during a drag).
    // An active beat drag must be finalized - clearing the index without
    // the sort would leave beats_ permanently unsorted, breaking every
    // lower_bound/upper_bound consumer (rendering, beat crossing).
    if (dragBeatIdx_ >= 0)
    {
        std::sort(beats_.begin(), beats_.end());
        std::sort(downbeats_.begin(), downbeats_.end());
        notifyBeatsEdited();
    }
    markerEditMode_ = enabled;
    hoveredBeatIdx_ = -1;
    hoveredMarkerIdx_ = -1;
    dragBeatIdx_ = -1;
    dragDownbeatIdx_ = -1;
    dragIsDownbeat_ = false;
    dragMarkerIdx_ = -1;
    dragStretchPairIdx_ = -1;
    potentialDragIdx_ = -1;
    if (onHelpChanged) onHelpChanged();
    repaint();
}

bool WaveformView::scrollToNextGap()
{
    const auto& g = gaps();
    if (g.endBeats.empty()) return false;
    const float median = g.median;

    // Next gap after the view centre. Compare the beat the gap STARTS with:
    // the end of the gap being shown is always past the centre, so N would
    // find the same gap again and never advance.
    const float viewCenter = static_cast<float>(viewStart_ + viewDuration_ * 0.5);
    int startIdx = g.endBeats.front();  // wrap around
    for (int i : g.endBeats)
        if (beats_[i - 1] > viewCenter) { startIdx = i; break; }

    // Zoom to show gap with 1 beat context on each side
    float gapStart = beats_[startIdx - 1];
    float gapEnd = beats_[startIdx];
    float context = median;
    viewStart_ = std::max(0.0, static_cast<double>(gapStart - context));
    viewDuration_ = static_cast<double>(gapEnd + context) - viewStart_;
    viewDuration_ = std::min(viewDuration_, static_cast<double>(duration_));
    followPlayhead_ = false;
    repaint();
    return true;
}

void WaveformView::triggerFlash(float position)
{
    flashPosition_ = position;
    flashTimestamp_ = juce::Time::getMillisecondCounter();
    repaint();
}

void WaveformView::setGridBpm(float bpm, float firstBeat)
{
    if (gridBpm_ == bpm && gridFirstBeat_ == firstBeat) return;
    gridBpm_ = bpm;
    gridFirstBeat_ = firstBeat;
    if (markerEditMode_) repaint();
}

float WaveformView::snapToPeak(float time, float windowSec) const
{
    if (peaks_.empty() || duration_ <= 0) return time;

    float peaksPerSec = static_cast<float>(peaks_.size()) / duration_;
    int center = static_cast<int>(time * peaksPerSec);
    int range = static_cast<int>(windowSec * peaksPerSec);
    int best = center;
    float bestVal = 0;

    for (int i = std::max(0, center - range);
         i <= std::min(static_cast<int>(peaks_.size()) - 1, center + range); ++i)
    {
        if (peaks_[i] > bestVal)
        {
            bestVal = peaks_[i];
            best = i;
        }
    }
    return static_cast<float>(best) / peaksPerSec;
}

double WaveformView::srcTimeToTimeline(double srcTime) const
{
    // Convert source audio time to REAPER timeline position.
    // Without stretch markers: linear formula.
    // With stretch markers: snap to nearest marker or interpolate.

    if (stretchPairs_.size() >= 2)
    {
        // srcpos and detection time share one coordinate space (both are
        // source-absolute) - no takeOffset term here
        double s = srcTime;

        // Snap to nearest stretch marker if close.
        // Tolerance = half the minimum marker spacing (always catches nearest
        // without ambiguity, even when neural beats differ from grid positions).
        double snapDist = 0.25; // fallback
        {
            double minSpacing = 999;
            for (size_t i = 1; i < stretchPairs_.size(); ++i)
            {
                double d = stretchPairs_[i].src - stretchPairs_[i - 1].src;
                if (d > 0.01 && d < minSpacing) minSpacing = d;
            }
            if (minSpacing < 999) snapDist = minSpacing * 0.5;
        }
        double bestDist = snapDist;
        double bestDst = 0;
        bool found = false;  // not a dst sentinel: dst may be negative
        for (auto& sp : stretchPairs_)
        {
            double d = std::abs(sp.src - s);
            if (d < bestDist)
            {
                bestDist = d;
                bestDst = sp.dst;
                found = true;
            }
            if (sp.src > s + snapDist) break; // sorted, no need to check further
        }

        if (found)
            return itemPos_ + (bestDst - takeOffset_) / playrate_;

        // Interpolate between markers for positions not near any marker
        // Outside the markers the audio runs unstretched: extrapolate 1:1,
        // the exact inverse of timelineToSrcTime
        if (s <= stretchPairs_.front().src)
        {
            double dst = stretchPairs_.front().dst - (stretchPairs_.front().src - s);
            return itemPos_ + (dst - takeOffset_) / playrate_;
        }

        if (s >= stretchPairs_.back().src)
        {
            double dst = stretchPairs_.back().dst + (s - stretchPairs_.back().src);
            return itemPos_ + (dst - takeOffset_) / playrate_;
        }

        for (size_t i = 0; i + 1 < stretchPairs_.size(); ++i)
        {
            if (s >= stretchPairs_[i].src && s < stretchPairs_[i + 1].src)
            {
                double srcSpan = stretchPairs_[i + 1].src - stretchPairs_[i].src;
                double frac = (srcSpan > 0) ? (s - stretchPairs_[i].src) / srcSpan : 0;
                double dstSpan = stretchPairs_[i + 1].dst - stretchPairs_[i].dst;
                double dst = stretchPairs_[i].dst + frac * dstSpan;
                return itemPos_ + (dst - takeOffset_) / playrate_;
            }
        }
    }

    // Fallback: linear
    return itemPos_ + (srcTime - takeOffset_) / playrate_;
}

double WaveformView::timelineToSrcTime(double timeline) const
{
    // Inverse of srcTimeToTimeline - maps a REAPER timeline position back
    // to source audio time. With stretch markers active the linear inverse
    // is wrong by the local stretch amount, which made the drawn playhead
    // (and beat-flash timing) drift off the audio actually playing.
    double p = (timeline - itemPos_) * playrate_ + takeOffset_;  // pos space

    if (stretchPairs_.size() >= 2)
    {
        if (p <= stretchPairs_.front().dst)
            return stretchPairs_.front().src + (p - stretchPairs_.front().dst);
        if (p >= stretchPairs_.back().dst)
            return stretchPairs_.back().src + (p - stretchPairs_.back().dst);

        for (size_t i = 0; i + 1 < stretchPairs_.size(); ++i)
        {
            if (p >= stretchPairs_[i].dst && p < stretchPairs_[i + 1].dst)
            {
                double dstSpan = stretchPairs_[i + 1].dst - stretchPairs_[i].dst;
                double frac = (dstSpan > 0) ? (p - stretchPairs_[i].dst) / dstSpan : 0;
                double srcSpan = stretchPairs_[i + 1].src - stretchPairs_[i].src;
                return stretchPairs_[i].src + frac * srcSpan;
            }
        }
    }

    return p;  // no markers: pos == source time
}

void WaveformView::pushUndoState()
{
    undoStack_.push_back({beats_, downbeats_, meterId_, beatsEdited_});
    if (static_cast<int>(undoStack_.size()) > kMaxUndo)
        undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

void WaveformView::restoreFrom(std::vector<BeatSnapshot>& from, std::vector<BeatSnapshot>& to)
{
    if (from.empty()) return;
    to.push_back({beats_, downbeats_, meterId_, beatsEdited_});
    auto snap = std::move(from.back());
    from.pop_back();
    beats_ = std::move(snap.beats);
    downbeats_ = std::move(snap.downbeats);
    hoveredBeatIdx_ = -1;
    const bool edited = snap.edited;
    if (meterId_ != snap.meterId)
    {
        meterId_ = snap.meterId;
        if (onMeterRestored) onMeterRestored(meterId_);
    }
    notifyBeatsEdited();
    beatsEdited_ = edited;
    repaint();
}

bool WaveformView::keyPressed(const juce::KeyPress& key)
{
    // JUCE reports letters in upper case on macOS and Windows, but as typed on
    // Linux, where N and Ctrl+Z therefore never matched
    const int code = key.getKeyCode();
    const int letter = code >= 'a' && code <= 'z' ? code - 'a' + 'A' : code;

    // Space = REAPER play/stop (works in both modes)
    if (key.getKeyCode() == juce::KeyPress::spaceKey)
    {
        if (Main_OnCommand)
            Main_OnCommand(40044, 0);  // Transport: Play/Stop
        return true;
    }

    // Enter = Apply action
    if (key.getKeyCode() == juce::KeyPress::returnKey)
    {
        if (onApplyRequested)
            onApplyRequested();
        return true;
    }

    // N = scroll to next gap
    if (letter == 'N' && !key.getModifiers().isCommandDown())
    {
        if (!scrollToNextGap() && onNoGaps) onNoGaps();
        return true;
    }

    if (letter == 'Z' && key.getModifiers().isCommandDown())
    {
        const bool redo = key.getModifiers().isShiftDown();
        // Not in the middle of a drag: its index would go stale
        if (isMouseGestureActive() || (onUndoRequested && onUndoRequested(redo))) return true;
        if (markerEditMode_) Main_OnCommand(redo ? 40030 : 40029, 0);  // markers live in REAPER
        else if (redo)       restoreFrom(redoStack_, undoStack_);
        else                 restoreFrom(undoStack_, redoStack_);
        return true;
    }

    return false;
}

// ============================================================
//  Paint
// ============================================================

void WaveformView::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    float w = bounds.getWidth();
    float fullH = bounds.getHeight();

    bool isZoomed = hasData_ && (viewDuration_ < duration_ - 0.01);
    float scrollH = isZoomed ? kScrollH : 0.0f;
    float waveH = fullH - kRulerH - scrollH;
    float cx = waveH * 0.5f;

    // Background
    g.setColour(WC::bgRound);
    g.fillRoundedRectangle(bounds, 4.0f);

    if (!hasData_ || w < 2.0f || viewDuration_ <= 0)
    {
        g.setColour(WC::noData);
        g.setFont(juce::FontOptions(11.0f));
        g.drawText("No waveform data", bounds, juce::Justification::centred);
        return;
    }

    float peaksPerSec = static_cast<float>(peaks_.size()) / duration_;
    int peakSize = static_cast<int>(peaks_.size());
    float peaksPerPx = peaksPerSec * static_cast<float>(viewDuration_) / w;

    // ---- Waveform ----
    {
        // Only the part being repainted (the playhead and the mouse cursor
        // invalidate narrow strips)
        const auto clip = g.getClipBounds();
        const int pxStart = std::max(0, clip.getX() - 2);
        const int pxEnd = std::min(static_cast<int>(w), clip.getRight() + 2);

        juce::Path waveTop, waveBot;
        waveTop.startNewSubPath(static_cast<float>(pxStart), cx);
        waveBot.startNewSubPath(static_cast<float>(pxStart), cx);

        for (int px = pxStart; px < pxEnd; ++px)
        {
            double t = viewStart_ + (static_cast<double>(px) / w) * viewDuration_;
            float peakF = static_cast<float>(t * peaksPerSec);
            float val;

            if (peaksPerPx >= 2.0f)
            {
                // Zoomed out - take max in range so peaks aren't lost
                int center = static_cast<int>(peakF);
                int range = std::max(1, static_cast<int>(peaksPerPx * 0.5f));
                float maxV = 0.0f;
                for (int r = -range; r <= range; ++r)
                {
                    int idx = center + r;
                    if (idx >= 0 && idx < peakSize)
                        maxV = std::max(maxV, peaks_[idx]);
                }
                val = maxV;
            }
            else
            {
                // Zoomed in - linear interpolation for smooth curve
                int i0 = std::clamp(static_cast<int>(peakF), 0, peakSize - 1);
                int i1 = std::clamp(i0 + 1, 0, peakSize - 1);
                float frac = peakF - static_cast<float>(i0);
                val = peaks_[i0] * (1.0f - frac) + peaks_[i1] * frac;
            }

            float amp = val * (waveH * 0.44f);
            waveTop.lineTo(static_cast<float>(px), cx - amp);
            waveBot.lineTo(static_cast<float>(px), cx + amp);
        }

        waveTop.lineTo(static_cast<float>(pxEnd), cx);  waveTop.closeSubPath();
        waveBot.lineTo(static_cast<float>(pxEnd), cx);  waveBot.closeSubPath();

        g.setColour(WC::waveFill);
        g.fillPath(waveTop);
        g.fillPath(waveBot);

        g.setColour(WC::waveEdge);
        g.strokePath(waveTop, juce::PathStrokeType(0.5f));
        g.strokePath(waveBot, juce::PathStrokeType(0.5f));
    }

    // Center line
    g.setColour(WC::center);
    g.drawHorizontalLine(static_cast<int>(cx), 0.0f, w);

    // In marker edit mode, draw beats as dim reference + grid overlay
    if (markerEditMode_)
    {
        // Dim neural beat reference lines
        auto visStart = std::lower_bound(beats_.begin(), beats_.end(),
                                         static_cast<float>(viewStart_ - 0.01));
        auto visEnd = std::upper_bound(beats_.begin(), beats_.end(),
                                       static_cast<float>(viewStart_ + viewDuration_ + 0.01));
        g.setColour(juce::Colour(0x18808080));
        int lastRefX = -kMinLinePx;
        for (auto it = visStart; it != visEnd; ++it)
        {
            const int ix = static_cast<int>(timeToX(*it));
            if (ix - lastRefX < kMinLinePx) continue;
            lastRefX = ix;
            g.drawVerticalLine(ix, 8.0f, waveH - 8.0f);
        }

        // Regular grid overlay (expected beat positions from BPM)
        if (gridBpm_ > 0 && gridFirstBeat_ >= 0)
        {
            float beatInterval = 60.0f / gridBpm_;
            float tStart = static_cast<float>(viewStart_);
            float tEnd = static_cast<float>(viewStart_ + viewDuration_);

            // Find first grid beat in view
            int nStart = std::max(0, static_cast<int>(std::ceil((tStart - gridFirstBeat_) / beatInterval)));
            int nEnd = static_cast<int>(std::floor((tEnd - gridFirstBeat_) / beatInterval));

            g.setColour(juce::Colour(0x50409dc8));  // teal
            const double spacingPx = beatInterval / viewDuration_ * w;
            const int step = std::max(1, static_cast<int>(std::ceil(kMinLinePx / spacingPx)));
            for (int n = nStart; n <= nEnd; n += step)
            {
                float t = gridFirstBeat_ + static_cast<float>(n) * beatInterval;
                float gx = timeToX(t);
                if (gx >= 0 && gx < w)
                {
                    float dash = 2.0f;
                    for (float dy = 8.0f; dy < waveH - 8.0f; dy += dash * 3)
                        g.drawVerticalLine(static_cast<int>(gx), dy, std::min(dy + dash, waveH - 8.0f));
                }
            }
        }
    }

    // ---- Gap highlighting (missing beats) ----
    // Highlight intervals > 1.35x median as potential problems
    if (!markerEditMode_ && !gaps().endBeats.empty())
    {
        const float median = gaps().median;

        for (int i : gaps().endBeats)
        {
            const float gap = beats_[i] - beats_[i - 1];

            float x1 = timeToX(beats_[i - 1]);
            float x2 = timeToX(beats_[i]);
            if (x2 < 0 || x1 > w) continue;

            x1 = std::max(x1, 0.0f);
            x2 = std::min(x2, w);

            // Red-orange tint over gap area
            g.setColour(juce::Colour(0x18d94848));
            g.fillRect(x1, 0.0f, x2 - x1, waveH);

            // Suggest where missing beats should be (at RMS peak positions).
            // Bright teal (high contrast vs red gap tint) so the lines stay readable.
            int nMissing = std::max(1, static_cast<int>(std::round(gap / median)) - 1);
            float spacing = gap / static_cast<float>(nMissing + 1);

            g.setColour(juce::Colour(0xc080e0d0));
            float dash = 3.0f;

            for (int m = 1; m <= nMissing; ++m)
            {
                float expectedTime = beats_[i - 1] + spacing * static_cast<float>(m);
                float sugTime = expectedTime;

                // Snap suggestion to strongest RMS peak nearby (+/- 40% of spacing)
                if (peaksPerSec > 0)
                {
                    float searchWindow = spacing * 0.4f;
                    int pStart = std::max(0, static_cast<int>((expectedTime - searchWindow) * peaksPerSec));
                    int pEnd = std::min(static_cast<int>(peaks_.size()) - 1,
                                        static_cast<int>((expectedTime + searchWindow) * peaksPerSec));
                    float bestPeak = 0;
                    for (int p = pStart; p <= pEnd; ++p)
                    {
                        if (peaks_[p] > bestPeak)
                        {
                            bestPeak = peaks_[p];
                            sugTime = static_cast<float>(p) / peaksPerSec;
                        }
                    }
                }

                float sugX = timeToX(sugTime);
                if (sugX >= 0 && sugX < w)
                {
                    for (float dy = 8.0f; dy < waveH - 8.0f; dy += dash * 2)
                        g.drawVerticalLine(static_cast<int>(sugX), dy,
                                           std::min(dy + dash, waveH - 8.0f));
                }
            }
        }
    }

    // ---- Beat markers (beat mode only - in marker mode, drawn as dim reference above) ----
    if (!markerEditMode_)
    {
    auto visStart = std::lower_bound(beats_.begin(), beats_.end(),
                                     static_cast<float>(viewStart_ - 0.01));
    auto visEnd = std::upper_bound(beats_.begin(), beats_.end(),
                                   static_cast<float>(viewStart_ + viewDuration_ + 0.01));
    int visibleBeats = static_cast<int>(std::distance(visStart, visEnd));
    float avgBeatSpacing = visibleBeats > 1 ? w / static_cast<float>(visibleBeats) : w;
    bool showBeats = avgBeatSpacing >= 3.0f;
    // Hidden lines must not stay drag/click targets - hit-tests check this
    beatsCulled_ = !showBeats;

    if (showBeats)
    {
        for (auto it = visStart; it != visEnd; ++it)
        {
            int i = static_cast<int>(std::distance(beats_.begin(), it));
            if (isBeatDownbeat(i)) continue;  // drawn with downbeats

            float bx = timeToX(beats_[i]);
            int ix = static_cast<int>(bx);

            if (i == hoveredBeatIdx_)
            {
                // Glow halo
                g.setColour(juce::Colour(0x0cc8a040));
                g.drawVerticalLine(ix - 3, 6.0f, waveH - 6.0f);
                g.drawVerticalLine(ix + 3, 6.0f, waveH - 6.0f);
                g.setColour(juce::Colour(0x1cc8a040));
                g.drawVerticalLine(ix - 2, 4.0f, waveH - 4.0f);
                g.drawVerticalLine(ix + 2, 4.0f, waveH - 4.0f);
                g.setColour(juce::Colour(0x38c8a040));
                g.drawVerticalLine(ix - 1, 3.0f, waveH - 3.0f);
                g.drawVerticalLine(ix + 1, 3.0f, waveH - 3.0f);
                g.setColour(WC::gold);
                g.drawVerticalLine(ix, 2.0f, waveH - 2.0f);
                // Handle dot
                g.fillEllipse(bx - 3.0f, 2.0f, 6.0f, 6.0f);
            }
            else if (i == dragBeatIdx_)
            {
                g.setColour(WC::gold);
                g.drawVerticalLine(ix, 2.0f, waveH - 2.0f);
                g.fillEllipse(bx - 3.0f, 2.0f, 6.0f, 6.0f);
            }
            else
            {
                g.setColour(lineColour(avgBeatSpacing));
                g.drawVerticalLine(ix, 6.0f, waveH - 6.0f);
            }
        }
    }

    // ---- Downbeat markers + bar numbers ----
    auto dbVisStart = std::lower_bound(downbeats_.begin(), downbeats_.end(),
                                       static_cast<float>(viewStart_ - 0.01));
    auto dbVisEnd = std::upper_bound(downbeats_.begin(), downbeats_.end(),
                                     static_cast<float>(viewStart_ + viewDuration_ + 0.01));
    int visibleDb = static_cast<int>(std::distance(dbVisStart, dbVisEnd));
    float avgDbSpacing = visibleDb > 1 ? w / static_cast<float>(visibleDb) : w;
    // Bars close together would hide the waveform: thin lines, then every 4th
    const bool denseBars = avgDbSpacing < kDenseBarPx;
    const size_t barStep = avgDbSpacing < kVeryDenseBarPx ? 4 : 1;
    const int barNumW = juce::GlyphArrangement::getStringWidthInt(smallFont(), juce::String(downbeats_.size()));
    const bool showBarNums = avgDbSpacing >= static_cast<float>(barNumW + 7);

    g.setFont(smallFont());

    int lastDownbeatX = -kMinLinePx;
    for (auto dit = dbVisStart; dit != dbVisEnd; ++dit)
    {
        size_t di = static_cast<size_t>(std::distance(downbeats_.begin(), dit));
        float dx = timeToX(*dit);
        int ix = static_cast<int>(dx);

        // Find corresponding beat index for hover check
        const int beatIdx = findMatch(beats_, *dit);

        bool hovered = (beatIdx >= 0 && beatIdx == hoveredBeatIdx_);
        bool dragged = (beatIdx >= 0 && beatIdx == dragBeatIdx_);

        if (!hovered && !dragged)
        {
            if (di % barStep != 0 || ix - lastDownbeatX < kMinLinePx) continue;
            lastDownbeatX = ix;
        }

        if (hovered || dragged)
        {
            // Wide glow for downbeat
            g.setColour(juce::Colour(0x0ac8a040));
            for (int off = -5; off <= 5; ++off)
                if (off != 0) g.drawVerticalLine(ix + off, 1.0f, waveH - 1.0f);
            g.setColour(juce::Colour(0x30c8a040));
            g.drawVerticalLine(ix - 2, 1.0f, waveH - 1.0f);
            g.drawVerticalLine(ix + 2, 1.0f, waveH - 1.0f);
            g.setColour(WC::gold);
            g.drawVerticalLine(ix - 1, 1.0f, waveH - 1.0f);
            g.drawVerticalLine(ix,     1.0f, waveH - 1.0f);
            g.drawVerticalLine(ix + 1, 1.0f, waveH - 1.0f);
            // Larger handle
            g.fillEllipse(dx - 4.0f, 1.0f, 8.0f, 8.0f);
        }
        else
        {
            g.setColour(denseBars ? WC::goldDense : WC::goldBright);
            g.drawVerticalLine(ix, 1.0f, waveH - 1.0f);
            if (!denseBars) g.drawVerticalLine(ix + 1, 1.0f, waveH - 1.0f);
        }

        if (showBarNums)
        {
            g.setColour(WC::gold);
            g.drawText(juce::String(static_cast<int>(di + 1)),
                       ix + 4, 1, barNumW + 2, 13,
                       juce::Justification::centredLeft, false);
        }
    }
    } // end if (!markerEditMode_) - beat markers + downbeats

    // ---- REAPER stretch markers ----
    // In marker mode: gold primary (editable) with hover/drag effects
    // In beat mode: teal reference lines
    if (!reaperMarkers_.empty())
    {
        auto rmVisStart = std::lower_bound(reaperMarkers_.begin(), reaperMarkers_.end(),
                                           static_cast<float>(viewStart_ - 0.01));
        auto rmVisEnd = std::upper_bound(reaperMarkers_.begin(), reaperMarkers_.end(),
                                         static_cast<float>(viewStart_ + viewDuration_ + 0.01));

        const auto visible = static_cast<float>(std::distance(rmVisStart, rmVisEnd));
        const auto colour = lineColour(visible > 1 ? w / visible : w);
        int lastMarkerX = -kMinLinePx;
        for (auto it = rmVisStart; it != rmVisEnd; ++it)
        {
            int i = static_cast<int>(std::distance(reaperMarkers_.begin(), it));
            float mx = timeToX(*it);
            int ix = static_cast<int>(mx);
            if (ix < 0 || ix >= static_cast<int>(w)) continue;

            if (i != hoveredMarkerIdx_ && i != dragMarkerIdx_)
            {
                if (ix - lastMarkerX < kMinLinePx) continue;
                lastMarkerX = ix;
            }

            if (markerEditMode_)
            {
                // Gold primary markers with hover/drag effects
                if (i == hoveredMarkerIdx_ || i == dragMarkerIdx_)
                {
                    g.setColour(juce::Colour(0x0cc8a040));
                    g.drawVerticalLine(ix - 3, 6.0f, waveH - 6.0f);
                    g.drawVerticalLine(ix + 3, 6.0f, waveH - 6.0f);
                    g.setColour(juce::Colour(0x1cc8a040));
                    g.drawVerticalLine(ix - 2, 4.0f, waveH - 4.0f);
                    g.drawVerticalLine(ix + 2, 4.0f, waveH - 4.0f);
                    g.setColour(juce::Colour(0x38c8a040));
                    g.drawVerticalLine(ix - 1, 3.0f, waveH - 3.0f);
                    g.drawVerticalLine(ix + 1, 3.0f, waveH - 3.0f);
                    g.setColour(WC::gold);
                    g.drawVerticalLine(ix, 2.0f, waveH - 2.0f);
                    g.fillEllipse(mx - 3.0f, 2.0f, 6.0f, 6.0f);
                }
                else
                {
                    g.setColour(colour);
                    g.drawVerticalLine(ix, 6.0f, waveH - 6.0f);
                }
            }
            else
            {
                // Teal reference lines (beat mode)
                if (findMatch(beats_, *it) < 0)
                {
                    g.setColour(juce::Colour(0x60409dc8));
                    g.drawVerticalLine(ix, 6.0f, waveH - 6.0f);
                }
                else
                {
                    g.setColour(juce::Colour(0x80409dc8));
                    g.fillRect(mx - 1.5f, 0.0f, 3.0f, 4.0f);
                }
            }
        }
    }

    // ---- Stretch ratios between markers (marker mode) ----
    if (markerEditMode_ && stretchPairs_.size() >= 2)
    {
        g.setFont(smallFont());
        const float labelW = juce::GlyphArrangement::getStringWidth(smallFont(), "0.00x") + 8.0f;
        for (size_t i = 0; i + 1 < stretchPairs_.size(); ++i)
        {
            // The number REAPER itself shows between two stretch markers: the
            // playback rate there, below 1 = stretched (longer, slower)
            const double srcGap = stretchPairs_[i + 1].src - stretchPairs_[i].src;
            const double dstGap = stretchPairs_[i + 1].dst - stretchPairs_[i].dst;
            if (srcGap < 0.001 || dstGap < 0.001) continue;
            const float rate = static_cast<float>(srcGap / dstGap);

            // src positions are already in display (source) time
            const float x1 = timeToX(stretchPairs_[i].src);
            const float x2 = timeToX(stretchPairs_[i + 1].src);
            if (x2 < 0 || x1 > w || x2 - x1 < std::max(40.0f, labelW)) continue;

            const juce::Rectangle<float> box((x1 + x2 - labelW) * 0.5f, waveH - 4.0f - 14.0f, labelW, 14.0f);
            g.setColour(juce::Colour(0xa0000000));
            g.fillRoundedRectangle(box, 3.0f);

            // Green = inaudible, gold = moderate, red = check it
            g.setColour(rate >= 0.93f && rate <= 1.07f ? juce::Colour(0xff5cb85c)
                        : rate >= 0.7f && rate <= 1.3f ? WC::gold : juce::Colour(0xfff07070));
            g.drawText(juce::String(rate, 2) + "x", box, juce::Justification::centred, false);
        }
    }

    // ---- Drag ghost (original position) ----
    float ghostTime = -1;
    if (dragBeatIdx_ >= 0) ghostTime = dragOriginalTime_;
    if (dragMarkerIdx_ >= 0) ghostTime = dragMarkerOriginalTime_;
    if (ghostTime >= 0)
    {
        float gx = timeToX(ghostTime);
        if (gx >= 0 && gx < w)
        {
            g.setColour(WC::goldGhost);
            float dash = 3.0f;
            for (float dy = 6.0f; dy < waveH - 6.0f; dy += dash * 2)
                g.drawVerticalLine(static_cast<int>(gx), dy, std::min(dy + dash, waveH - 6.0f));
        }
    }

    // ---- Ruler ----
    float rulerY = waveH;
    g.setColour(WC::ruleDiv);
    g.drawHorizontalLine(static_cast<int>(rulerY), 0.0f, w);

    // Nice tick interval for current zoom level
    float secPerPx = static_cast<float>(viewDuration_) / w;
    float targetPx = 80.0f;
    float targetSec = secPerPx * targetPx;

    static const float nice[] = {0.1f,0.2f,0.5f, 1,2,5, 10,15,30, 60,120,300};
    float interval = nice[0];
    for (float n : nice) { interval = n; if (n >= targetSec) break; }

    g.setFont(smallFont());
    float tStart = std::floor(static_cast<float>(viewStart_) / interval) * interval;
    float tEnd = static_cast<float>(viewStart_ + viewDuration_);

    for (float t = tStart; t <= tEnd; t += interval)
    {
        float x = timeToX(t);
        if (x < 0 || x >= w) continue;

        g.setColour(WC::ruleTick);
        g.drawVerticalLine(static_cast<int>(x), rulerY + 1.0f, rulerY + 4.0f);

        char label[16];
        if (interval < 1.0f)
            snprintf(label, sizeof(label), "%.1fs", t);
        else
        {
            int sec = static_cast<int>(t);
            int m = sec / 60, s = sec % 60;
            if (m > 0) snprintf(label, sizeof(label), "%d:%02d", m, s);
            else       snprintf(label, sizeof(label), "%ds", s);
        }

        const int labelW = juce::GlyphArrangement::getStringWidthInt(smallFont(), label) + 1;
        if (x + 3.0f + static_cast<float>(labelW) > w) continue;
        g.setColour(WC::ruleText);
        g.drawText(label, static_cast<int>(x + 3), static_cast<int>(rulerY + 2),
                   labelW, 13, juce::Justification::centredLeft, false);
    }

    // ---- Scroll position (when zoomed) ----
    if (isZoomed)
    {
        float barY = fullH - kScrollH;
        g.setColour(WC::scrollTrack);
        g.fillRect(0.0f, barY, w, kScrollH);

        float thumbX = static_cast<float>(viewStart_ / duration_) * w;
        float thumbW = std::max(static_cast<float>(viewDuration_ / duration_) * w, 8.0f);
        g.setColour(WC::scrollThumb);
        g.fillRoundedRectangle(thumbX, barY, thumbW, kScrollH, 1.5f);
    }

    // ---- Playhead ----
    if (playheadPos_ >= 0 && playheadPos_ <= duration_)
    {
        float px = timeToX(playheadPos_);
        if (px >= 0 && px <= w)
        {
            g.setColour(WC::playhead);
            g.drawVerticalLine(static_cast<int>(px), 0.0f, fullH);
        }
    }

    // ---- Flash feedback after marker add/delete ----
    if (flashPosition_ >= 0)
    {
        uint32_t elapsed = juce::Time::getMillisecondCounter() - flashTimestamp_;
        if (elapsed < 250)
        {
            float fx = timeToX(flashPosition_);
            if (fx >= 0 && fx < w)
            {
                float progress = static_cast<float>(elapsed) / 250.0f;
                float radius = 4.0f + progress * 16.0f;
                float alpha = 1.0f - progress;
                g.setColour(WC::gold.withAlpha(alpha * 0.6f));
                g.drawEllipse(fx - radius, cx - radius, radius * 2, radius * 2, 1.5f);
            }
        }
        else
        {
            flashPosition_ = -1;
        }
    }

    // ---- Mouse cursor crosshair (thin line showing where click will land) ----
    if (cursorX_ >= 0 && cursorX_ < w && dragBeatIdx_ < 0 && dragMarkerIdx_ < 0)
    {
        g.setColour(juce::Colour(0x40ffffff));
        g.drawVerticalLine(static_cast<int>(cursorX_), 0.0f, waveH);
    }

    // ---- BEATS | MARKERS switch (top-right corner) ----
    if (hasSwitch())
    {
        const auto all = switchArea().toFloat();
        g.setFont(switchFont());
        for (const bool markers : {false, true})
        {
            const auto part = switchPart(markers);
            const bool active = markers == markerEditMode_;
            {
                juce::Graphics::ScopedSaveState clip(g);
                g.reduceClipRegion(part);
                g.setColour(active ? WC::gold : juce::Colour(0xff2a2a2a));
                g.fillRoundedRectangle(all, 4.0f);
            }
            g.setColour(juce::Colour(active ? 0xff1e1e1e : 0xffa8a8a8));
            g.drawText(markers ? "MARKERS" : "BEATS", part, juce::Justification::centred, false);
        }
        g.setColour(juce::Colour(0xff6a6a6a));
        g.drawRoundedRectangle(all.reduced(0.5f), 4.0f, 1.0f);
    }

    // ---- Gold border in marker edit mode ----
    if (markerEditMode_)
    {
        g.setColour(WC::gold.withAlpha(0.25f));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, 1.0f);
    }
}

// ============================================================
//  Mouse interaction
// ============================================================

void WaveformView::mouseDown(const juce::MouseEvent& e)
{
    if (!hasData_ || duration_ <= 0) return;

    // A second button press during an active drag (right-click while
    // left-dragging) would mutate the vectors under the drag indices
    if (dragBeatIdx_ >= 0 || dragMarkerIdx_ >= 0) return;

    // The switch comes first: a click on it never seeks or edits
    onSwitch_ = switchArea().contains(e.getPosition());
    if (onSwitch_)
    {
        const bool markers = switchPart(true).contains(e.getPosition());
        if (e.mods.isLeftButtonDown() && markers != markerEditMode_) setMarkerEditMode(markers);
        return;
    }

    bool isZoomed = viewDuration_ < duration_ - 0.01;

    // Middle-mouse = pan the view (standard DAW gesture). Handled before
    // any beat/marker interaction; no seek on release.
    if (e.mods.isMiddleButtonDown())
    {
        if (isZoomed)
        {
            middlePanning_ = true;
            navStartX_ = static_cast<float>(e.x);
            navStartViewStart_ = viewStart_;
            followPlayhead_ = false;
        }
        return;
    }

    // Scroll thumb drag: bottom strip while zoomed. Checked before the
    // ruler-seek branch (the thumb lives inside the ruler's zone).
    if (isZoomed && e.y >= getHeight() - 8)
    {
        scrollbarDragging_ = true;
        followPlayhead_ = false;
        // Jump so the thumb centers on the click, then drag continues
        double frac = std::clamp(static_cast<double>(e.x) / getWidth(), 0.0, 1.0);
        viewStart_ = std::clamp(frac * duration_ - viewDuration_ * 0.5,
                                0.0, static_cast<double>(duration_) - viewDuration_);
        navStartX_ = static_cast<float>(e.x);
        navStartViewStart_ = viewStart_;
        repaint();
        return;
    }

    mouseDownX_ = static_cast<float>(e.x);
    mouseDownY_ = static_cast<float>(e.y);
    didDrag_ = false;
    potentialDragIdx_ = -1;

    // Ruler area = always seek, never beat interaction
    float scrollH = isZoomed ? kScrollH : 0.0f;
    float waveH = static_cast<float>(getHeight()) - kRulerH - scrollH;

    if (e.y >= static_cast<int>(waveH))
    {
        double srcTime = xToTime(static_cast<float>(e.x));
        double timeline = srcTimeToTimeline(srcTime);
        if (SetEditCurPos)
            SetEditCurPos(timeline, true, true);
        return;
    }

    // --- Marker edit mode ---
    if (markerEditMode_)
    {
        if (e.mods.isRightButtonDown())
        {
            int idx = findNearestReaperMarker(static_cast<float>(e.x), kBeatHitPx);
            if (idx >= 0 && onMarkerDelete)
            {
                grabKeyboardFocus();
                triggerFlash(reaperMarkers_[idx]);
                onMarkerDelete(reaperMarkers_[idx]);
            }
            return;
        }
        int hit = findNearestReaperMarker(static_cast<float>(e.x), kBeatHitPx);
        if (hit >= 0)
            potentialDragIdx_ = hit;
        return;
    }

    // --- Beat edit mode ---

    // Right-click: delete nearest beat
    if (e.mods.isRightButtonDown())
    {
        int idx = beatsCulled_ ? -1 : findNearestBeat(static_cast<float>(e.x), kBeatHitPx);
        if (idx >= 0)
        {
            pushUndoState();
            grabKeyboardFocus();
            float bt = beats_[idx];
            beats_.erase(beats_.begin() + idx);

            auto dit = std::find_if(downbeats_.begin(), downbeats_.end(),
                [bt](float db) { return std::abs(db - bt) < 0.025f; });
            if (dit != downbeats_.end())
                downbeats_.erase(dit);

            hoveredBeatIdx_ = -1;
            notifyBeatsEdited();
            repaint();
        }
        return;
    }

    // Left click near beat: record as potential drag (actual drag starts after 3px movement)
    int hit = beatsCulled_ ? -1 : findNearestBeat(static_cast<float>(e.x), kBeatHitPx);
    if (hit >= 0)
        potentialDragIdx_ = hit;

    // Seek happens in mouseUp if no drag occurred
}

void WaveformView::mouseMove(const juce::MouseEvent& e)
{
    if (!hasData_) return;

    if (cursorX_ >= 0) repaintColumn(cursorX_);
    overSwitch_ = switchArea().contains(e.getPosition());
    if (overSwitch_)
    {
        cursorX_ = -1;
        setHoveredBeat(-1);
        if (hoveredMarkerIdx_ >= 0) { hoveredMarkerIdx_ = -1; repaint(); }
        setMouseCursor(juce::MouseCursor::NormalCursor);
        return;
    }

    // Track cursor position for crosshair line
    cursorX_ = static_cast<float>(e.x);
    repaintColumn(cursorX_);

    // Ruler area: always pointing hand, no beat hover
    bool isZoomed = viewDuration_ < duration_ - 0.01;
    float scrollH = isZoomed ? kScrollH : 0.0f;
    float waveH = static_cast<float>(getHeight()) - kRulerH - scrollH;

    if (e.y >= static_cast<int>(waveH))
    {
        setHoveredBeat(-1);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        return;
    }

    if (markerEditMode_)
    {
        int newHover = findNearestReaperMarker(static_cast<float>(e.x), kBeatHitPx);
        if (newHover != hoveredMarkerIdx_)
        {
            hoveredMarkerIdx_ = newHover;
            repaint();
        }
        setMouseCursor(newHover >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                                     : juce::MouseCursor::PointingHandCursor);
        return;
    }

    int newHover = beatsCulled_ ? -1 : findNearestBeat(static_cast<float>(e.x), kBeatHitPx);
    setHoveredBeat(newHover);
    setMouseCursor(newHover >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                                 : juce::MouseCursor::PointingHandCursor);
}

void WaveformView::mouseDrag(const juce::MouseEvent& e)
{
    if (onSwitch_) return;

    // --- View navigation gestures (middle-mouse pan / scroll thumb) ---
    if (middlePanning_)
    {
        double dx = static_cast<double>(e.x) - navStartX_;
        viewStart_ = std::clamp(
            navStartViewStart_ - dx * viewDuration_ / std::max(1, getWidth()),
            0.0, static_cast<double>(duration_) - viewDuration_);
        repaint();
        return;
    }
    if (scrollbarDragging_)
    {
        double dx = static_cast<double>(e.x) - navStartX_;
        viewStart_ = std::clamp(
            navStartViewStart_ + dx / std::max(1, getWidth()) * duration_,
            0.0, static_cast<double>(duration_) - viewDuration_);
        repaint();
        return;
    }

    // --- Marker edit mode: drag REAPER marker ---
    if (markerEditMode_)
    {
        if (potentialDragIdx_ >= 0 && dragMarkerIdx_ < 0)
        {
            // The marker list can shrink between mouseDown and the 3px
            // threshold (external REAPER edits force a re-read) - a stale
            // index would read out of bounds or grab the wrong marker
            if (potentialDragIdx_ >= static_cast<int>(reaperMarkers_.size()))
            {
                potentialDragIdx_ = -1;
                return;
            }

            float dx = static_cast<float>(e.x) - mouseDownX_;
            if (std::abs(dx) >= 3.0f)
            {
                didDrag_ = true;
                grabKeyboardFocus();
                dragMarkerIdx_ = potentialDragIdx_;
                dragMarkerOriginalTime_ = reaperMarkers_[potentialDragIdx_];

                // Find corresponding stretchPair for live ratio updates
                // (src and display time share one coordinate space)
                dragStretchPairIdx_ = -1;
                double absSrc = static_cast<double>(dragMarkerOriginalTime_);
                for (int j = 0; j < static_cast<int>(stretchPairs_.size()); ++j)
                {
                    if (std::abs(stretchPairs_[j].src - absSrc) < 0.005)
                    {
                        dragStretchPairIdx_ = j;
                        dragStretchPairOrigDst_ = stretchPairs_[j].dst;
                        break;
                    }
                }
            }
        }

        if (dragMarkerIdx_ >= 0 && dragMarkerIdx_ < static_cast<int>(reaperMarkers_.size()))
        {
            // Clamp between neighboring markers (REAPER constrains the
            // actual marker the same way) so reaperMarkers_/stretchPairs_
            // stay sorted - srcTimeToTimeline relies on sorted src
            double lo = 0.0;
            double hi = static_cast<double>(duration_);
            if (dragMarkerIdx_ > 0)
                lo = static_cast<double>(reaperMarkers_[dragMarkerIdx_ - 1]) + 0.005;
            if (dragMarkerIdx_ + 1 < static_cast<int>(reaperMarkers_.size()))
                hi = static_cast<double>(reaperMarkers_[dragMarkerIdx_ + 1]) - 0.005;
            if (hi < lo) hi = lo;

            float newTime = static_cast<float>(
                std::clamp(xToTime(static_cast<float>(e.x)), lo, hi));
            reaperMarkers_[dragMarkerIdx_] = newTime;

            // Update stretchPair so ratio labels reflect the drag in real-time
            if (dragStretchPairIdx_ >= 0 && dragStretchPairIdx_ < static_cast<int>(stretchPairs_.size()))
            {
                double newSrc = static_cast<double>(newTime);
                double origSrc = static_cast<double>(dragMarkerOriginalTime_);
                stretchPairs_[dragStretchPairIdx_].src = newSrc;
                stretchPairs_[dragStretchPairIdx_].dst = dragStretchPairOrigDst_ + (newSrc - origSrc);
            }

            repaint();
        }
        return;
    }

    // --- Beat edit mode ---

    // Start drag only after 3px movement threshold
    if (potentialDragIdx_ >= 0 && dragBeatIdx_ < 0)
    {
        // beats_ can shrink between mouseDown and the threshold (Cmd+Z or
        // an async setData work mid-hold) - validate the stale index
        if (potentialDragIdx_ >= static_cast<int>(beats_.size()))
        {
            potentialDragIdx_ = -1;
            return;
        }

        float dx = static_cast<float>(e.x) - mouseDownX_;
        if (std::abs(dx) >= 3.0f)
        {
            // Commit to drag
            pushUndoState();
            grabKeyboardFocus();
            didDrag_ = true;
            dragBeatIdx_ = potentialDragIdx_;
            dragOriginalTime_ = beats_[potentialDragIdx_];
            dragIsDownbeat_ = isBeatDownbeat(potentialDragIdx_);
            dragDownbeatIdx_ = -1;

            if (dragIsDownbeat_)
            {
                for (int di = 0; di < static_cast<int>(downbeats_.size()); ++di)
                {
                    if (std::abs(downbeats_[di] - beats_[potentialDragIdx_]) < 0.025f)
                    { dragDownbeatIdx_ = di; break; }
                }
            }
        }
    }

    if (dragBeatIdx_ < 0 || dragBeatIdx_ >= static_cast<int>(beats_.size()))
        return;

    float newTime = static_cast<float>(
        std::clamp(xToTime(static_cast<float>(e.x)), 0.0, static_cast<double>(duration_)));

    beats_[dragBeatIdx_] = newTime;
    gapsDirty_ = true;

    if (dragIsDownbeat_ && dragDownbeatIdx_ >= 0
        && dragDownbeatIdx_ < static_cast<int>(downbeats_.size()))
        downbeats_[dragDownbeatIdx_] = newTime;

    repaint();
}

void WaveformView::mouseUp(const juce::MouseEvent& e)
{
    if (onSwitch_)
    {
        onSwitch_ = false;
        return;
    }

    // View-navigation gestures end here - no seek, no beat interaction
    // (mouseDownX_ was never set for them, a seek would use a stale value)
    if (middlePanning_ || scrollbarDragging_)
    {
        middlePanning_ = false;
        scrollbarDragging_ = false;
        return;
    }

    // --- Marker edit mode ---
    if (markerEditMode_)
    {
        if (dragMarkerIdx_ >= 0)
        {
            // The marker list may have been replaced/shrunk mid-drag by an
            // external re-read - only commit when the index is still valid
            if (dragMarkerIdx_ < static_cast<int>(reaperMarkers_.size()))
            {
                float newTime = reaperMarkers_[dragMarkerIdx_];
                if (onMarkerMove && std::abs(newTime - dragMarkerOriginalTime_) > 0.001f)
                {
                    onMarkerMove(dragMarkerOriginalTime_, newTime);
                }
                else
                {
                    // Snap back: restore both display position and stretchPair
                    reaperMarkers_[dragMarkerIdx_] = dragMarkerOriginalTime_;
                    if (dragStretchPairIdx_ >= 0 && dragStretchPairIdx_ < static_cast<int>(stretchPairs_.size()))
                    {
                        stretchPairs_[dragStretchPairIdx_].src = static_cast<double>(dragMarkerOriginalTime_);
                        stretchPairs_[dragStretchPairIdx_].dst = dragStretchPairOrigDst_;
                    }
                }
            }

            dragMarkerIdx_ = -1;
            dragMarkerOriginalTime_ = 0;
            dragStretchPairIdx_ = -1;
            repaint();
        }
        else if (!didDrag_ && !e.mods.isRightButtonDown())
        {
            double srcTime = xToTime(mouseDownX_);
            double timeline = srcTimeToTimeline(srcTime);
            if (SetEditCurPos)
                SetEditCurPos(timeline, true, true);
        }
        potentialDragIdx_ = -1;
        didDrag_ = false;
        return;
    }

    // --- Beat edit mode ---
    if (dragBeatIdx_ >= 0)
    {
        // Finalize drag
        std::sort(beats_.begin(), beats_.end());
        std::sort(downbeats_.begin(), downbeats_.end());

        dragBeatIdx_ = -1;
        dragDownbeatIdx_ = -1;
        dragIsDownbeat_ = false;
        dragOriginalTime_ = 0;

        notifyBeatsEdited();
        repaint();
    }
    else if (!didDrag_ && !e.mods.isRightButtonDown())
    {
        // No drag happened - seek to click position
        double srcTime = xToTime(mouseDownX_);
        double timeline = srcTimeToTimeline(srcTime);
        if (SetEditCurPos)
            SetEditCurPos(timeline, true, true);
    }

    potentialDragIdx_ = -1;
    didDrag_ = false;
}

void WaveformView::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (!hasData_) return;

    // Only the left button edits here. A fast right-click pair is two
    // deletions (handled in mouseDown) and must not add a beat or a stretch
    // marker on top; a middle-button pair belongs to panning.
    if (!e.mods.isLeftButtonDown() || switchArea().contains(e.getPosition())) return;

    // Ruler/scrollbar zone is a guaranteed-safe seek area - rapid clicks
    // there must never insert a beat or a real REAPER stretch marker
    {
        bool isZoomed = viewDuration_ < duration_ - 0.01;
        float scrollH = isZoomed ? kScrollH : 0.0f;
        float waveH = static_cast<float>(getHeight()) - kRulerH - scrollH;
        if (e.y >= static_cast<int>(waveH)) return;
    }

    // --- Marker edit mode ---
    if (markerEditMode_)
    {
        dragMarkerIdx_ = -1;

        int hit = findNearestReaperMarker(static_cast<float>(e.x), kBeatHitPx);
        if (hit >= 0) return; // double-click on existing marker: no-op

        float newTime = snapToPeak(static_cast<float>(xToTime(static_cast<float>(e.x))));
        if (newTime < 0 || newTime > duration_) return;

        for (float m : reaperMarkers_)
            if (std::abs(m - newTime) < 0.020f) return;

        if (onMarkerAdd)
        {
            grabKeyboardFocus();
            triggerFlash(newTime);
            onMarkerAdd(newTime);
        }
        return;
    }

    // --- Beat edit mode ---

    // Cancel any drag that mouseDown may have started
    dragBeatIdx_ = -1;
    dragDownbeatIdx_ = -1;
    dragIsDownbeat_ = false;

    int hit = beatsCulled_ ? -1 : findNearestBeat(static_cast<float>(e.x), kBeatHitPx);
    if (hit >= 0)
    {
        // Double-click existing beat: toggle downbeat status
        pushUndoState();
        grabKeyboardFocus();
        float bt = beats_[hit];
        auto dit = std::find_if(downbeats_.begin(), downbeats_.end(),
            [bt](float db) { return std::abs(db - bt) < 0.025f; });

        if (dit != downbeats_.end())
            downbeats_.erase(dit);     // was downbeat - demote
        else
        {
            auto pos = std::lower_bound(downbeats_.begin(), downbeats_.end(), bt);
            downbeats_.insert(pos, bt);  // promote to downbeat
        }

        notifyBeatsEdited();
        repaint();
        return;
    }

    // Double-click empty: add new beat (snapped to nearest peak)
    float newTime = snapToPeak(static_cast<float>(xToTime(static_cast<float>(e.x))));
    if (newTime < 0 || newTime > duration_) return;

    // Skip if too close to existing beat. 25ms matches the beat<->downbeat
    // association tolerance used everywhere else - allowing 20-25ms spacing
    // would let deleting one beat demote its neighbor's downbeat status.
    for (float bt : beats_)
        if (std::abs(bt - newTime) < 0.025f) return;

    pushUndoState();
    grabKeyboardFocus();
    auto pos = std::lower_bound(beats_.begin(), beats_.end(), newTime);
    beats_.insert(pos, newTime);

    notifyBeatsEdited();
    repaint();
}

void WaveformView::mouseExit(const juce::MouseEvent&)
{
    setHoveredBeat(-1);
    hoveredMarkerIdx_ = -1;
    overSwitch_ = false;
    cursorX_ = -1;
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    repaint();
}

void WaveformView::mouseWheelMove(const juce::MouseEvent& e,
                                    const juce::MouseWheelDetails& wheel)
{
    if (!hasData_ || duration_ <= 0) return;

    bool isZoomed = viewDuration_ < duration_ - 0.01;

    // Horizontal gesture (trackpad) or Shift+wheel = pan
    if (std::abs(wheel.deltaX) > std::abs(wheel.deltaY) * 0.5f
        || e.mods.isShiftDown())
    {
        if (!isZoomed) return;
        double pan = (wheel.deltaX != 0.0f)
            ? -static_cast<double>(wheel.deltaX) * viewDuration_ * 0.4
            : -static_cast<double>(wheel.deltaY) * viewDuration_ * 0.15;

        viewStart_ = std::clamp(viewStart_ + pan,
                                0.0, static_cast<double>(duration_) - viewDuration_);
        followPlayhead_ = false;
        repaint();
        return;
    }

    // Vertical scroll = zoom centered on cursor
    if (wheel.deltaY == 0.0f) return;

    double zoomAt = xToTime(static_cast<float>(e.x));
    double factor = wheel.deltaY > 0 ? 0.8 : 1.25;

    double newDur = viewDuration_ * factor;
    double minView = std::max(kMinViewSec,
        50.0 / static_cast<double>(peaks_.size()) * static_cast<double>(duration_));
    // Items shorter than minView would make clamp's lo > hi (UB)
    minView = std::min(minView, static_cast<double>(duration_));
    newDur = std::clamp(newDur, minView, static_cast<double>(duration_));

    // Keep zoom center at same pixel position
    double ratio = std::clamp(static_cast<double>(e.x) / getWidth(), 0.0, 1.0);
    viewStart_ = zoomAt - ratio * newDur;
    viewDuration_ = newDur;

    if (viewStart_ < 0) viewStart_ = 0;
    if (viewStart_ + viewDuration_ > duration_)
        viewStart_ = static_cast<double>(duration_) - viewDuration_;

    setHoveredBeat(-1);
    followPlayhead_ = false;  // user navigating - stop auto-scroll
    repaint();
}

// ============================================================
//  Playhead tracking + beat crossing
// ============================================================

void WaveformView::timerCallback()
{
    if (!hasData_ || !GetPlayState || !GetPlayPosition) return;

    int state = GetPlayState();
    bool playing = (state & 1) != 0;

    // Re-enable auto-follow only on the stop->play transition. Doing it
    // whenever lastBeatIdx_ == -1 re-forced follow every tick while the
    // playhead was before the first beat, overriding manual scrolling.
    if (playing && !wasPlaying_)
        followPlayhead_ = true;
    wasPlaying_ = playing;

    if (playing)
    {
        double playPos = GetPlayPosition();
        // Map through the stretch markers - the linear formula is off by
        // the local stretch amount when markers are active
        float srcPos = static_cast<float>(timelineToSrcTime(playPos));

        if (srcPos != playheadPos_)
        {
            if (!beats_.empty())
            {
                auto it = std::upper_bound(beats_.begin(), beats_.end(), srcPos);
                int cur = static_cast<int>(std::distance(beats_.begin(), it)) - 1;

                if (lastBeatIdx_ == -1)
                {
                    lastBeatIdx_ = cur;
                }
                else if (cur > lastBeatIdx_)
                {
                    if (onBeatCrossed) onBeatCrossed(isBeatDownbeat(cur));
                    lastBeatIdx_ = cur;
                }
                else if (cur < lastBeatIdx_)
                {
                    lastBeatIdx_ = cur;
                }
            }

            // Only the old and the new playhead column change, unless the
            // view scrolls. Outside the view there is nothing to draw.
            if (playheadPos_ >= 0) repaintColumn(timeToX(playheadPos_));
            playheadPos_ = srcPos;

            // Auto-scroll to follow playhead when zoomed
            if (followPlayhead_ && viewDuration_ < duration_ - 0.01)
            {
                double ph = static_cast<double>(srcPos);
                if (ph < viewStart_ || ph > viewStart_ + viewDuration_)
                {
                    // Playhead left visible range - scroll so it's at ~15% from left
                    viewStart_ = ph - viewDuration_ * 0.15;
                    viewStart_ = std::clamp(viewStart_, 0.0,
                                            static_cast<double>(duration_) - viewDuration_);
                    repaint();
                }
            }

            if (playheadPos_ >= 0) repaintColumn(timeToX(playheadPos_));
        }
    }
    else
    {
        if (playheadPos_ >= 0)
        {
            repaintColumn(timeToX(playheadPos_));
            playheadPos_ = -1;
            lastBeatIdx_ = -1;
            followPlayhead_ = true;
        }
    }

    // Keep animating flash even when stopped
    if (flashPosition_ >= 0)
        repaintColumn(timeToX(flashPosition_), 24.0f);
}
