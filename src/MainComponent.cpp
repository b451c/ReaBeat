#include "MainComponent.h"
#include "Companions.h"
#include "ReaperActions.h"
#include "ActionRunner.h"
#include "Meter.h"
#include "MeterOverride.h"
#include "TempoEstimator.h"
#include "ModelManager.h"
#include "FilenameParser.h"
#include "BinaryData.h"
#include "OrtRuntime.h"

#include "ReaperApi.h"  // REAPER API (minimal function set)

#include <climits>
#include <tuple>


// --- Text helpers ---

// REAPER and std::string carry UTF-8. juce::String's char* constructor expects
// plain ASCII, and cutting a std::string by bytes can split a character.
static juce::String fromUtf8(const std::string& s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

// Shortened in the middle: the end of a file name often tells takes apart
static juce::String shortenedToWidth(const juce::String& s, const juce::Font& font, int maxWidth)
{
    if (ReaBeatLookAndFeel::textWidth(font, s) <= maxWidth) return s;
    auto cut = [&](int keep) { return s.substring(0, (keep + 1) / 2) + "..." + s.substring(s.length() - keep / 2); };
    int lo = 2, hi = s.length() - 1;  // characters to keep
    while (lo < hi)
    {
        const int mid = (lo + hi + 1) / 2;
        if (ReaBeatLookAndFeel::textWidth(font, cut(mid)) <= maxWidth) lo = mid;
        else hi = mid - 1;
    }
    return cut(lo);
}

static juce::String shortened(const juce::String& s, int maxChars)
{
    if (s.length() <= maxChars) return s;
    const int keep = maxChars - 3;
    return s.substring(0, (keep + 1) / 2) + "..." + s.substring(s.length() - keep / 2);
}

// --- BPM fields ---

// Accepts a decimal comma as well (typed or pasted "127,5" used to become
// "1275") and stores it as a dot, so every reader of the field sees one format.
class BpmInputFilter : public juce::TextEditor::InputFilter
{
public:
    juce::String filterNewText(juce::TextEditor& ed, const juce::String& input) override
    {
        const auto selected = ed.getHighlightedText();
        auto text = input.replaceCharacter(',', '.').retainCharacters("0123456789.");
        if (ed.getText().containsChar('.') && !selected.containsChar('.'))
            text = text.removeCharacters(".");
        return text.substring(0, std::max(0, kMaxChars - ed.getTotalNumChars() + selected.length()));
    }

private:
    static constexpr int kMaxChars = 8;
};

// The upper limit is REAPER's own, so that no action refuses a typed value later
static constexpr double kMinBpm = 20.0;
static constexpr double kMaxBpm = 960.0;
static const char* const kDiscardText = "Detecting again replaces your edited beats. Click again to continue.";
static const char* const kBpmRangeText = "BPM must be between 20 and 960";

// An empty field is fine: it means "use the detected / project tempo"
static bool isUsableBpmText(const juce::String& text)
{
    if (text.trim().isEmpty()) return true;
    const double v = text.getDoubleValue();
    return v >= kMinBpm && v <= kMaxBpm;
}

// Layout; the rows themselves are in headerRows(), bpmRows(), actionGridRows()
// and optionRows()
static constexpr int kGap = 8;             // between groups of controls
static constexpr int kMinWaveH = 60;
static constexpr int kWaveGap = 6;         // below the waveform
static constexpr int kHelpH = 20;
static constexpr int kOptionRowH = 28, kControlH = 22, kHintLineH = 13;
static constexpr int kMinActionsH = 54;    // the 2 x 2 grid; less is not worth scrolling in
static constexpr int kOneColumnW = 360;    // narrower: one action per row
static constexpr int kWideOptionsW = 440;  // narrower: one option per row
static constexpr int kApplyGap = 6, kApplyH = 28, kApplyStatusGap = 4;
static constexpr int kStripH = 200;        // lower: one header row, small margins
static constexpr int kStatusH = 30, kNarrowStatusH = 40;  // two and three lines: warnings can be long
static constexpr int kNarrowStatusW = 440;
static constexpr int kMinCompactW = 520;   // Apply next to the status
static constexpr int kScrollBarW = 8;
// Wide and low (REAPER's bottom docker): waveform left, everything else right
static constexpr int kColumnW = 468, kTwoColumnsW = 844, kTwoColumnsMaxH = 460;

static juce::String bpmText(double bpm) { return juce::String(bpm, 1); }

// Manual time signatures; timeSigCombo id = index + 2 (1 = Auto)
static constexpr TimeSignature kMeters[] = {{2, 4}, {3, 4}, {4, 4}, {6, 8}, {9, 8}, {12, 8}};

static juce::String meterText(TimeSignature m)
{
    return juce::String(m.num) + "/" + juce::String(m.denom);
}

// --- Background detection thread ---

class MainComponent::DetectionThread : public juce::Thread
{
public:
    DetectionThread(MainComponent& owner, const ItemState& item)
        : juce::Thread("ReaBeat Detection"),
          safeOwner_(&owner),
          item_(item),
          detector_(owner.beatDetector_) {}

    void run() override
    {
        // shouldCancel makes stopThread() cooperative - without it the
        // destructor's timeout would killThread() mid Ort::Run
        auto result = detector_.detectFile(item_.audioPath,
            [this](const std::string& msg, float frac)
            {
                auto safe = safeOwner_;
                juce::MessageManager::callAsync([safe, msg, frac]()
                {
                    if (auto* owner = safe.getComponent())
                    {
                        owner->progressValue = frac;
                        owner->progressLabel.setText(msg, juce::dontSendNotification);
                    }
                });
            },
            [this]() { return threadShouldExit(); }, item_.part);

        auto safe = safeOwner_;
        juce::MessageManager::callAsync(
            [safe, result = std::move(result), item = item_]()
        {
            if (auto* owner = safe.getComponent())
                owner->onDetectionComplete(result, item);
        });
    }

private:
    juce::Component::SafePointer<MainComponent> safeOwner_;
    ItemState item_;
    BeatDetector& detector_;
};

class MainComponent::ModelThread : public juce::Thread
{
public:
    explicit ModelThread(MainComponent& owner)
        : juce::Thread("ReaBeat Model"), safeOwner_(&owner), detector_(owner.beatDetector_) {}

    ~ModelThread() override { stop(); }

    // Also interrupts a hanging connection; stopThread() alone would time out
    // and kill the thread in the middle of a network call
    void stop()
    {
        cancelDownload();
        stopThread(20000);
    }

    void run() override
    {
        juce::String error;
        bool downloaded = false;
        const bool ok = loadExisting(error) || (!threadShouldExit() && canDownload_ && fetch(error, downloaded));
        const auto problem = ok ? ModelProblem::none
                           : threadShouldExit() ? ModelProblem::cancelled
                           : canDownload_ && !downloaded ? ModelProblem::download
                                                         : ModelProblem::other;

        juce::MessageManager::callAsync([safe = safeOwner_, ok, downloaded, problem, error]()
        {
            if (auto* owner = safe.getComponent())
                owner->onModelThreadDone(ok, downloaded, problem, error);
        });
    }

    // The Cancel button; run() then ends on its own
    void cancelDownload()
    {
        signalThreadShouldExit();
        download_.cancel();
    }

private:
    bool loadExisting(juce::String& error)
    {
        // Nothing can load without the runtime, so do not download a model either
        if (!OrtRuntime::isUsable())
        {
            error = OrtRuntime::error();
            canDownload_ = false;
            return false;
        }

        for (auto& path : ModelManager::findModels())
        {
            if (threadShouldExit()) return false;
            if (detector_.loadModel(path)) return true;

            // A good file that does not load is not a file problem, and
            // downloading it again would not help
            if (ModelManager::isIntact(path))
            {
                error = kLoadError;
                canDownload_ = false;
                return false;
            }
            // Damaged. Our own copy is replaced by a fresh download; a
            // portable copy belongs to the user and stays as it is.
            if (ModelManager::isManagedCopy(path))
                juce::File(fromUtf8(path)).deleteFile();
        }
        return false;
    }

    bool fetch(juce::String& error, bool& downloaded)
    {
        reportProgress(0.0f);
        const auto result = download_.run([this](float p) { reportProgress(p); });
        switch (result)
        {
            case ModelDownload::Result::ok: break;
            case ModelDownload::Result::cancelled: return false;
            case ModelDownload::Result::networkError:
                error = "Model download failed - check the internet connection";
                return false;
            case ModelDownload::Result::diskError:
                error = "Model download failed - cannot write to " + fromUtf8(ModelManager::getModelDir());
                return false;
            case ModelDownload::Result::corrupt:
                error = "Model download failed - the received file is damaged";
                return false;
        }
        downloaded = true;
        for (auto& path : ModelManager::findModels())
            if (!threadShouldExit() && detector_.loadModel(path)) return true;
        error = kLoadError;
        return false;
    }

    void reportProgress(float progress)
    {
        juce::MessageManager::callAsync([safe = safeOwner_, progress]()
        {
            if (auto* owner = safe.getComponent())
                owner->onModelDownloading(progress);
        });
    }

    static constexpr const char* kLoadError =
        "The detection model could not be loaded. Reinstall ReaBeat (both files).";

    juce::Component::SafePointer<MainComponent> safeOwner_;
    BeatDetector& detector_;
    ModelDownload download_;
    bool canDownload_ = true;
};

// UI scale for a user who never chose one. macOS sizes are points already.
// Windows: a process without DPI awareness reports 96 dpi here and is scaled by
// Windows itself. Linux: the scale REAPER uses for its own windows; JUCE reads
// the display scale only in applications, in a plugin it is always 1.
static float defaultUiScale()
{
    float displayScale = 1.0f;
#ifdef _WIN32
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);  // Windows 10 1607+
    static const auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (getDpi) displayScale = static_cast<float>(getDpi(GetMainHwnd())) / 96.0f;
#elif defined(__linux__)
    displayScale = static_cast<float>(SWELL_GetScaling256()) / 256.0f;  // 0 when REAPER does not have it
#endif
    float best = 1.0f;
    for (float s : {1.25f, 1.5f, 2.0f})  // the largest menu entry that is not too big
        if (s <= displayScale + 0.01f) best = s;
    return best;
}

// --- Remembered choices (ExtState "ReaBeat") ---

static void savePref(const char* key, int value)
{
    SetExtState("ReaBeat", key, std::to_string(value).c_str(), true);
}

static int loadPref(const char* key, int fallback, int lo, int hi)
{
    const char* s = GetExtState("ReaBeat", key);
    char* end = nullptr;
    const long v = s && s[0] ? std::strtol(s, &end, 10) : fallback;
    return end && *end ? fallback : v < lo || v > hi ? fallback : static_cast<int>(v);
}

// Gold marks the one next step (and the metronome while it is on)
static void setGold(juce::TextButton& button, bool gold)
{
    const juce::Colour fill(gold ? 0xffc8a040 : 0xff3a3a3a), text(gold ? 0xff1e1e1e : 0xffe8e8e8);
    if (button.isColourSpecified(juce::TextButton::buttonColourId)
        && button.findColour(juce::TextButton::buttonColourId) == fill) return;
    button.setColour(juce::TextButton::buttonColourId, fill);
    button.setColour(juce::TextButton::textColourOffId, text);
    button.setColour(juce::ComboBox::outlineColourId, gold ? fill : juce::Colour(0xff6a6a6a));
}

// --- Constructor ---

MainComponent::MainComponent()
    : icon_(juce::ImageFileFormat::loadFrom(BinaryData::icon_png, BinaryData::icon_pngSize))
{
    setLookAndFeel(&lookAndFeel_);

    // Labels start at the left edge of their cell, in line with the controls
    auto setupLabel = [](juce::Component& parent, juce::Label& label, const juce::String& text = {},
                         juce::Colour colour = Colors::textDim, float height = 12.0f)
    {
        label.setText(text, juce::dontSendNotification);
        label.setFont(juce::FontOptions(height));
        label.setColour(juce::Label::textColourId, colour);
        label.setBorderSize({1, 0, 1, 0});
        parent.addAndMakeVisible(label);
    };
    auto setupButton = [this](juce::Component& parent, juce::TextButton& button, const juce::String& tooltip = {})
    {
        setGold(button, false);
        button.setTooltip(tooltip);
        button.addListener(this);
        parent.addAndMakeVisible(button);
    };

    // Header
    setupLabel(headerPanel_, titleLabel, "ReaBeat", Colors::accent);
    titleLabel.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    titleLabel.addMouseListener(this, false);  // opens the Options menu as well
    setupLabel(headerPanel_, versionLabel, "v" REABEAT_VERSION);
    setupButton(headerPanel_, optionsButton);
    setupButton(headerPanel_, supportButton);

    // Source
    setupLabel(headerPanel_, sourceLabel);
    setupButton(headerPanel_, detectButton);
    detectButton.setEnabled(false);

    // Empty screen
    setupLabel(*this, emptyErrorLabel, {}, Colors::error, 14.0f);
    setupLabel(*this, emptyLabel, {}, Colors::text, 14.0f);
    for (auto* label : {&emptyErrorLabel, &emptyLabel})
    {
        label->setJustificationType(juce::Justification::centredTop);
        label->setMinimumHorizontalScale(1.0f);
    }

    // Waveform
    wavePanel_.addAndMakeVisible(waveformView);
    setupLabel(wavePanel_, helpLabel);
    setupLabel(wavePanel_, gapLabel, {}, Colors::warning);
    gapLabel.setJustificationType(juce::Justification::centredRight);
    waveformView.onHelpChanged = [this]() { updateHelpLine(); };
    waveformView.onNoGaps = [this]() { setStatus("No gaps between beats", Colors::text); };
    waveformView.onBeatCrossed = [this](bool isDownbeat)
    {
        beatFlashing_ = true;
        beatFlashDownbeat_ = isDownbeat;
        beatFlashTime_ = juce::Time::getMillisecondCounter();
        repaintBeatDot();
    };

    waveformView.onBeatsEdited = [this](const std::vector<float>& beats,
                                        const std::vector<float>& downbeats)
    {
        detection_.beats = beats;
        detection_.downbeats = downbeats;
        if (meterId_ == 1) autoDownbeats_ = downbeats;
        applyUndoPoint_.clear();  // the edit is newer than the last Apply
        applyRedoPoint_.clear();
        if (replaced_ && replaced_->redo) replaced_.reset();
        recountBars();  // a restored step may come from another BPM
        updateBpmHint();
        updateNumbers();
        setStatus(juce::String(shownBeats()) + " beats, edited", Colors::text);
        MarkProjectDirty(nullptr);  // the project file keeps the beats: REAPER asks before it closes without saving
    };

    waveformView.onStepRestored = [this](const std::vector<float>& beats, const std::vector<float>& downbeats,
                                         int key, double bpm)
    {
        if (key == meterKey()) return;
        const bool wasByHand = detection_.downbeats != barsForMeter();
        detection_.beats = beats;
        detection_.downbeats = downbeats;
        setMeterFields(key / 1000);
        const bool fits = detection_.timeSigNum == key % 1000;
        detection_.timeSigNum = key % 1000;  // as the restored bars were counted
        // Bar lines set by hand cannot be counted again: their BPM comes back
        // too, and redo takes both away
        if (!fits && bpm > 0 && (wasByHand || detection_.downbeats != barsForMeter()))
        {
            setBpm(bpm);
            barsCounted();
        }
        updateUI();
    };
    waveformView.onUndoRequested = [this](bool redo)
    {
        // The latest step first: the Apply, edits made here (the view has
        // them), and before all of those the detection itself
        return undoLastApply(redo) || (!waveformView.canRestore(redo) && swapReplacedResult(redo));
    };

    waveformView.onUndoDone = [this](bool redo, bool done)
    {
        if (!done)
            setStatus(redo ? "Nothing to redo here" : "Nothing to undo here. Other changes: undo in REAPER's main window", Colors::text);
        else
            setStatus((redo ? "Redone: " : "Undone: ") + juce::String(shownBeats())
                      + (waveformView.isEdited() ? " beats, edited" : " beats, as detected"), Colors::text);
    };

    waveformView.onApplyRequested = [this]() { requestApply(); };

    // Marker edit mode callbacks: direct REAPER stretch marker manipulation.
    // Detection beat times ARE source positions (detection reads the source
    // file from 0), so srcTime maps to REAPER srcpos with no takeOffset term.
    waveformView.onMarkerAdd = [this](float srcTime)
    {
        const auto src = static_cast<double>(srcTime);
        editMarker([src](MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions)
                   { return ReaperActions::addOneStretchMarker(take, item, src, ReaperActions::interpolateDst(take, src), companions) >= 0; },
                   "Stretch marker added", "Could not add a stretch marker here");
    };

    waveformView.onMarkerMove = [this](float oldSrc, float newSrc)
    {
        const auto from = static_cast<double>(oldSrc), to = static_cast<double>(newSrc);
        editMarker([from, to](MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions)
                   { return ReaperActions::moveOneStretchMarker(take, item, from, to, companions); },
                   "Stretch marker moved", "Could not move the stretch marker");
    };

    waveformView.onMarkerDelete = [this](float srcTime)
    {
        const auto src = static_cast<double>(srcTime);
        editMarker([src](MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions)
                   { return ReaperActions::deleteOneStretchMarker(take, item, src, companions); },
                   "Stretch marker deleted", "Could not delete the stretch marker");
    };

    // Progress
    progressBar = std::make_unique<juce::ProgressBar>(progressValue);
    addChildComponent(progressBar.get());
    setupLabel(*this, progressLabel);
    progressLabel.setJustificationType(juce::Justification::centred);
    progressLabel.setVisible(false);

    // Results
    setupLabel(bpmPanel_, bpmLabel, "BPM:", Colors::text, 13.0f);
    setupButton(bpmPanel_, bpmHalfBtn, "Half the BPM");
    setupButton(bpmPanel_, bpmDoubleBtn, "Double the BPM");

    auto setupField = [this](juce::Component& parent, juce::TextEditor& field, juce::Colour colour, juce::Font font)
    {
        field.setFont(font);
        field.setColour(juce::TextEditor::textColourId, colour);
        field.setJustification(juce::Justification::centred);
        field.setIndents(4, 0);  // the default sets the digits too low
        field.setInputFilter(new BpmInputFilter(), true);
        // Return / Escape finish typing and give the shortcuts back
        field.onReturnKey = [this, &field]() { finishTyping(field); grabKeyboardFocus(); };
        field.onEscapeKey = [this]() { grabKeyboardFocus(); };
        field.onFocusLost = [this, &field]() { finishTyping(field); };
        parent.addAndMakeVisible(field);
    };
    setupField(bpmPanel_, bpmEditor, Colors::accent, juce::FontOptions(16.0f, juce::Font::bold));
    bpmEditor.onTextChange = [this]()
    {
        const auto text = bpmEditor.getText();
        const bool usable = isUsableBpmText(text);
        bpmEditor.applyColourToAllText(usable ? Colors::accent : Colors::error);
        if (!usable) return;
        const double was = bpm_;
        bpm_ = text.trim().isEmpty() ? detection_.tempo : text.getDoubleValue();
        if (std::abs(bpm_ - was) > 1e-9) MarkProjectDirty(nullptr);  // as with the beats: the file keeps it
        updateBpmHint();
        if (statusLabel.getText() == kBpmRangeText) clearStatus();
    };

    setupLabel(bpmPanel_, bpmHintLabel);
    bpmHintLabel.setJustificationType(juce::Justification::centredRight);

    setupButton(bpmPanel_, setSessionTempoBtn, "Set the project tempo to the BPM this item plays at");
    setupButton(bpmPanel_, metronomeBtn, "Toggle REAPER's metronome");

    // Lists: the ids are what the code (and the saved choice) goes by
    auto setupCombo = [](juce::Component& parent, juce::ComboBox& combo,
                         std::initializer_list<const char*> entries, const juce::String& tooltip = {})
    {
        for (auto* entry : entries) combo.addItem(entry, combo.getNumItems() + 1);
        combo.setTooltip(tooltip);
        parent.addAndMakeVisible(combo);
    };

    // Time signature: shows the detected meter, allows manual override.
    // Compound meters (6/8, 9/8, 12/8) are commonly detected as 4/4 - the
    // override recomputes downbeats from the chosen meter.
    setupCombo(bpmPanel_, timeSigCombo, {"Auto"},
               "Time signature. Auto = as detected. Pick another one to set the bars yourself "
               "(6/8, 9/8 and 12/8 are often detected as 4/4)");
    for (int id = 2; id < 2 + static_cast<int>(std::size(kMeters)); ++id)
        timeSigCombo.addItem(meterText(kMeters[id - 2]), id);
    timeSigCombo.setSelectedId(1, juce::dontSendNotification);
    timeSigCombo.onChange = [this]() { applyTimeSigSelection(timeSigCombo.getSelectedId()); };

    setupLabel(bpmPanel_, beatCountLabel);
    setupLabel(bpmPanel_, confidenceLabel);
    confidenceLabel.setTooltip("How much of the result was really detected at an even spacing. "
                               "Lower means more filled-in or uneven beats: check them in the waveform first");

    // Actions
    auto setupRadio = [this](juce::ToggleButton& btn, ActionMode mode, const juce::String& tooltip)
    {
        btn.setRadioGroupId(1, juce::dontSendNotification);
        btn.setTooltip(tooltip);
        btn.onClick = [this, mode, &btn]()
        {
            if (!btn.getToggleState()) return;
            if (mode != actionMode_) savePref("action", mode);
            setActionMode(mode);
            revealSelectedAction();
        };
        actionsPanel_.addAndMakeVisible(btn);
    };
    setupRadio(matchTempoRadio, kMatchTempo,
               "Change the item's playback rate to reach the target BPM. Pitch stays the same.");
    setupRadio(tempoMapRadio, kTempoMap, "Make REAPER's grid follow the audio. The item itself does not change.");
    setupRadio(stretchRadio, kStretchMarkers, "Place stretch markers at the detected beats");
    setupRadio(clickTrackRadio, kClickTrack, "New track with one MIDI note per beat (downbeats: other note, louder)");
    setupLabel(actionsPanel_, hintLabel);
    hintLabel.setMinimumHorizontalScale(1.0f);

    // Match Tempo options
    setupLabel(actionsPanel_, matchRefLabel, "Match to:");
    setupCombo(actionsPanel_, matchRefCombo, {}, "Match to the project tempo, or to another item you have detected");
    matchRefCombo.onChange = [this]()
    {
        // Save selection immediately for this item ("" = project)
        if (!currentItem_.guid.empty())
            matchRefSelection_[currentItem_.guid] =
                hasReference() ? matchRefGuids_[static_cast<size_t>(matchRefCombo.getSelectedId() - 2)] : "";
        targetTyped_ = false;
        refreshTarget();
        updateControls();
    };

    setupLabel(actionsPanel_, targetBpmLabel, "Target BPM:");
    setupField(actionsPanel_, targetBpmEditor, Colors::text, juce::FontOptions(13.0f));
    targetBpmEditor.onTextChange = [this]()
    {
        const auto text = targetBpmEditor.getText();
        const bool usable = isUsableBpmText(text);
        targetBpmEditor.applyColourToAllText(usable ? Colors::text : Colors::error);
        targetTyped_ = text.trim().isNotEmpty();
        if (targetTyped_ && usable) targetBpm_ = text.getDoubleValue();
        if (usable && statusLabel.getText() == kBpmRangeText) clearStatus();
    };

    alignCheckbox.setToggleState(loadPref("align", 1, 0, 1) == 1, juce::dontSendNotification);
    alignCheckbox.setTooltip("Moves the item so its bars fall on bar lines");
    alignCheckbox.onClick = [this]() { savePref("align", alignCheckbox.getToggleState()); };
    actionsPanel_.addAndMakeVisible(alignCheckbox);

    setupLabel(actionsPanel_, refNoteLabel,
               "Changes both items and the project tempo: one grid, stretch markers on both.", Colors::warning);
    refNoteLabel.setMinimumHorizontalScale(1.0f);

    // The other lists remember what was chosen
    auto remember = [](juce::ComboBox& combo, const char* key, int fallback, std::function<void()> then = {})
    {
        combo.setSelectedId(loadPref(key, fallback, 1, combo.getNumItems()), juce::dontSendNotification);
        combo.onChange = [&combo, key, then]()
        {
            savePref(key, combo.getSelectedId());
            if (then) then();
        };
    };

    // Tempo Map options
    setupLabel(actionsPanel_, tempoModeLabel, "Tempo:");
    setupCombo(actionsPanel_, tempoMapModeCombo, {"Constant (one tempo)", "Variable - bars", "Variable - beats"},
               "Constant: one tempo, for steady music. Variable: a tempo marker at every bar or beat, "
               "for music played without a click.");
    remember(tempoMapModeCombo, "tempomode", 1);
    setupLabel(actionsPanel_, midiLabel, "MIDI:");
    setupCombo(actionsPanel_, midiCombo, {"Automatic", "Follows the new grid", "Stays as played"},
               "MIDI items in the project. Automatic: parts on the project grid follow the new one, parts played along "
               "with the recording sound as before. An item or track with a timebase of its own keeps to it.");
    remember(midiCombo, "midi", 1);

    // Stretch Markers options
    setupLabel(actionsPanel_, quantizeLabel, "Quantize:");
    setupCombo(actionsPanel_, quantizeCombo, {"Off (only set markers)", "Straight (even BPM grid)",
                                              "Bars (keep bar lengths)", "Project grid (REAPER grid)"},
               "Where the beats go. Straight suits produced music, Bars suits live recordings. "
               "Project grid lines the item up with other tracks and moves it to the nearest bar line.");
    remember(quantizeCombo, "quantize", 2, [this]() { updateControls(); });

    setupLabel(actionsPanel_, strengthLabel, "Strength:");
    strengthSlider.setRange(0, 100, 1);
    strengthSlider.setValue(loadPref("strength", 100, 0, 100), juce::dontSendNotification);
    strengthSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 40, 18);
    strengthSlider.setTextValueSuffix("%");
    strengthSlider.setTooltip("Quantize strength: 100% = exactly on the grid, 50% = halfway, 0% = no change");
    auto saveStrength = [this]() { savePref("strength", juce::roundToInt(strengthSlider.getValue())); };
    strengthSlider.onDragEnd = saveStrength;
    strengthSlider.onValueChange = [this, saveStrength]() { if (!strengthSlider.isMouseButtonDown()) saveStrength(); };
    actionsPanel_.addAndMakeVisible(strengthSlider);

    setupLabel(actionsPanel_, markerModeLabel, "Markers:");
    setupCombo(actionsPanel_, markerModeCombo, {"Every beat", "Downbeats only"},
               "A stretch marker on every beat, or only on the first beat of each bar");
    remember(markerModeCombo, "markers", 1, [this]() { updateControls(); });

    setupLabel(actionsPanel_, stretchQualityLabel, "Stretch mode:");
    setupCombo(actionsPanel_, stretchQualityCombo, {"Balanced", "Transient", "Tonal"},
               "Transient suits drums, Tonal suits vocals and sustained notes");
    remember(stretchQualityCombo, "stretchmode", 1);

    // Containers
    bpmPanel_.onPaint = [this](juce::Graphics& g) { paintBeatDot(g); };
    addAndMakeVisible(headerPanel_);
    addChildComponent(wavePanel_);
    addChildComponent(bpmPanel_);
    scrollBody_.addAndMakeVisible(actionsPanel_);
    viewport_.setViewedComponent(&scrollBody_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollBarThickness(kScrollBarW);
    addChildComponent(viewport_);

    // Apply
    setupButton(*this, applyButton, "Apply selected action (Enter)");
    setGold(applyButton, true);

    // Status
    setupLabel(*this, statusLabel);
    statusLabel.setJustificationType(juce::Justification::topLeft);
    statusLabel.setMinimumHorizontalScale(0.85f);

    // The panels got our look after their controls were made
    sendLookAndFeelChange();

    setTooltipsEnabled(loadPref("tooltips", 1, 0, 1) == 1);

    SavedResults::setSource([this]
    {
        saveCurrentItemState();
        SavedResults::Results results;
        for (const auto& entry : cache_)
            if (cacheInfo_.count(entry.first)) results.emplace(entry.first, toSaved(entry.first));
        return results;
    });

    Companions::setTempoSource([this](MediaItem* item) -> double
    {
        const auto key = ReaperActions::itemKey(item, GetActiveTake(item));
        if (detected_ && key == currentItem_.guid) return detection_.tempo;
        const auto it = cache_.find(key);
        return it == cache_.end() ? 0.0 : it->second.tempo;
    });

    // Clicking a button, list or slider must not steal the keyboard: Space
    // would press the button again instead of play/stop, and Enter would open
    // the list instead of Apply. Focus stays here; keyPressed() handles it.
    setWantsKeyboardFocus(true);
    const std::function<void(juce::Component&)> keepFocusHere = [&](juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            if (child == &waveformView || dynamic_cast<juce::TextEditor*>(child)) continue;
            child->setWantsKeyboardFocus(false);
            keepFocusHere(*child);
        }
    };
    keepFocusHere(*this);
    addMouseListener(&clickListener_, true);

    juce::ToggleButton* const radios[] = {&matchTempoRadio, &tempoMapRadio, &stretchRadio, &clickTrackRadio};
    actionMode_ = static_cast<ActionMode>(loadPref("action", kMatchTempo, kMatchTempo, kClickTrack));
    radios[actionMode_]->setToggleState(true, juce::dontSendNotification);

    setSize(500, 710);
    updateControls();

    // The scale the user picked, otherwise one that fits the display
    const char* savedScale = GetExtState("ReaBeat", "uiscale");
    if (savedScale && savedScale[0])
    {
        const float f = static_cast<float>(atof(savedScale));
        if (f >= 1.0f && f <= 2.0f)
            uiScale_ = f;
    }
    else
        uiScale_ = defaultUiScale();

    startModelThread();
}

MainComponent::~MainComponent()
{
    SavedResults::setSource({});
    Companions::setTempoSource({});
    tooltipWindow_.reset();
    stopTimer();
    if (detectionThread_)
        detectionThread_->stopThread(5000);
    modelThread_.reset();
    setLookAndFeel(nullptr);
}

// --- Paint ---

void MainComponent::paintBeatDot(juce::Graphics& g)
{
    // Beat indicator left of "BPM:", while the project plays
    if (!playing_ && !beatFlashing_) return;
    const juce::Rectangle<float> area(static_cast<float>(kMarginX - 12), 7.0f, 9.0f, 9.0f);
    g.setColour(beatFlashing_ ? Colors::accent : Colors::accent.withAlpha(0.15f));
    g.fillEllipse(beatFlashing_ && beatFlashDownbeat_ ? area : area.reduced(1.0f));
}

void MainComponent::paint(juce::Graphics& g)
{
    g.fillAll(Colors::bg);

    if (detected_)
    {
        g.setColour(juce::Colour(0xff333333));
        g.fillRect(footerLine_);
        return;
    }
    if (splashY_ <= 0) return;

    // Splash:  [icon] ReaBeat
    //          -------------------------
    //          Neural beat detection for REAPER
    const juce::String title("ReaBeat"), tagline("Neural beat detection for REAPER");
    const float titleSize = 44.0f;
    const juce::Font titleFont(juce::FontOptions(titleSize, juce::Font::bold));
    const float titleW = juce::GlyphArrangement::getStringWidth(titleFont, title);

    // The icon fills ~62% of its bounding box: draw it larger, so that it is
    // as high as the title
    const float iconW = titleSize, iconDraw = titleSize / 0.62f, iconGap = 8.0f;
    const float blockW = iconW + iconGap + titleW;
    const float x = (static_cast<float>(getWidth()) - blockW) * 0.5f, y = static_cast<float>(splashY_);

    if (icon_.isValid())
    {
        g.setOpacity(0.85f);
        const float pad = (iconDraw - iconW) * 0.5f;
        g.drawImage(icon_, {x - pad, y - pad, iconDraw, iconDraw});
        g.setOpacity(1.0f);
    }

    g.setColour(Colors::accent.withAlpha(0.8f));
    g.setFont(titleFont);
    g.drawText(title, juce::Rectangle<float>(x + iconW + iconGap, y, titleW + 4.0f, titleSize),
               juce::Justification::centredLeft);

    // Separator, then the tagline at (nearly) the width of the block
    g.setColour(Colors::textDim.withAlpha(0.25f));
    g.fillRect(x, std::floor(y + titleSize + 8.0f), blockW, 1.0f);

    const float unitW = juce::GlyphArrangement::getStringWidth(juce::Font(juce::FontOptions(100.0f)), tagline) / 100.0f;
    const float tagSize = std::min(16.0f, blockW / unitW) * 0.95f;
    g.setColour(Colors::textDim);
    g.setFont(juce::FontOptions(tagSize));
    g.drawText(tagline, juce::Rectangle<float>(x - 10.0f, y + titleSize + 14.0f, blockW + 20.0f, tagSize + 6.0f),
               juce::Justification::centred);
}

// --- Layout ---

static const char* const kApplyTexts[] = {"Apply: Match Tempo", "Apply: Insert Tempo Map",
                                          "Apply: Insert Stretch Markers", "Apply: MIDI Click Track"};
static const char* const kSyncText = "Apply: Sync to reference";

// What Apply will do, by action; the last one is Insert Stretch Markers with Quantize Off,
// or with Bars on the downbeats only, which Bars leaves where they are
static const char* const kHints[] = {
    "Changes the playback rate of this item. Pitch stays the same.",
    "The project grid follows the audio. The audio itself does not change.",
    "Moves the beats inside the item onto the chosen grid. Replaces its stretch markers.",
    "Adds a track with one MIDI note per beat. Put an instrument on it to hear it.",
    "Sets markers on the beats and moves nothing. Removes earlier stretching."};

// Lines a text of this width needs, with some allowance for the word breaks
static int linesFor(int textWidth, int width)
{
    return textWidth <= width ? 1 : 1 + static_cast<int>(static_cast<float>(textWidth) * 1.1f)
                                            / std::max(1, width);
}

static int linesFor(const juce::Label& label, int width)
{
    return label.getText().isEmpty() ? 0 : linesFor(ReaBeatLookAndFeel::widthOf(label), width);
}

MainComponent::Rows MainComponent::headerRows(bool oneRow)
{
    constexpr int buttonW = 70;
    int detectW = 110;  // the same for everything it can say
    for (auto* text : {"Detect Beats", "Discard edits?", "Loading model..."})
        detectW = std::max(detectW, lookAndFeel_.widthOf(detectButton, text, 24));
    if (oneRow)
        return {{30, {{&sourceLabel, 0, 1, -detectW - buttonW - 2 * kGap, 22},
                      {&detectButton, -detectW - buttonW - kGap, 0, detectW, 24}, {&optionsButton, -buttonW, 1, buttonW, 22}}}};
    const int titleW = ReaBeatLookAndFeel::widthOf(titleLabel) + 6;
    return {
        {32, {{&titleLabel, 0, 0, titleW, 22}, {&versionLabel, titleW, 5, ReaBeatLookAndFeel::widthOf(versionLabel), 16},
              {&optionsButton, -2 * buttonW - 6, 0, buttonW, 22}, {&supportButton, -buttonW, 0, buttonW, 22}}},
        {32, {{&sourceLabel, 0, 1, -detectW - kGap, 22}, {&detectButton, -detectW, 0, detectW, 24}}},
    };
}

MainComponent::Rows MainComponent::bpmRows(int width, bool withNumbers)
{
    auto& lf = lookAndFeel_;
    Rows rows{{kOptionRowH, {}}};
    int x = 0;
    // Groups that do not fit wrap to a new line
    auto add = [&](int groupW, std::vector<Cell> cells)
    {
        if (x > 0 && x + groupW > width)
        {
            rows.push_back({kOptionRowH, {}});
            x = 0;
        }
        for (auto& cell : cells)
        {
            cell.x += x;
            rows.back().cells.push_back(cell);
        }
        x += groupW + kGap;
    };

    const int labelW = std::max(36, ReaBeatLookAndFeel::widthOf(bpmLabel) + 2);
    constexpr int octaveW = 24, fieldW = 64;
    add(labelW + octaveW + fieldW + octaveW + 4,
        {{&bpmLabel, 0, 0, labelW, 24}, {&bpmHalfBtn, labelW, 1, octaveW, 22},
         {&bpmEditor, labelW + octaveW + 2, 0, fieldW, 24},
         {&bpmDoubleBtn, labelW + octaveW + fieldW + 4, 1, octaveW, 22}});
    const int meterW = std::max(62, ReaBeatLookAndFeel::comboTextWidth("15/16 "));  // 5/4 at 3/4 of the beat rate
    add(meterW, {{&timeSigCombo, 0, 1, meterW, kControlH}});
    const int tempoW = std::max(118, lf.widthOf(setSessionTempoBtn, setSessionTempoBtn.getButtonText(), kControlH));
    add(tempoW, {{&setSessionTempoBtn, 0, 1, tempoW, kControlH}});
    const int metronomeW = std::max(84, lf.widthOf(metronomeBtn, metronomeBtn.getButtonText(), kControlH));
    add(metronomeW, {{&metronomeBtn, 0, 1, metronomeW, kControlH}});

    if (withNumbers)
    {
        // The longest hint decides whether it gets a line of its own, so the
        // layout does not change with the hint
        const int beatsW = ReaBeatLookAndFeel::widthOf(beatCountLabel);
        const int confidenceW = ReaBeatLookAndFeel::widthOf(confidenceLabel);
        int hintW = 0;
        for (auto* text : {"= 1440.0 BPM in quarter notes", "written as 18/16 at this BPM"})
            hintW = std::max(hintW, ReaBeatLookAndFeel::textWidth(bpmHintLabel.getFont(), text) + 1);
        const int numbersW = beatsW + 14 + confidenceW;
        const bool oneLine = numbersW + 14 + hintW <= width;
        rows.push_back({oneLine ? 22 : 17, {{&beatCountLabel, 0, 0, beatsW, 16},
                                            {&confidenceLabel, beatsW + 14, 0, confidenceW, 16}}});
        if (oneLine) rows.back().cells.push_back({&bpmHintLabel, -hintW, 0, hintW, 16});
        else rows.push_back({22, {{&bpmHintLabel, 0, 0, hintW, 16}}});
        bpmHintLabel.setJustificationType(oneLine ? juce::Justification::centredRight
                                                  : juce::Justification::centredLeft);
    }
    return rows;
}

MainComponent::Rows MainComponent::actionGridRows(int width)
{
    constexpr int h = 26;
    constexpr int bh = ReaBeatLookAndFeel::kToggleH;
    if (width < kOneColumnW)
        return {{h, {{&matchTempoRadio, 0, 0, 0, bh}}}, {h, {{&tempoMapRadio, 0, 0, 0, bh}}},
                {h, {{&stretchRadio, 0, 0, 0, bh}}}, {h, {{&clickTrackRadio, 0, 0, 0, bh}}}};
    const int half = width / 2;
    return {{h, {{&matchTempoRadio, 0, 0, half, bh}, {&tempoMapRadio, half, 0, half, bh}}},
            {h, {{&stretchRadio, 0, 0, half, bh}, {&clickTrackRadio, half, 0, half, bh}}}};
}

// The options of one action. The hint stands in the same place for all four.
MainComponent::Rows MainComponent::optionRows(ActionMode mode, int width, bool withHint)
{
    using LF = ReaBeatLookAndFeel;
    constexpr int dy = 2, labelH = 18;
    const bool wide = width >= kWideOptionsW;
    const int controlRows = wide ? 2 : 4;

    int labelW = 60;
    for (auto* label : {&matchRefLabel, &tempoModeLabel, &quantizeLabel, &markerModeLabel})
        labelW = std::max(labelW, LF::widthOf(*label) + 6);

    Rows rows;
    auto add = [&rows](std::vector<Cell> cells) { rows.push_back({kOptionRowH, std::move(cells)}); };

    switch (mode)
    {
        case kMatchTempo:
        {
            const int fieldX = std::max(labelW, LF::widthOf(targetBpmLabel) + 6);
            add({{&matchRefLabel, 0, dy, labelW, labelH}, {&matchRefCombo, fieldX, 0, 0, kControlH}});
            if (hasReference())
            {
                const int lines = linesFor(refNoteLabel, width);
                add({{&refNoteLabel, 0, 0, 0, std::max(lines * kHintLineH + 4, kOptionRowH - 2)}});
                break;
            }
            constexpr int fieldW = 64;
            const int alignX = fieldX + fieldW + 12;
            add({{&targetBpmLabel, 0, dy, fieldX - 6, labelH}, {&targetBpmEditor, fieldX, 0, fieldW, kControlH}});
            const int alignW = LF::widthOf(alignCheckbox);
            if (alignX + alignW <= width) rows.back().cells.push_back({&alignCheckbox, alignX, 0, alignW, kControlH});
            else add({{&alignCheckbox, 0, 0, 0, kControlH}});
            break;
        }

        case kTempoMap:
        {
            const int w = std::min(width - labelW, std::max(200, LF::widthOf(tempoMapModeCombo)));
            const int midiW = std::min(width - labelW, std::max(150, LF::widthOf(midiCombo)));
            const int midiLabelW = LF::widthOf(midiLabel) + 6, x = labelW + w + 12;
            add({{&tempoModeLabel, 0, dy, labelW, labelH}, {&tempoMapModeCombo, labelW, 0, w, kControlH}});
            if (x + midiLabelW + midiW <= width)
            {
                rows.back().cells.push_back({&midiLabel, x, dy, midiLabelW, labelH});
                rows.back().cells.push_back({&midiCombo, x + midiLabelW, 0, midiW, kControlH});
            }
            else
                add({{&midiLabel, 0, dy, labelW, labelH}, {&midiCombo, labelW, 0, w, kControlH}});
            break;
        }

        case kStretchMarkers:
        {
            const int modeLabelW = LF::widthOf(stretchQualityLabel) + 6;
            if (!wide) labelW = std::max(labelW, modeLabelW);  // all four in one column
            const int quantizeW = std::min(width - labelW, std::max(200, LF::widthOf(quantizeCombo)));
            const int markersW = std::max(130, LF::widthOf(markerModeCombo));
            const int modeW = std::max(100, LF::widthOf(stretchQualityCombo));
            const int strengthLabelW = LF::widthOf(strengthLabel) + 4;
            const Cell quantize[] = {{&quantizeLabel, 0, dy, labelW, labelH}, {&quantizeCombo, labelW, 0, quantizeW, kControlH}};
            const Cell markers[] = {{&markerModeLabel, 0, dy, labelW, labelH}, {&markerModeCombo, labelW, 0, markersW, kControlH}};
            if (wide)
            {
                const int x = std::min(labelW + quantizeW + 12, width - modeLabelW - modeW);
                add({quantize[0], quantize[1], {&strengthLabel, x, dy, strengthLabelW, labelH},
                     {&strengthSlider, x + strengthLabelW, 0, 0, kControlH}});
                add({markers[0], markers[1], {&stretchQualityLabel, x, dy, modeLabelW, labelH},
                     {&stretchQualityCombo, x + modeLabelW, 0, modeW, kControlH}});
            }
            else
            {
                add({quantize[0], quantize[1]});
                add({{&strengthLabel, 0, dy, labelW, labelH}, {&strengthSlider, labelW, 0, 0, kControlH}});
                add({markers[0], markers[1]});
                add({{&stretchQualityLabel, 0, dy, modeLabelW, labelH}, {&stretchQualityCombo, labelW, 0, modeW, kControlH}});
            }
            break;
        }

        case kClickTrack:
            break;
    }

    // As many lines as the longest hint needs
    int lines = 1;
    for (auto* text : kHints)
        lines = std::max(lines, linesFor(LF::textWidth(hintLabel.getFont(), text) + 1, width));
    const int hintH = lines * kHintLineH + 4;

    const int used = static_cast<int>(rows.size());
    if (withHint)
    {
        for (int i = used; i < controlRows; ++i) add({});
        rows.push_back({hintH + 1, {{&hintLabel, 0, 0, 0, hintH}}});
    }
    else if (lines == 1 && used < controlRows)
        add({{&hintLabel, 0, dy, 0, hintH}});  // these actions have a line to spare
    return rows;
}

int MainComponent::heightOf(const Rows& rows)
{
    int h = 0;
    for (auto& row : rows) h += row.height;
    return h;
}

void MainComponent::place(const Rows& rows, juce::Rectangle<int> area)
{
    int y = area.getY();
    for (auto& row : rows)
    {
        for (auto& cell : row.cells)
        {
            const int x = cell.x >= 0 ? area.getX() + cell.x : area.getRight() + cell.x;
            const int w = cell.w > 0 ? cell.w : area.getRight() + cell.w - x;
            cell.component->setBounds(x, y + cell.dy, std::max(0, w), cell.h);
        }
        y += row.height;
    }
}

void MainComponent::resized()
{
    const bool strip = getHeight() < kStripH;
    const bool twoColumns = detected_ && getWidth() - 2 * kMarginX >= kTwoColumnsW && getHeight() < kTwoColumnsMaxH;
    const auto area = getLocalBounds().reduced(kMarginX, strip ? 4 : twoColumns ? 8 : kMarginY);
    const auto left = twoColumns ? area.withTrimmedRight(kColumnW + kMarginX) : area;

    const auto header = headerRows(strip);
    const int headerH = heightOf(header);
    for (juce::Component* c : std::initializer_list<juce::Component*>{&titleLabel, &versionLabel, &supportButton})
        c->setVisible(!strip);
    moveInto(*this, headerPanel_);
    headerPanel_.setBounds(left.getX() - kMarginX, left.getY(), left.getWidth() + 2 * kMarginX, headerH);
    place(header, {kMarginX, 0, left.getWidth(), headerH});
    updateSourceLabel();
    const auto body = left.withTop(std::min(left.getY() + headerH, left.getBottom()));

    footerLine_ = {};
    if (!detected_)
        layoutEmptyScreen(body);
    else if (twoColumns)
    {
        moveInto(*this, wavePanel_);
        placeWaveform(body.expanded(kMarginX, 0), true);
        layoutColumn(area.withLeft(area.getRight() - kColumnW), false);
    }
    else if (!layoutColumn(body, true))
    {
        // Hardly any room left for the actions: then the header scrolls too
        moveInto(scrollBody_, headerPanel_);
        headerPanel_.setTopLeftPosition(0, 0);
        layoutColumn(left, true, headerH);
    }
    updateMatchRefTexts();
}

// Progress at the top, status at the bottom (model errors land there), between
// them the logo and what to do next. The message matters more than the logo.
void MainComponent::layoutEmptyScreen(juce::Rectangle<int> area)
{
    progressBar->setBounds(area.getX(), area.getY(), area.getWidth(), 16);
    progressLabel.setBounds(area.getX(), area.getY() + 18, area.getWidth(), 16);
    if (progressBar->isVisible()) area.removeFromTop(40);
    constexpr int splashH = 82, gap = 24, lineH = 16;
    auto text = area.withSizeKeepingCentre(std::min(area.getWidth(), 460), area.getHeight());
    const int errorH = linesFor(emptyErrorLabel, text.getWidth()) * lineH;
    const int textH = linesFor(emptyLabel, text.getWidth()) * lineH;
    const int spacing = errorH > 0 && textH > 0 ? 6 : 0;
    const int messageH = errorH + spacing + textH;

    // In a strip the message says it all; there is no room for the status
    const bool withStatus = area.getHeight() >= messageH + kStatusH + 4;
    statusLabel.setBounds(area.removeFromBottom(withStatus ? kStatusH : 0));
    if (withStatus) area.removeFromBottom(4);

    const int freeH = area.getHeight() - messageH - (messageH > 0 ? gap : 0) - splashH;
    splashY_ = freeH >= 0 ? area.getY() + freeH * 2 / 5 : 0;
    int y = splashY_ > 0 ? splashY_ + splashH + gap
                         : area.getY() + std::max(0, (area.getHeight() - messageH) / 2);
    emptyErrorLabel.setBounds(text.getX(), y, text.getWidth(), errorH + (errorH > 0 ? 2 : 0));
    y += errorH + spacing;
    emptyLabel.setBounds(text.getX(), y, text.getWidth(), textH + (textH > 0 ? 2 : 0));
}

void MainComponent::moveInto(juce::Component& parent, Panel& panel)
{
    if (panel.getParentComponent() == &parent) return;
    juce::Component::SafePointer<juce::Component> focused(juce::Component::getCurrentlyFocusedComponent());
    const bool hadFocus = focused != nullptr && panel.isParentOf(focused);
    parent.addChildComponent(panel);
    if (hadFocus && focused != nullptr && focused->isShowing()) focused->grabKeyboardFocus();
}

void MainComponent::placeWaveform(juce::Rectangle<int> panel, bool withHelp)
{
    wavePanel_.setBounds(panel);
    const int waveH = std::max(0, panel.getHeight() - (withHelp ? kHelpH : 0));
    waveformView.setBounds(kMarginX, 0, panel.getWidth() - 2 * kMarginX, waveH);
    helpLabel.setBounds(kMarginX, waveH + 3, withHelp ? panel.getWidth() - 2 * kMarginX : 0, withHelp ? 16 : 0);
    updateHelpLine();
}

// Returns false when only a sliver was left for the actions. scrolledHeaderH:
// height of the header when that is in the scrolled part as well, else 0.
bool MainComponent::layoutColumn(juce::Rectangle<int> area, bool withWaveform, int scrolledHeaderH)
{
    const int width = area.getWidth(), top = area.getY(), bottom = area.getBottom(), height = area.getHeight();
    bool help = withWaveform, hint = true, numbers = true;
    int statusH = width < kNarrowStatusW ? kNarrowStatusH : kStatusH;
    int footerH = kApplyGap + kApplyH + kApplyStatusGap + statusH;

    // The options have the height of the action with the most of them: nothing
    // moves when another action is selected
    const int gridH = heightOf(actionGridRows(width));
    auto actionsH = [&]
    {
        int h = 0;
        for (auto mode : {kMatchTempo, kTempoMap, kStretchMarkers, kClickTrack})
            h = std::max(h, heightOf(optionRows(mode, width, hint)));
        return gridH + h;
    };
    auto bpmH = [&] { return heightOf(bpmRows(width, numbers)); };
    auto belowWaveH = [&] { return !withWaveform ? 0 : help ? kHelpH + 2 : kWaveGap; };
    auto leftForWave = [&] { return height - belowWaveH() - bpmH() - actionsH() - footerH; };

    // Too low: first the texts go, the least important one first, ...
    const int minWaveH = withWaveform ? kMinWaveH : 0;
    if (leftForWave() < minWaveH) help = false;
    if (leftForWave() < minWaveH) hint = false;
    if (leftForWave() < minWaveH) numbers = false;
    if (!numbers)
    {
        hint = true;  // is there room for it instead?
        hint = leftForWave() >= minWaveH;
    }
    int waveH = withWaveform ? std::max(minWaveH, leftForWave()) : 0;

    // ... then the actions scroll, Apply moves next to the status (saves a
    // row), and at last the waveform and the BPM rows scroll as well. Apply
    // and the status always stay in view.
    auto roomForActions = [&] { return height - footerH - waveH - belowWaveH() - bpmH(); };
    const bool compact = roomForActions() < kMinActionsH && width >= kMinCompactW;
    int applyW = 0;
    if (compact)
    {
        for (auto* text : kApplyTexts)
            applyW = std::max(applyW, lookAndFeel_.widthOf(applyButton, text, kApplyH) + 8);
        statusH = width - applyW - kGap < kNarrowStatusW ? kNarrowStatusH : kStatusH;
        footerH = kApplyGap + statusH;
    }
    const bool resultsScroll = scrolledHeaderH > 0 || roomForActions() < kMinActionsH;
    if (resultsScroll && withWaveform)
        waveH = std::clamp(height - footerH, kMinWaveH / 2, waveH);  // all of it in view

    const auto numberRows = bpmRows(width, numbers);
    const int waveBlockH = waveH + belowWaveH();
    const int resultsH = waveBlockH + heightOf(numberRows);
    const int contentH = actionsH() + (resultsScroll ? resultsH + scrolledHeaderH : 0);
    const int viewY = top + (resultsScroll ? 0 : resultsH);
    const int viewH = std::clamp(bottom - footerH - viewY, 0, contentH);
    const bool scrolls = viewH < contentH;

    // The panels include the margins, for the beat dot and the scroll bar
    const int panelX = area.getX() - kMarginX, panelW = width + 2 * kMarginX;
    const auto rowArea = juce::Rectangle<int>(kMarginX, 0, width, 0);
    juce::Component& resultsParent = resultsScroll ? static_cast<juce::Component&>(scrollBody_) : *this;
    const int resultsX = resultsScroll ? 0 : panelX, resultsY = resultsScroll ? scrolledHeaderH : top;
    if (withWaveform)
    {
        moveInto(resultsParent, wavePanel_);
        placeWaveform({resultsX, resultsY, panelW, waveBlockH - (help ? 2 : kWaveGap)}, help);
    }
    moveInto(resultsParent, bpmPanel_);
    bpmPanel_.setBounds(resultsX, resultsY + waveBlockH, panelW, heightOf(numberRows));
    place(numberRows, rowArea);
    beatCountLabel.setVisible(numbers);
    confidenceLabel.setVisible(numbers);
    bpmHintLabel.setVisible(numbers);

    actionsPanel_.setBounds(0, contentH - actionsH(), panelW, actionsH());
    place(actionGridRows(width), rowArea);
    optionsY_ = gridH;
    hintLabel.setBounds({});  // not every action has room for it in a low window
    place(optionRows(actionMode_, width, hint), rowArea.withY(gridH));
    scrollBody_.setSize(panelW - (scrolls ? kScrollBarW : 0), contentH);
    viewport_.setBounds(panelX, viewY, panelW, viewH);
    // The wheel scrolls then; it must not change the strength on the way
    strengthSlider.setScrollWheelEnabled(!scrolls);
    if (scrolls) footerLine_ = {panelX, viewY + viewH, panelW, 1};

    if (compact)
    {
        applyButton.setBounds(area.getRight() - applyW, bottom - (statusH + kApplyH) / 2, applyW, kApplyH);
        statusLabel.setBounds(area.getX(), bottom - statusH, width - applyW - kGap, statusH);
    }
    else
    {
        const int applyY = viewY + viewH + kApplyGap;
        applyButton.setBounds(area.getX(), applyY, width, kApplyH);
        statusLabel.setBounds(area.getX(), applyY + kApplyH + kApplyStatusGap, width, statusH);
    }
    return !scrolls || viewH >= kMinActionsH;
}

void MainComponent::reveal(int spanTop, int spanBottom)
{
    int y = viewport_.getViewPositionY();
    const int h = viewport_.getViewHeight();
    y = std::max(y, spanBottom + 6 - h);
    y = std::min(y, spanTop);  // the top wins when the span is too high
    viewport_.setViewPosition(0, y);
}

// The action with its options; when they do not fit, at least the first row
void MainComponent::revealSelectedAction()
{
    const juce::ToggleButton* const radios[] = {&matchTempoRadio, &tempoMapRadio, &stretchRadio, &clickTrackRadio};
    const int base = actionsPanel_.getY(), top = base + radios[actionMode_]->getY();
    int bottom = top;  // of what this action really has
    for (auto* c : actionsPanel_.getChildren())
        if (c->isVisible()) bottom = std::max(bottom, base + c->getBottom());
    reveal(bottom - top <= viewport_.getViewHeight() ? top : base + optionsY_, bottom);
}

void MainComponent::reveal(const juce::Component& c)
{
    if (!scrollBody_.isParentOf(&c)) return;
    const auto r = scrollBody_.getLocalArea(&c, c.getLocalBounds());
    reveal(r.getY(), r.getBottom());
}

// The wheel also scrolls over the header and the footer
void MainComponent::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    viewport_.useMouseWheelMoveIfNeeded(e, wheel);
}

// --- Timer: poll selected item ---

void MainComponent::setHostVisible(bool visible)
{
    if (visible == hostVisible_) return;
    hostVisible_ = visible;
    waveformView.setActive(visible);
    if (visible)
    {
        startTimer(200);
        timerCallback();  // show the current selection at once
    }
    else
    {
        stopTimer();
        juce::PopupMenu::dismissAllActiveMenus();  // they are windows of their own
    }
}

std::unique_ptr<juce::ComponentTraverser> MainComponent::createKeyboardFocusTraverser()
{
    // JUCE looks for a component to focus near the one clicked, and in a panel
    // it finds the text field. With no default it goes on to the window.
    struct Traverser : juce::KeyboardFocusTraverser
    {
        juce::Component* getDefaultComponent(juce::Component*) override { return nullptr; }
    };
    return std::make_unique<Traverser>();
}

void MainComponent::giveKeysTo(juce::Component* clicked, bool late)
{
    while (clicked && !(clicked->getWantsKeyboardFocus() && clicked->isEnabled()))
        clicked = clicked->getParentComponent();
    if (!clicked || clicked->hasKeyboardFocus(false) || !(clicked == this || isParentOf(clicked))
        || clicked->isCurrentlyBlockedByAnotherModalComponent()) return;
    // By then Apply may have sent the user back to a field with an unusable number
    for (auto* field : {&bpmEditor, &targetBpmEditor})
        if (late && clicked == this && field->hasKeyboardFocus(true) && !isUsableBpmText(field->getText())) return;
    clicked->grabKeyboardFocus();
}

void MainComponent::timerCallback()
{
    importSavedResults();
    updateSelectedItem();
    refreshDetectButton();
    if (detected_)
    {
        refreshTarget();  // the tempo map or the item may have changed
        checkPart();
    }

    // Keep waveform item position in sync (user may move item on timeline)
    if (detected_ && currentItem_.item && currentItem_.take)
    {
        auto* mt = static_cast<MediaItem_Take*>(currentItem_.take);
        const double takeOffset = GetMediaItemTakeInfo_Value(mt, "D_STARTOFFS");
        placeWaveform();

        // Poll REAPER stretch markers - update waveform if changed.
        // Skip during ANY active mouse gesture (including the pre-threshold
        // phase between mouseDown and drag commit) - replacing the marker
        // vectors under a pending drag index reads out of bounds. The
        // forced (-1) state persists, so the re-read runs right after
        // mouseUp instead.
        int markerCount = GetTakeNumStretchMarkers(mt);
        bool gestureActive = waveformView.isMouseGestureActive();
        // In marker mode: re-read when forced (-1) or periodically (~1s) for external edits
        // Periodic re-read catches REAPER-side marker edits without oscillation issues
        // In beat mode: re-read on any count change
        if (waveformView.isMarkerEditMode() && !gestureActive)
        {
            if (++markerModeRereadCounter_ >= 5)  // every ~1s (5 * 200ms)
            {
                markerModeRereadCounter_ = 0;
                lastStretchMarkerCount_ = -1;
            }
        }
        else
        {
            markerModeRereadCounter_ = 0;
        }

        bool shouldReread = !gestureActive
            && ((lastStretchMarkerCount_ == -1)
                || (!waveformView.isMarkerEditMode() && markerCount != lastStretchMarkerCount_));

        if (shouldReread)
        {
            lastStretchMarkerCount_ = markerCount;

            // Auto-exit marker mode if all markers removed (e.g., REAPER undo)
            if (waveformView.isMarkerEditMode() && markerCount == 0)
                waveformView.setMarkerEditMode(false);

            std::vector<float> srcPositions;
            std::vector<std::pair<double,double>> pairs;
            srcPositions.reserve(markerCount);
            pairs.reserve(markerCount);
            for (int i = 0; i < markerCount; ++i)
            {
                double pos = 0, srcpos = 0;
                GetTakeStretchMarker(mt, i, &pos, &srcpos);
                // srcpos is a source position and detection times are
                // source-absolute - they share one coordinate space
                float beatTime = static_cast<float>(srcpos);
                if (beatTime >= detection_.from && beatTime <= detection_.to)
                    srcPositions.push_back(beatTime);
                // pos counts from the item start - shift it into the same
                // source-absolute space the waveform view works in
                pairs.push_back({srcpos, pos + takeOffset});
            }
            std::sort(srcPositions.begin(), srcPositions.end());
            waveformView.setReaperMarkers(srcPositions, pairs);
        }
    }

    // Clear beat flash after 120ms
    if (beatFlashing_)
    {
        uint32_t elapsed = juce::Time::getMillisecondCounter() - beatFlashTime_;
        if (elapsed >= 120)
        {
            beatFlashing_ = false;
            repaintBeatDot();
        }
    }

    // The dim beat dot is there only during playback
    if (const bool playing = (GetPlayState() & 1) != 0; playing != playing_)
    {
        playing_ = playing;
        repaintBeatDot();
    }

    setGold(metronomeBtn, GetToggleCommandState(40364) == 1);
}

static std::string sourcePath(MediaItem_Take* take)
{
    char path[1024] = {};
    if (auto* source = GetMediaItemTake_Source(take))
        GetMediaSourceFileName(source, path, sizeof(path));
    return path;
}

static double sourceLength(MediaItem_Take* take)
{
    bool isQN = false;
    auto* source = GetMediaItemTake_Source(take);
    const double length = source ? GetMediaSourceLength(source, &isQN) : 0.0;
    return isQN ? 0.0 : length;
}

static std::string fileName(const std::string& path)
{
    const auto lastSlash = path.find_last_of("/\\");
    return lastSlash != std::string::npos ? path.substr(lastSlash + 1) : path;
}

static std::vector<double> markerPlaces(MediaItem_Take* take)
{
    std::vector<double> places;
    double pos = 0, src = 0;
    for (int i = 0; i < GetTakeNumStretchMarkers(take) && GetTakeStretchMarker(take, i, &pos, &src) >= 0; ++i)
        places.insert(places.end(), {pos, src});
    return places;
}

void MainComponent::editMarker(const std::function<bool(MediaItem*, MediaItem_Take*, const std::vector<MediaItem*>&)>& edit,
                               const char* done, const char* failed)
{
    if (!currentItemValid()) return;
    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    auto* item = static_cast<MediaItem*>(currentItem_.item);
    lastStretchMarkerCount_ = -1;   // read them again, also when nothing was changed
    const auto companions = Companions::inStep(item, take, Companions::of(item));
    if (const auto problem = Companions::problem(companions); !problem.empty())
    {
        setStatus(problem, Colors::warning);
        return;
    }
    const bool ok = edit(item, take, companions);
    if (ok) editedMarkers_ = markerPlaces(take);
    setStatus(!ok ? juce::String(failed) : companions.empty() ? juce::String(done)
                  : juce::String(done) + " in " + juce::String(static_cast<int>(companions.size()) + 1) + " items",
              ok ? Colors::success : Colors::error);
}

// With several items selected the window stays with the one it shows: the others were added to
// get the same changes. A click on another track of a group shows the item there. Else an item
// whose beats are known goes first
MediaItem* MainComponent::itemToShow()
{
    const int n = CountSelectedMediaItems(nullptr);
    auto* touched = GetLastTouchedTrack();
    bool clicked = n == selectedCount_ && touched != touchedTrack_;
    // After a fader was moved, a click on an item of its track touches no other one, but moves the edit cursor
    const bool again = n == selectedCount_ && touched == touchedTrack_ && touched == keptFrom_ && GetCursorPosition() != keptAt_;
    clicked = clicked || again;
    selectedCount_ = n;
    touchedTrack_ = touched;
    if (n < 2)
        return n == 1 ? GetSelectedMediaItem(nullptr, 0) : nullptr;

    const bool grouping = GetToggleCommandState(1156) != 0;
    MediaItem *current = nullptr, *known = nullptr, *onTouched = nullptr, *audio = nullptr;
    for (int i = 0; i < n; ++i)
    {
        auto* item = GetSelectedMediaItem(nullptr, i);
        auto* take = item ? GetActiveTake(item) : nullptr;
        if (!take || TakeIsMIDI(take)) continue;
        if (item == currentItem_.item) current = item;
        if (!audio) audio = item;
        if (!onTouched && grouping && GetMediaItem_Track(item) == touched && GetMediaItemInfo_Value(item, "I_GROUPID") != 0)
            onTouched = item;
    }
    auto isKnown = [this](MediaItem* item)
    {
        auto* take = GetActiveTake(item);
        if (!take) return false;
        const auto key = ReaperActions::itemKey(item, take);
        return cache_.count(key) != 0 || SavedResults::find(key) != nullptr;
    };
    if (current)
    {
        if (!clicked || !onTouched || GetMediaItem_Track(current) == touched
            || GetMediaItemInfo_Value(onTouched, "I_GROUPID") != GetMediaItemInfo_Value(current, "I_GROUPID"))
            return current;
        // A fader or a mute button touches the track too: no reason to take the beats away
        int x = 0, y = 0;
        GetMousePosition(&x, &y);
        const bool change = !detected_ || isKnown(onTouched) || GetItemFromPoint(x, y, true, nullptr) == onTouched;
        keptFrom_ = change ? nullptr : touched;
        keptAt_ = GetCursorPosition();
        return change ? onTouched : current;
    }
    for (int i = 0; !known && i < n; ++i)
        if (auto* item = GetSelectedMediaItem(nullptr, i); item && isKnown(item))
            known = item;
    return known ? known : onTouched ? onTouched : audio ? audio : GetSelectedMediaItem(nullptr, 0);
}

void MainComponent::updateSelectedItem()
{
    if (!CountSelectedMediaItems || !GetSelectedMediaItem)
        return;

    // Nothing selected, an empty item, or the analysed item/take is gone:
    // keep the edits in the cache and reset the UI
    auto clearCurrentItem = [this]()
    {
        if (currentItem_.item == nullptr)
            return;
        saveCurrentItemState();
        currentItem_ = {};
        detected_ = false;
        detectError_.clear();
        discardConfirmUntil_ = 0;
        waveformView.clear();
        clearStatus();
        refreshDetectButton();
        updateControls();
    };

    if (currentItem_.item && !currentItemValid())
        clearCurrentItem();

    auto* item = itemToShow();
    auto* take = item ? GetActiveTake(item) : nullptr;
    if (!take)
    {
        clearCurrentItem();
        return;
    }

    const int companions = static_cast<int>(Companions::of(item, nullptr, actionMode_ == kMatchTempo && !hasReference()).size());
    // Another take of the same item is different audio, so switching takes
    // ("T" in REAPER) counts as switching items
    if (item == currentItem_.item && take == currentItem_.take)
    {
        if (const auto path = sourcePath(take); !path.empty() && path != currentItem_.audioPath)
        {
            currentItem_.audioPath = path;
            currentItem_.name = fileName(path);
            updateControls();
        }
        if (currentItem_.sourceLength <= 0)
            currentItem_.sourceLength = sourceLength(take);  // was offline
        if (companions != currentItem_.companions)
        {
            currentItem_.companions = companions;
            updateSourceLabel();
        }
        const auto length = static_cast<float>(GetMediaItemInfo_Value(item, "D_LENGTH"));
        if (std::abs(length - currentItem_.duration) > 0.001f)
        {
            currentItem_.duration = length;
            updateSourceLabel();
        }
        return;
    }

    const std::string guid = ReaperActions::itemKey(item, take);
    saveCurrentItemState();

    currentItem_ = {};
    currentItem_.item = item;
    currentItem_.take = take;
    currentItem_.guid = guid;
    currentItem_.companions = companions;
    lastStretchMarkerCount_ = -1; // force re-read of REAPER stretch markers
    currentItem_.duration = static_cast<float>(GetMediaItemInfo_Value(item, "D_LENGTH"));

    currentItem_.audioPath = sourcePath(take);
    currentItem_.name = fileName(currentItem_.audioPath);
    currentItem_.sourceLength = sourceLength(take);

    checkedEdges_ = {};
    outdated_.clear();
    detectError_.clear();
    discardConfirmUntil_ = 0;
    clearStatus();  // it was about the previous item
    if (!showCachedResult())
    {
        detected_ = false;
        waveformView.clear();
    }

    targetTyped_ = false;
    rebuildMatchRefCombo();
    refreshDetectButton();
    updateControls();
}

// What the item plays of its file. A loop that starts in the middle of it plays the beginning
// in the next pass
static SourceRange playedPart(MediaItem_Take* take, MediaItem* item)
{
    const double loop = ActionRunner::loopLength(item, take);
    return loop > 0 ? SourceRange{0, loop} : ReaperActions::audibleSource(take, item);
}

// What decides which part of its source an item plays, but for stretch markers
static std::array<double, 3> placeOf(MediaItem* item, MediaItem_Take* take)
{
    return {GetMediaItemInfo_Value(item, "D_LENGTH"), GetMediaItemTakeInfo_Value(take, "D_STARTOFFS"),
            GetMediaItemTakeInfo_Value(take, "D_PLAYRATE")};
}

void MainComponent::placeWaveform()
{
    if (!currentItemValid()) return;
    auto* item = static_cast<MediaItem*>(currentItem_.item);
    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    waveformView.setItemInfo(GetMediaItemInfo_Value(item, "D_POSITION"),
                             GetMediaItemTakeInfo_Value(take, "D_STARTOFFS"),
                             GetMediaItemTakeInfo_Value(take, "D_PLAYRATE"));
}

void MainComponent::updateShown()
{
    const SourceRange all{detection_.from, detection_.to};
    if (shown_.empty()) shown_ = all;
    if (currentItemValid())
    {
        auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
        auto* item = static_cast<MediaItem*>(currentItem_.item);
        // New stretch markers alone also move the edges of an item in its source. The part
        // they were written for stays, or beats would leave the window with every Apply
        const auto place = placeOf(item, take);
        bool same = true;  // a project file rounds
        for (size_t i = 0; i < place.size(); ++i)
            same = same && std::abs(place[i] - shownFor_[i]) < 1e-6;
        if (!same)
        {
            shownFor_ = place;
            const auto plays = playedPart(take, item);
            shown_ = {std::max(all.from, plays.from), std::min(all.to, plays.to)};
            if (shown_.empty()) shown_ = all;  // it plays something else: the status asks for a detection
        }
    }
    waveformView.setShown(static_cast<float>(shown_.from), static_cast<float>(shown_.to));
    updateGrid();
    updateNumbers();
}

void MainComponent::checkPart()
{
    if (!currentItemValid()) return;
    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    auto* item = static_cast<MediaItem*>(currentItem_.item);
    const std::array<double, 4> edges{GetMediaItemInfo_Value(item, "D_LENGTH"),
                                      GetMediaItemTakeInfo_Value(take, "D_STARTOFFS"),
                                      GetMediaItemTakeInfo_Value(take, "D_PLAYRATE"),
                                      static_cast<double>(GetTakeNumStretchMarkers(take))};
    if (edges == checkedEdges_) return;
    checkedEdges_ = edges;
    updateShown();
    const auto part = playedPart(take, item);

    constexpr double kEdge = 0.25;  // seconds; a crossfade is no reason to detect again
    const double from = detection_.from, to = detection_.to;
    const double end = currentItem_.sourceLength > 0 ? std::min(part.to, currentItem_.sourceLength) : part.to;
    juce::String text;
    if (part.from < from - kEdge || end > to + kEdge)
    {
        // Stretch markers move the edge of an item in its source: that is their purpose
        if (GetTakeNumStretchMarkers(take) == 0)
            text = "The item plays more than was analysed: detect again";
    }
    else if (part.from > from + kEdge || end < to - kEdge)
    {
        const auto& beats = detection_.beats;
        const auto [first, last] = SourceRange{part.from, end}.inside(beats);
        const std::vector<float> inside(beats.begin() + static_cast<long>(first), beats.begin() + static_cast<long>(last));
        // Half a percent: a piece that breathes has a slightly other BPM after every cut
        const double own = TempoEstimator::ofPart(inside, beats, detection_.tempo);
        if (std::abs(own / detection_.tempo - 1.0) > 0.005)
            text = "This part has another tempo than the BPM shown: detect again";
    }

    if (text.isNotEmpty() && text != outdated_) setStatus(text, Colors::warning);
    else if (text.isEmpty() && outdated_.isNotEmpty() && statusLabel.getText() == outdated_) clearStatus();
    outdated_ = text;
}

void MainComponent::updateSourceLabel()
{
    juce::String text("Select an audio item in REAPER"), path;
    if (currentItem_.item)
    {
        const int sec = static_cast<int>(currentItem_.duration);
        auto length = "  (" + juce::String(sec / 60) + ":" + juce::String(sec % 60).paddedLeft('0', 2) + ")";
        if (currentItem_.companions > 0)
            length += " + " + juce::String(currentItem_.companions) + (currentItem_.companions == 1 ? " item" : " items");
        path = fromUtf8(currentItem_.audioPath);
        const auto font = sourceLabel.getFont();
        // MIDI items and in-project sources have no file
        text = path.isEmpty() ? juce::String("MIDI or empty item")
            : shortenedToWidth(fromUtf8(currentItem_.name), font,
                               sourceLabel.getWidth() - ReaBeatLookAndFeel::textWidth(font, length) - 2);
        text += length;
    }
    sourceLabel.setText(text, juce::dontSendNotification);
    sourceLabel.setTooltip(currentItem_.companions == 0 ? path : path + "\n\nThe beats are detected in this item. "
        "Items that are grouped or selected with it and play at the same time get the same changes.");
    sourceLabel.setColour(juce::Label::textColourId, path.isEmpty() ? Colors::textDim : Colors::text);
}

void MainComponent::clearStatus()
{
    if (modelState_ == kModelFailed) setStatus(modelError_, Colors::error);
    else if (modelState_ == kModelLoading) setStatus("Loading the detection model...", Colors::text);
    else setStatus(modelState_ == kModelReady && !currentItem_.item ? "Ready" : "", Colors::text);
}

SavedResult MainComponent::toSaved(const std::string& guid) const
{
    SavedResult saved;
    saved.detection = cache_.at(guid);
    if (const auto it = cacheInfo_.find(guid); it != cacheInfo_.end())
    {
        const auto& info = it->second;
        saved.name = info.name;
        saved.sourceLength = info.sourceLength;
        saved.tempo = info.tempo;
        saved.meterId = info.meterId;
        saved.autoDownbeats = info.autoDownbeats;
        saved.autoTimeSigNum = info.autoTimeSigNum;
        saved.autoTimeSigDenom = info.autoTimeSigDenom;
        saved.edited = info.edited;
        saved.shownFrom = info.shown.from;
        saved.shownTo = info.shown.to;
        saved.shownFor = info.shownFor;
    }
    return saved;
}

void MainComponent::addSaved(const std::string& guid, const SavedResult& saved)
{
    cache_[guid] = saved.detection;
    cacheInfo_[guid] = {saved.name, saved.sourceLength, saved.tempo, saved.detection.confidence, saved.meterId,
                        saved.autoDownbeats, saved.autoTimeSigNum, saved.autoTimeSigDenom,
                        false, saved.edited, {saved.shownFrom, saved.shownTo}, saved.shownFor, {}, 0};
}

// A split or copied item plays a recording whose beats are known already, perhaps put right by
// hand. They come from the item it was made from: one with the same edges (a copy), or the
// last one in the window (a split)
bool MainComponent::takeResultOfSameRecording()
{
    auto* item = static_cast<MediaItem*>(currentItem_.item);
    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    if (currentItem_.audioPath.empty() || currentItem_.sourceLength <= 0 || !ActionRunner::unsupportedSource(take).empty())
        return false;
    const auto plays = playedPart(take, item);
    const auto missing = [&](const DetectionResult& r)
    { return std::max(0.0, r.from - std::max(0.0, plays.from)) + std::max(0.0, std::min(plays.to, currentItem_.sourceLength) - r.to); };
    const auto edges = placeOf(item, take);
    const std::string* best = nullptr;
    std::tuple<bool, int, bool> bestRank;
    for (auto& [guid, info] : cacheInfo_)
    {
        if (cache_.count(guid) == 0 || guid == currentItem_.guid || std::abs(info.sourceLength - currentItem_.sourceLength) > 0.001)
            continue;
        if (info.path.empty())  // came with the project
        {
            MediaItem* other = nullptr;
            MediaItem_Take* otherTake = nullptr;
            if (ActionRunner::findByKey(guid, other, otherTake)) info.path = sourcePath(otherTake);
        }
        const std::tuple rank{std::abs(info.shownFor[0] - edges[0]) < 1e-6 && std::abs(info.shownFor[1] - edges[1]) < 1e-6,
                              info.order, info.edited};
        if (info.path == currentItem_.audioPath && missing(cache_.at(guid)) < 0.05 && (!best || rank > bestRank))
        {
            best = &guid;
            bestRank = rank;
        }
    }
    if (!best) return false;
    auto info = cacheInfo_.at(*best);
    auto result = cache_.at(*best);
    info.markerMode = false;
    info.shown = {};
    info.shownFor = {};
    cacheInfo_[currentItem_.guid] = std::move(info);
    cache_[currentItem_.guid] = std::move(result);
    return true;
}

// What came with a project that was opened. Newer results of this session win
void MainComponent::importSavedResults()
{
    const auto loaded = SavedResults::takeLoaded();
    if (loaded.empty()) return;
    updateSelectedItem();   // the item of the project that was closed: its edits are not those of the file
    for (const auto& [guid, saved] : loaded)
        addSaved(guid, saved);
    if (!currentItem_.item) return;
    if ((!detected_ || loaded.count(currentItem_.guid) != 0) && !detecting_ && currentItemValid() && showCachedResult())
    {
        refreshDetectButton();
        updateControls();
    }
    rebuildMatchRefCombo();
}

bool MainComponent::showCachedResult()
{
    if (cache_.count(currentItem_.guid) == 0)
        if (const auto* saved = SavedResults::find(currentItem_.guid))
            addSaved(currentItem_.guid, *saved);
    const bool ofOther = cache_.count(currentItem_.guid) == 0 && takeResultOfSameRecording();
    const auto it = cache_.find(currentItem_.guid);
    if (it == cache_.end()) return false;
    auto& info = cacheInfo_[currentItem_.guid];
    if (!sameRecording(info.sourceLength, currentItem_.sourceLength)) return false;

    detection_ = it->second;
    detected_ = true;

    autoDownbeats_ = info.autoDownbeats;
    autoTimeSigNum_ = info.autoTimeSigNum;
    autoTimeSigDenom_ = info.autoTimeSigDenom;
    setBpm(info.tempo > 0 ? info.tempo : detection_.tempo);  // before the meter, which depends on it
    setMeterFields(info.meterId);
    barsCounted();

    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    waveformView.setData(detection_.peaks, detection_.beats, detection_.downbeats,
                         detection_.from, detection_.to, meterKey(), info.edited);
    placeWaveform();
    shown_ = info.shown;
    shownFor_ = info.shownFor;
    updateShown();
    lastStretchMarkerCount_ = -1;
    if (info.markerMode && GetTakeNumStretchMarkers(take) > 0)
        waveformView.setMarkerEditMode(true);
    updateUI();
    if (detection_.warning.empty())
        setStatus((ofOther ? "Beats of the same recording: " : "Earlier result: ") + juce::String(shownBeats()) + " beats, "
                      + bpmText(bpm_) + " BPM", Colors::text);
    else
        setStatus("Earlier result - " + fromUtf8(detection_.warning), Colors::warning);
    return true;
}

// Pointers alone do not tell: after a project was closed, REAPER can create an item of the
// next one at the same address. And a take can get another file.
bool MainComponent::currentItemValid() const
{
    auto* item = static_cast<MediaItem*>(currentItem_.item);
    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    return ReaperActions::isValid(item, take)
        && ReaperActions::itemKey(item, take) == currentItem_.guid
        && sameRecording(sourceLength(take), currentItem_.sourceLength);
}

// By the length, not the name: a file that is renamed or moved while the user works on its
// beats stays the same recording. 0 = unknown, e.g. media set offline.
bool MainComponent::sameRecording(double sourceLength, double otherLength)
{
    return sourceLength <= 0 || otherLength <= 0 || std::abs(sourceLength - otherLength) < 0.001;
}

void MainComponent::setBpm(double bpm)
{
    bpm_ = bpm;
    bpmEditor.setText(bpmText(bpm), false);
    bpmEditor.applyColourToAllText(Colors::accent);
    updateBpmHint();
}

void MainComponent::updateBpmHint()
{
    bpmEditor.setTooltip("Exact value: " + juce::String(bpm_, 3) + " BPM");
    updateGrid();
    updateMeterText();

    // The most useful of: a picked meter that cannot be written, what REAPER
    // gets in x/8 meters, the detected tempo after a correction, and a
    // different tempo written in the file name
    const auto detected = "detected: " + bpmText(detection_.tempo) + " BPM";
    const float named = FilenameParser::parse(currentItem_.name).bpm;
    juce::String hint, tip;
    const auto picked = meterId_ > 1 ? meterText(kMeters[meterId_ - 2]) : juce::String();
    const auto written = writtenMeter(detection_.timeSigNum, detection_.timeSigDenom);
    const bool differs = picked.isNotEmpty() && written != picked;
    if (differs)
    {
        hint = "written as " + written + " at this BPM";
        tip = "A bar of " + picked + " has no whole number of detected beats at this BPM. "
              "The tempo map gets " + written + ". Check the BPM.";
    }
    else if (detection_.timeSigDenom == 8)
    {
        hint = "= " + bpmText(Meter::toQuarterBpm(bpm_, 8)) + " BPM in quarter notes";
        tip = "REAPER's tempo counts quarter notes. A beat in this time signature is a dotted quarter. "
            + detected.substring(0, 1).toUpperCase() + detected.substring(1);
    }
    else if (std::abs(bpm_ - detection_.tempo) > 0.05)
        hint = detected;
    else if (named > 0 && std::abs(named - detection_.tempo) > 0.05f * detection_.tempo)
        hint = "file name: " + juce::String(named) + " BPM";
    bpmHintLabel.setColour(juce::Label::textColourId, differs ? Colors::warning : Colors::textDim);
    bpmHintLabel.setText(hint, juce::dontSendNotification);
    bpmHintLabel.setTooltip(tip);
}

// Every number looks the same, however it got there; the exact value is kept
void MainComponent::finishTyping(juce::TextEditor& field)
{
    const bool isTarget = &field == &targetBpmEditor;
    if (!detected_ || !isUsableBpmText(field.getText())) return;
    if (field.isEmpty() && isTarget) { refreshTarget(); return; }
    if (isTarget && !targetTyped_) return;
    // JUCE reports changes later; this call may come before the last of them
    if (std::abs(field.getText().getDoubleValue() - (isTarget ? targetBpm_ : bpm_)) > 0.051) field.onTextChange();
    field.setText(bpmText(isTarget ? targetBpm_ : bpm_), false);
    field.applyColourToAllText(isTarget ? Colors::text : Colors::accent);
    if (!isTarget) recountBars();
}

void MainComponent::updateGrid()
{
    waveformView.setGridBpm(static_cast<float>(bpm_),
                            shownBeats() == 0 ? 0.0f : detection_.beats[shown_.inside(detection_.beats).first]);
}

static BeatData toBeatData(const DetectionResult& d, double tempo)
{
    return {d.beats, d.downbeats, static_cast<decltype(BeatData::tempo)>(tempo),
            d.timeSigNum, d.timeSigDenom};
}

// Where the item plays: with a tempo map that is not the tempo at the start
double MainComponent::projectTempo() const
{
    if (!detected_ || !currentItemValid()) return ReaperActions::getProjectBpm();
    return ReaperActions::projectBpmForItem(static_cast<MediaItem_Take*>(currentItem_.take),
                                            static_cast<MediaItem*>(currentItem_.item),
                                            toBeatData(detection_, bpm_));
}

void MainComponent::refreshTarget()
{
    const double project = projectTempo();
    const auto label = "Project (" + bpmText(project) + " BPM)";
    const int id = matchRefCombo.getSelectedId();
    if (matchRefCombo.getItemText(matchRefCombo.indexOfItemId(1)) != label)
    {
        matchRefCombo.changeItemText(1, label);
        if (id == 1) matchRefCombo.setSelectedId(1, juce::dontSendNotification);  // shows the new text
    }

    double target = project;
    if (hasReference())
    {
        const auto it = cacheInfo_.find(matchRefGuids_[static_cast<size_t>(id - 2)]);
        if (it != cacheInfo_.end()) target = it->second.tempo;
        targetTyped_ = false;
    }

    if (targetTyped_ || targetBpmEditor.hasKeyboardFocus(true)) return;
    targetBpm_ = target;
    if (targetBpmEditor.getText() != bpmText(target))
    {
        targetBpmEditor.setText(bpmText(target), false);
        targetBpmEditor.applyColourToAllText(Colors::text);
    }
}

void MainComponent::saveCurrentItemState()
{
    if (currentItem_.guid.empty())
        return;

    // Match reference selection for this item ("" = project)
    matchRefSelection_[currentItem_.guid] =
        hasReference() ? matchRefGuids_[static_cast<size_t>(matchRefCombo.getSelectedId() - 2)] : "";

    if (!detected_)
        return;
    cache_[currentItem_.guid] = detection_;
    // Preserve the user's BPM correction (/2, x2, typed) - restoring the raw
    // detection_.tempo would silently revert it on every click away and back
    cacheInfo_[currentItem_.guid] = {currentItem_.name, currentItem_.sourceLength, bpm_,
                                     detection_.confidence, meterId_,
                                     autoDownbeats_, autoTimeSigNum_, autoTimeSigDenom_,
                                     waveformView.isMarkerEditMode(), waveformView.isEdited(), shown_, shownFor_,
                                     currentItem_.audioPath, ++cacheOrder_};
}

bool MainComponent::swapReplacedResult(bool redo)
{
    if (!detected_ || !replaced_ || replaced_->redo != redo || replaced_->guid != currentItem_.guid) return false;
    saveCurrentItemState();
    const auto& guid = currentItem_.guid;
    ReplacedResult shown{guid, cache_[guid], cacheInfo_[guid], applyUndoPoint_, !redo};
    cache_[guid] = std::move(replaced_->result);
    cacheInfo_[guid] = std::move(replaced_->info);
    cacheInfo_[guid].markerMode = false;  // the beats are what came back: show them
    applyUndoPoint_ = replaced_->applyUndoPoint;
    applyRedoPoint_.clear();
    replaced_ = std::move(shown);
    showCachedResult();
    setStatus(redo ? "The new detection is back" : "Your edited beats are back", Colors::text);
    return true;
}

// --- Detection ---

void MainComponent::startDetection()
{
    if (!modelLoaded_ || currentItem_.audioPath.empty() || detecting_ || !currentItemValid())
        return;

    if (auto problem = ActionRunner::unsupportedSource(static_cast<MediaItem_Take*>(currentItem_.take));
        !problem.empty())
    {
        if (!detected_) detectError_ = fromUtf8(problem);
        updateControls();
        setStatus(fromUtf8(problem), Colors::error);
        return;
    }

    saveCurrentItemState();  // comes back if the detection is cancelled or fails
    beingReplaced_.reset();
    if (detected_ && waveformView.isEdited())
        beingReplaced_ = ReplacedResult{currentItem_.guid, detection_, cacheInfo_[currentItem_.guid], applyUndoPoint_};
    detectError_.clear();
    setStatus("", Colors::text);
    detecting_ = true;
    detected_ = false;
    cancelRequested_ = false;
    showProgress("Starting...");
    refreshDetectButton();
    updateControls();

    currentItem_.part = playedPart(static_cast<MediaItem_Take*>(currentItem_.take),
                                   static_cast<MediaItem*>(currentItem_.item));
    checkedEdges_ = {};
    outdated_.clear();
    detectionThread_ = std::make_unique<DetectionThread>(*this, currentItem_);
    detectionThread_->startThread();
}

void MainComponent::showProgress(const juce::String& text)
{
    // A new one: JUCE's bar keeps its last value and would show it for a moment
    progressValue = 0.0;
    progressBar = std::make_unique<juce::ProgressBar>(progressValue);
    addAndMakeVisible(progressBar.get());
    progressLabel.setText(text, juce::dontSendNotification);
    progressLabel.setVisible(true);
}

void MainComponent::onDetectionComplete(const DetectionResult& result, const ItemState& startedFor)
{
    const auto& forGuid = startedFor.guid;
    const bool isCurrent = forGuid == currentItem_.guid
                           && sameRecording(startedFor.sourceLength, currentItem_.sourceLength);
    detecting_ = false;
    if (detectionThread_)
    {
        // The thread posted this callback as its final statement; wait for
        // run() to actually return before destroying the object
        detectionThread_->stopThread(2000);
        detectionThread_.reset();
    }

    progressBar->setVisible(false);
    progressLabel.setVisible(false);

    // No new result: the item keeps the one it had, with all manual edits
    if (!result.error.empty() && isCurrent && !detected_ && currentItemValid())
    {
        if (!showCachedResult() && result.error != BeatDetector::kCancelledError)
            detectError_ = fromUtf8(result.error);  // may contain a file path
        refreshTarget();
    }
    refreshDetectButton();
    if (!result.error.empty())
    {
        updateControls();
        const bool cancelled = result.error == BeatDetector::kCancelledError;
        setStatus(cancelled ? juce::String("Detection cancelled") : fromUtf8(result.error),
                  cancelled ? Colors::text : Colors::error);
        return;
    }
    if (beingReplaced_ && beingReplaced_->guid == forGuid)
        replaced_ = std::move(beingReplaced_);
    beingReplaced_.reset();

    // The user may have selected a DIFFERENT item (or none) while detection
    // ran - displaying or caching the result under the current item would
    // attach item A's beats to item B. Cache under the original GUID only.
    if (!isCurrent)
    {
        if (!forGuid.empty())
        {
            cache_[forGuid] = result;
            cacheInfo_[forGuid] = {startedFor.name, startedFor.sourceLength, result.tempo, result.confidence, 1,
                                   result.downbeats, result.timeSigNum, result.timeSigDenom};
            rebuildMatchRefCombo();
        }
        updateControls();
        setStatus("'" + shortened(fromUtf8(startedFor.name), 50) + "' is ready. Select it to see the result.", Colors::text);
        return;
    }

    detection_ = result;
    detected_ = true;

    // Snapshot the neural meter so the time-sig dropdown's Auto can
    // restore it after a manual override
    autoDownbeats_ = result.downbeats;
    autoTimeSigNum_ = result.timeSigNum;
    autoTimeSigDenom_ = result.timeSigDenom;
    setMeterFields(1);

    setBpm(result.tempo);

    // Undo now means the detection, not an Apply from before it
    if (replaced_ && replaced_->guid == forGuid) applyUndoPoint_.clear();

    // Waveform with beat overlay + grid BPM for overlay
    waveformView.setData(result.peaks, result.beats, result.downbeats, result.from, result.to, meterKey());
    placeWaveform();  // now, not with the next timer: a click can come first
    shown_ = {};
    shownFor_ = {};
    updateShown();
    barsCounted();

    targetTyped_ = false;

    // Save to cache info for "Match to:" dropdown
    saveCurrentItemState();
    rebuildMatchRefCombo();

    updateUI();
    refreshDetectButton();

    juce::String status;
    const int confidence = static_cast<int>(result.confidence * 100);
    const bool doubtful = confidence < 50;
    if (doubtful)
        status << "Low confidence (" << confidence << "%): check the beats in the waveform first";
    else
        status << shownBeats() << " beats, " << bpmText(result.tempo) << " BPM";
    if (!result.warning.empty()) status << " - " << fromUtf8(result.warning);
    setStatus(status, doubtful || !result.warning.empty() ? Colors::warning : Colors::success);

    if (!currentItem_.guid.empty())
    {
        // Evict oldest entries if cache exceeds limit (prevent unbounded memory growth)
        constexpr size_t kMaxCacheEntries = 50;
        if (cache_.size() > kMaxCacheEntries)
        {
            // Keep current item, evict others arbitrarily (unordered_map has no order)
            for (auto it = cache_.begin(); it != cache_.end(); )
            {
                if (it->first != currentItem_.guid && cache_.size() > kMaxCacheEntries)
                {
                    SavedResults::keep(it->first, toSaved(it->first));
                    it = cache_.erase(it);
                }
                else
                    ++it;
            }

            // Prune the side maps to the surviving GUIDs, otherwise they
            // grow unboundedly and the "Match to:" dropdown lists evicted
            // items forever (selecting one can only fail)
            for (auto it = cacheInfo_.begin(); it != cacheInfo_.end(); )
            {
                if (cache_.count(it->first) == 0)
                    it = cacheInfo_.erase(it);
                else
                    ++it;
            }
            for (auto it = matchRefSelection_.begin(); it != matchRefSelection_.end(); )
            {
                if (cache_.count(it->first) == 0)
                    it = matchRefSelection_.erase(it);
                else
                    ++it;
            }
            rebuildMatchRefCombo();
        }
    }
}

// --- Apply action ---

bool MainComponent::checkBpmField(juce::TextEditor& field)
{
    if (isUsableBpmText(field.getText())) return true;
    setStatus(kBpmRangeText, Colors::error);
    reveal(field);
    field.grabKeyboardFocus();
    return false;
}

void MainComponent::requestApply()
{
    if (!checkBpmField(bpmEditor)) return;
    if (actionMode_ == kMatchTempo && !checkBpmField(targetBpmEditor)) return;
    recountBars();  // a number still being typed counts as well
    applyAction();
}

void MainComponent::applyAction()
{
    if (!detected_)
        return;

    ActionRunner::Options options;
    options.userBpm = bpm_;
    ActionRunner::Reference reference;
    const ActionRunner::Reference* referencePtr = nullptr;

    switch (actionMode_)
    {
        case kMatchTempo:
        {
            if (!hasReference())
            {
                options.action = ActionRunner::Action::kMatchTempo;
                options.alignDownbeat = alignCheckbox.getToggleState();
                options.targetBpm = targetTyped_ ? targetBpm_ : 0;  // 0 = project tempo
                break;
            }
            options.action = ActionRunner::Action::kSync;
            const auto& refKey = matchRefGuids_[static_cast<size_t>(matchRefCombo.getSelectedId() - 2)];
            const auto cached = cache_.find(refKey);
            if (cached != cache_.end())
            {
                // The BPM shown in the list, incl. the user's correction
                const auto info = cacheInfo_.find(refKey);
                reference.data = toBeatData(cached->second,
                    info != cacheInfo_.end() && info->second.tempo > 0 ? info->second.tempo
                                                                       : cached->second.tempo);
                ActionRunner::findByKey(refKey, reference.item, reference.take);
                referencePtr = &reference;
            }
            break;
        }

        case kTempoMap:
            options.action = ActionRunner::Action::kTempoMap;
            options.tempoMode = static_cast<ReaperActions::TempoMapMode>(tempoMapModeCombo.getSelectedId());
            options.midi = static_cast<MidiMode>(midiCombo.getSelectedId());
            break;

        case kStretchMarkers:
        {
            options.action = ActionRunner::Action::kStretchMarkers;
            options.downbeatsOnly = markerModeCombo.getSelectedId() == 2;
            options.quantize = quantizeCombo.getSelectedId();
            options.strength = strengthSlider.getValue() / 100.0;
            const int stretchFlags[] = {1, 4, 2};
            options.stretchFlag = stretchFlags[stretchQualityCombo.getSelectedId() - 1];
            break;
        }

        case kClickTrack:
            options.action = ActionRunner::Action::kClickTrack;
            break;
    }

    const bool byHand = currentItemValid() && !editedMarkers_.empty()
        && markerPlaces(static_cast<MediaItem_Take*>(currentItem_.take)) == editedMarkers_;
    const auto result = runAction(options, referencePtr);

    // Apply replaced ALL stretch markers: re-enter marker mode with the new ones
    if (result && (options.action == ActionRunner::Action::kStretchMarkers
                   || options.action == ActionRunner::Action::kSync))
    {
        waveformView.setMarkerEditMode(false);
        lastStretchMarkerCount_ = -1; // force re-read
        waveformView.setMarkerEditMode(true);
        if (byHand) setStatus(statusLabel.getText() + ". Your marker edits were replaced: undo brings them back", Colors::warning);
        editedMarkers_.clear();
    }
}

bool MainComponent::runAction(const ActionRunner::Options& options,
                              const ActionRunner::Reference* reference)
{
    if (!currentItemValid())  // replaced since the last look at the selection
    {
        updateSelectedItem();
        return false;
    }
    const auto result = ActionRunner::run(static_cast<MediaItem*>(currentItem_.item),
                                          static_cast<MediaItem_Take*>(currentItem_.take),
                                          toBeatData(detection_, detection_.tempo), options, reference);
    setStatus(result.message, result.level == ActionRunner::Level::kSuccess ? Colors::success
                            : result.level == ActionRunner::Level::kWarning ? Colors::warning
                                                                            : Colors::error);
    lastRun_ = options;
    if (result.count > 0)
    {
        // It still plays the same part, also if it got longer or shorter with its music
        if (shownFor_[0] > 0)
            shownFor_ = placeOf(static_cast<MediaItem*>(currentItem_.item), static_cast<MediaItem_Take*>(currentItem_.take));
        const char* point = Undo_CanUndo2(nullptr);
        applyUndoPoint_ = point ? point : "";
        applyRedoPoint_.clear();
    }
    return result.count > 0;
}

bool MainComponent::undoLastApply(bool redo)
{
    auto& from = redo ? applyRedoPoint_ : applyUndoPoint_;
    auto& to   = redo ? applyUndoPoint_ : applyRedoPoint_;
    const char* point = redo ? Undo_CanRedo2(nullptr) : Undo_CanUndo2(nullptr);
    if (from.empty() || !point || from != point) return false;

    Main_OnCommand(redo ? 40030 : 40029, 0);
    lastStretchMarkerCount_ = -1;  // show the new state on the next timer tick
    to = from;
    from.clear();
    setStatus(redo ? "Redone: " + fromUtf8(to) : "Undone: " + fromUtf8(to), Colors::text);
    return true;
}

bool MainComponent::keyPressed(const juce::KeyPress& key)
{
    // Same shortcuts as in the waveform, wherever the focus is in the window
    if (detected_)
        return waveformView.keyPressed(key);

    if (key.getKeyCode() == juce::KeyPress::spaceKey)
    {
        Main_OnCommand(40044, 0);  // Transport: Play/Stop
        return true;
    }
    return false;
}

// --- Button callbacks ---

void MainComponent::buttonClicked(juce::Button* button)
{
    if (button == &detectButton)
    {
        if (detecting_)
        {
            // Acting as the Cancel button - signal the thread and let the
            // pipeline's shouldCancel polling wind it down cooperatively
            if (detectionThread_)
                detectionThread_->signalThreadShouldExit();
            cancelRequested_ = true;  // disabled until completion
            refreshDetectButton();
            setStatus("Cancelling...", Colors::text);
        }
        else if (modelState_ == kModelDownloading)
        {
            if (modelThread_) modelThread_->cancelDownload();
            cancelRequested_ = true;
            refreshDetectButton();
        }
        else if (modelState_ == kModelFailed)
            startModelThread();
        else if (detected_ && waveformView.isEdited() && discardConfirmUntil_ == 0)
        {
            // Edits are work: ask, in the button itself (a dialog would open
            // behind an always-on-top window). The timer takes it back.
            discardConfirmUntil_ = juce::Time::getMillisecondCounter() + 4000;
            refreshDetectButton();
            setStatus(kDiscardText, Colors::warning);
        }
        else
        {
            discardConfirmUntil_ = 0;
            startDetection();
        }
    }
    else if (button == &applyButton)
        requestApply();
    else if (button == &bpmHalfBtn || button == &bpmDoubleBtn)
    {
        const double bpm = button == &bpmHalfBtn ? bpm_ / 2 : bpm_ * 2;
        if (bpm >= kMinBpm && bpm <= kMaxBpm)
        {
            setBpm(bpm);
            recountBars();
            MarkProjectDirty(nullptr);
        }
        else setStatus(kBpmRangeText, Colors::error);  // and keep the value
    }
    else if (button == &setSessionTempoBtn)
    {
        if (!checkBpmField(bpmEditor)) return;
        ActionRunner::Options options;
        options.action = ActionRunner::Action::kSetSession;
        options.userBpm = bpm_;
        if (midiCombo.isVisible()) options.midi = static_cast<MidiMode>(midiCombo.getSelectedId());
        if (runAction(options))
        {
            targetTyped_ = false;
            refreshTarget();
        }
    }
    else if (button == &metronomeBtn)
    {
        Main_OnCommand(40364, 0);  // Toggle metronome
        setGold(metronomeBtn, GetToggleCommandState(40364) == 1);
    }
    else if (button == &optionsButton)
        showOptionsMenu(optionsButton);
    else if (button == &supportButton)
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel(&lookAndFeel_);
        menu.addItem(1, "Ko-fi");
        menu.addItem(2, "Buy Me a Coffee");
        menu.addItem(3, "PayPal");
        menu.addSeparator();
        menu.addItem(4, "GitHub");

        // Async: a synchronous modal loop would leave `this` dangling if
        // the window is destroyed while the menu is open (and the item
        // polling timer keeps mutating state under the modal loop)
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&supportButton),
                           [](int choice)
        {
            juce::URL url;
            switch (choice)
            {
                case 1: url = juce::URL("https://ko-fi.com/quickmd"); break;
                case 2: url = juce::URL("https://buymeacoffee.com/bsroczynskh"); break;
                case 3: url = juce::URL("https://www.paypal.com/paypalme/b451c"); break;
                case 4: url = juce::URL("https://github.com/b451c/ReaBeat"); break;
                default: return;
            }
            url.launchInDefaultBrowser();
        });
    }
}

void MainComponent::comboBoxChanged(juce::ComboBox*) {}

void MainComponent::mouseDown(const juce::MouseEvent& e)
{
    if (e.originalComponent == &titleLabel)
        showOptionsMenu(titleLabel);
}

void MainComponent::showOptionsMenu(juce::Component& target)
{
    juce::PopupMenu menu, scaleMenu;
    menu.setLookAndFeel(&lookAndFeel_);
    menu.addItem(1, onIsDocked && onIsDocked() ? "Undock window" : "Dock window");

    scaleMenu.addItem(10, "100%", true, uiScale_ < 1.125f);
    scaleMenu.addItem(11, "125%", true, uiScale_ >= 1.125f && uiScale_ < 1.375f);
    scaleMenu.addItem(12, "150%", true, uiScale_ >= 1.375f && uiScale_ < 1.75f);
    scaleMenu.addItem(13, "200%", true, uiScale_ >= 1.75f);
    menu.addSubMenu("UI scale", scaleMenu);
    menu.addItem(2, "Show tooltips", true, tooltipWindow_ != nullptr);
    menu.addSeparator();
    menu.addItem(3, "User guide");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&target),
        [safe = juce::Component::SafePointer<MainComponent>(this)](int choice)
    {
        auto* self = safe.getComponent();
        if (!self) return;
        if (choice == 1 && self->onToggleDock)
            self->onToggleDock();
        else if (choice == 2)
        {
            const bool enable = self->tooltipWindow_ == nullptr;
            self->setTooltipsEnabled(enable);
            savePref("tooltips", enable);
        }
        else if (choice == 3)
            juce::URL("https://b451c.github.io/ReaBeat/guide.html").launchInDefaultBrowser();
        else if (choice == 10) self->setUiScale(1.0f);
        else if (choice == 11) self->setUiScale(1.25f);
        else if (choice == 12) self->setUiScale(1.5f);
        else if (choice == 13) self->setUiScale(2.0f);
    });
}

// On Linux JUCE takes the program for inactive while a window of REAPER itself
// has the focus, as after a click on an item, and would show no tooltips
struct Tooltips : juce::TooltipWindow
{
    using juce::TooltipWindow::TooltipWindow;
#if JUCE_LINUX || JUCE_BSD
    juce::String getTipFor(juce::Component& c) override
    {
        auto* client = dynamic_cast<juce::TooltipClient*>(&c);
        if (!client || c.isCurrentlyBlockedByAnotherModalComponent()
            || juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown()) return {};
        return client->getTooltip();
    }
#endif
};

void MainComponent::setTooltipsEnabled(bool enabled)
{
    if (!enabled) tooltipWindow_.reset();
    else if (!tooltipWindow_) tooltipWindow_ = std::make_unique<Tooltips>(this, 600);
}

void MainComponent::setUiScale(float scale)
{
    uiScale_ = juce::jlimit(1.0f, 2.0f, scale);
    if (SetExtState)
    {
        char buf[16];
        snprintf(buf, sizeof(buf), "%.2f", uiScale_);
        SetExtState("ReaBeat", "uiscale", buf, true);
    }
    if (onUiScaleChanged)
        onUiScaleChanged();
    resized();
    repaint();
}

// --- UI helpers ---

void MainComponent::setActionMode(ActionMode mode)
{
    actionMode_ = mode;
    updateControls();
}

void MainComponent::updateControls()
{
    for (juce::Component* c : std::initializer_list<juce::Component*>{&wavePanel_, &bpmPanel_, &viewport_, &applyButton})
        c->setVisible(detected_);
    updateEmptyScreen();

    const bool match = actionMode_ == kMatchTempo, sync = match && hasReference();
    const bool stretch = actionMode_ == kStretchMarkers, moves = quantizeCombo.getSelectedId() > ReaperActions::kOff
        && !(quantizeCombo.getSelectedId() == ReaperActions::kBars && markerModeCombo.getSelectedId() == 2);
    auto show = [](bool visible, std::initializer_list<juce::Component*> components)
    {
        for (auto* c : components) c->setVisible(visible);
    };
    show(match, {&matchRefLabel, &matchRefCombo});
    show(match && !sync, {&targetBpmLabel, &targetBpmEditor, &alignCheckbox});
    show(sync, {&refNoteLabel});
    show(!sync, {&hintLabel});
    show(actionMode_ == kTempoMap, {&tempoModeLabel, &tempoMapModeCombo, &midiLabel, &midiCombo});
    show(stretch, {&quantizeLabel, &quantizeCombo, &markerModeLabel, &markerModeCombo,
                   &stretchQualityLabel, &stretchQualityCombo});
    show(stretch && moves, {&strengthLabel, &strengthSlider});

    hintLabel.setText(kHints[stretch && !moves ? 4 : actionMode_], juce::dontSendNotification);
    applyButton.setButtonText(sync ? kSyncText : kApplyTexts[actionMode_]);
    resized();
    repaint();
}

void MainComponent::updateNumbers()
{
    const int percent = static_cast<int>(detection_.confidence * 100);
    beatCountLabel.setText(juce::String(shownBeats()) + " beats, "
                               + juce::String(static_cast<int>(shown_.countBars(detection_.downbeats, detection_.beats))) + " bars",
                           juce::dontSendNotification);
    confidenceLabel.setText(juce::String(percent) + "% confidence", juce::dontSendNotification);
    confidenceLabel.setColour(juce::Label::textColourId, percent >= 80 ? Colors::confHigh
                                                       : percent >= 50 ? Colors::confMed : Colors::confLow);
    if (detected_) resized();  // the numbers stand next to each other
}

void MainComponent::updateHelpLine()
{
    const int gaps = waveformView.isMarkerEditMode() ? 0 : waveformView.numGaps();
    gapLabel.setText(gaps == 0 ? juce::String()
                               : juce::String(gaps) + (gaps == 1 ? " gap" : " gaps") + " - press N",
                     juce::dontSendNotification);
    juce::String help = waveformView.isMarkerEditMode()
                            ? "Double-click: add marker   Drag: move   Right-click: delete   Wheel: zoom"
                      : waveformView.isOverBeat()
                            ? "Drag: move   Double-click: bar line on/off   Right-click: delete"
                            : "Double-click: add beat   Drag: move   Right-click: delete   Wheel: zoom";

    // The gaps matter more than the reminder of the gestures
    const auto line = juce::Rectangle<int>(kMarginX, helpLabel.getY(), waveformView.getWidth(), helpLabel.getHeight());
    const int gapW = gaps > 0 ? ReaBeatLookAndFeel::widthOf(gapLabel) : 0;
    const int room = line.getWidth() - (gapW > 0 ? gapW + kGap : 0);
    helpLabel.setText(help, juce::dontSendNotification);
    if (ReaBeatLookAndFeel::widthOf(helpLabel) > room)  // narrow: without the least important one
        helpLabel.setText(help.replace("   Wheel: zoom", ""), juce::dontSendNotification);
    const int helpW = ReaBeatLookAndFeel::widthOf(helpLabel);
    const bool shown = line.getHeight() > 0;
    gapLabel.setVisible(shown && gapW > 0);
    gapLabel.setBounds(line.withLeft(line.getRight() - gapW));
    helpLabel.setVisible(shown && helpW <= room);
    helpLabel.setBounds(line.withWidth(helpLabel.isVisible() ? helpW : line.getWidth()));
}

void MainComponent::updateEmptyScreen()
{
    juce::String error, text;
    if (detected_ || detecting_) {}
    else if (modelState_ == kModelDownloading)
        text = "One-time download of the detection model (79 MB).";
    else if (modelState_ == kModelFailed)
    {
        // An error that says what to do itself ends with a full stop
        error = modelProblem_ == ModelProblem::cancelled ? juce::String() : modelError_;
        if (!OrtRuntime::isUsable())
            text = "Restart REAPER afterwards.";
        else if (modelProblem_ == ModelProblem::cancelled)
            text = "ReaBeat needs its detection model (79 MB). Click Try again to download it.";
        else if (modelProblem_ == ModelProblem::download)
            text = juce::String("Click Try again. You can also put ") + ModelManager::kModelFilename
                 + " into the REAPER UserPlugins folder.";
    }
    else if (!currentItem_.item)
        text = "Select an audio item in REAPER, then click Detect Beats.";
    else if (currentItem_.audioPath.empty())
        text = "This item has no audio to analyse (MIDI or empty).";
    else if (detectError_.isNotEmpty())
        error = detectError_;
    else
        text = "Click Detect Beats to find the beats in this item.";

    const bool changed = emptyLabel.getText() != text || emptyErrorLabel.getText() != error;
    emptyErrorLabel.setText(error, juce::dontSendNotification);
    emptyLabel.setText(text, juce::dontSendNotification);
    emptyErrorLabel.setVisible(!detected_);
    emptyLabel.setVisible(!detected_);
    if (changed && !detected_)
    {
        resized();
        repaint();
    }
}

void MainComponent::updateUI()
{
    if (!detected_) return;

    updateNumbers();
    updateBpmHint();
    updateControls();
}

void MainComponent::setStatus(const juce::String& msg, juce::Colour colour)
{
    statusLabel.setText(msg, juce::dontSendNotification);
    statusLabel.setTooltip(msg);
    statusLabel.setColour(juce::Label::textColourId, colour);
}

void MainComponent::setMeterFields(int meterId)
{
    const bool manual = meterId >= 2 && meterId < 2 + static_cast<int>(std::size(kMeters));
    meterId_ = manual ? meterId : 1;
    const auto m = manual ? kMeters[meterId - 2] : TimeSignature{autoTimeSigNum_, autoTimeSigDenom_};
    detection_.timeSigNum = manual
        ? Meter::countedNumerator(m.num, m.denom, Meter::beatFactor(bpm_, detection_.beats)) : m.num;
    detection_.timeSigDenom = m.denom;
}

juce::String MainComponent::writtenMeter(int num, int denom) const
{
    const auto s = Meter::writtenSignature(num, denom, Meter::barFactor(bpm_, detection_.beats, num, denom));
    return meterText({s.num, s.denom});
}

void MainComponent::updateMeterText()
{
    const auto automatic = writtenMeter(autoTimeSigNum_, autoTimeSigDenom_);
    timeSigCombo.changeItemText(1, "Auto (" + automatic + ")");
    // In Auto show just the meter. The trailing space keeps the combo from
    // selecting the manual entry of the same name.
    if (meterId_ == 1)
        timeSigCombo.setText(automatic + " ", juce::dontSendNotification);
    else
        timeSigCombo.setSelectedId(meterId_, juce::dontSendNotification);
}

std::vector<float> MainComponent::barsForMeter() const
{
    // Beats may have been moved or deleted since the bars were noted
    std::vector<float> bars;
    for (float d : autoDownbeats_)
        for (auto it = std::lower_bound(detection_.beats.begin(), detection_.beats.end(), d - 0.025f);
             it != detection_.beats.end() && *it <= d + 0.025f; ++it)
            if (bars.empty() || *it > bars.back()) { bars.push_back(*it); break; }

    return MeterOverride::downbeats(detection_.beats, bars, {autoTimeSigNum_, autoTimeSigDenom_},
                                    {detection_.timeSigNum, detection_.timeSigDenom});
}

void MainComponent::barsCounted()
{
    barsBpm_ = bpm_;
    waveformView.setBarsBpm(bpm_);
}

void MainComponent::recountBars()
{
    if (!detected_) return;
    const int before = detection_.timeSigNum;
    const bool byHand = meterId_ > 1 && detection_.downbeats != barsForMeter();
    setMeterFields(meterId_);
    if (detection_.timeSigNum == before) { barsCounted(); return; }
    if (byHand && juce::exactlyEqual(bpm_, barsBpm_))
    {
        detection_.timeSigNum = before;  // the beats were edited, not the BPM
        return;
    }
    detection_.downbeats = barsForMeter();
    if (byHand)
    {
        applyUndoPoint_.clear();  // newer than the last Apply
        applyRedoPoint_.clear();
    }
    waveformView.setMeter(detection_.downbeats, meterKey(), byHand);
    barsCounted();
    saveCurrentItemState();
    updateUI();
    // Among the stretch markers undo is REAPER's own
    if (byHand)
        setStatus(waveformView.isMarkerEditMode()
                      ? "Bars counted again for this BPM. Click BEATS, then undo, to get your bar lines back."
                      : "Bars counted again for this BPM. Undo brings your bar lines back.", Colors::text);
}

void MainComponent::applyTimeSigSelection(int meterId)
{
    if (!detected_ || meterId < 1) return;
    if (meterId != meterId_)
    {
        setMeterFields(meterId);
        detection_.downbeats = barsForMeter();
        applyUndoPoint_.clear();
        applyRedoPoint_.clear();
        waveformView.setMeter(detection_.downbeats, meterKey());
        barsCounted();
        saveCurrentItemState();
        MarkProjectDirty(nullptr);
    }
    updateUI();
}

bool MainComponent::hasReference() const
{
    const int idx = matchRefCombo.getSelectedId() - 2;
    return idx >= 0 && idx < static_cast<int>(matchRefGuids_.size());
}

void MainComponent::rebuildMatchRefCombo()
{
    // The detected items of this project, in the order they are in it: so they are
    // easy to find, and the track number tells equal file names apart
    struct Entry { std::string guid; int track; double position; };
    std::vector<Entry> entries;
    for (auto& [guid, info] : cacheInfo_)
        if (guid != currentItem_.guid) entries.push_back({guid, 0, 0});
    if (!entries.empty())
    {
        std::unordered_map<std::string, MediaItem*> items;
        for (int i = 0, n = CountMediaItems(nullptr); i < n; ++i)
            if (auto* item = GetMediaItem(nullptr, i))
                if (auto* take = GetActiveTake(item))
                    items[ReaperActions::itemKey(item, take)] = item;
        for (auto& e : entries)
            if (const auto it = items.find(e.guid); it != items.end())
            {
                e.track = static_cast<int>(GetMediaTrackInfo_Value(GetMediaItem_Track(it->second), "IP_TRACKNUMBER"));
                e.position = GetMediaItemInfo_Value(it->second, "D_POSITION");
            }
        // Those of other projects cannot be used here
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry& e) { return e.track == 0; }), entries.end());
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b)
        {
            return std::tie(a.track, a.position, a.guid) < std::tie(b.track, b.position, b.guid);
        });
    }

    matchRefCombo.clear(juce::dontSendNotification);
    matchRefGuids_.clear();
    matchRefNames_.clear();
    matchRefCombo.addItem("Project", 1);  // refreshTarget() adds the tempo

    const auto saved = matchRefSelection_.find(currentItem_.guid);
    int selected = 1;
    for (auto& e : entries)
    {
        const int id = static_cast<int>(matchRefGuids_.size()) + 2;
        matchRefGuids_.push_back(e.guid);
        matchRefNames_.push_back(juce::String(e.track) + ": " + fromUtf8(cacheInfo_[e.guid].name));
        matchRefCombo.addItem(matchRefNames_.back(), id);
        if (saved != matchRefSelection_.end() && saved->second == e.guid) selected = id;
    }
    if (entries.empty())
    {
        constexpr int kNoReferenceId = 1000;
        matchRefCombo.addItem("Detect another item to use it as reference", kNoReferenceId);
        matchRefCombo.setItemEnabled(kNoReferenceId, false);
    }
    matchRefCombo.setSelectedId(selected, juce::dontSendNotification);
    updateMatchRefTexts();
    refreshTarget();
}

void MainComponent::updateMatchRefTexts()
{
    for (size_t i = 0; i < matchRefNames_.size(); ++i)
    {
        const auto& info = cacheInfo_[matchRefGuids_[i]];
        const auto tail = " - " + bpmText(info.tempo) + " BPM" + (info.confidence < 0.5f ? ", low confidence" : "");
        const int room = matchRefCombo.getWidth() - ReaBeatLookAndFeel::comboTextWidth(tail);
        const auto text = shortenedToWidth(matchRefNames_[i], lookAndFeel_.getComboBoxFont(matchRefCombo), room) + tail;
        const int id = static_cast<int>(i) + 2;
        if (matchRefCombo.getItemText(matchRefCombo.indexOfItemId(id)) == text) continue;
        const bool selected = matchRefCombo.getSelectedId() == id;
        matchRefCombo.changeItemText(id, text);
        if (selected) matchRefCombo.setSelectedId(id, juce::dontSendNotification);  // shows the new text
    }
}

// --- Model ---

void MainComponent::startModelThread()
{
    if (modelThread_) return;
    modelState_ = kModelLoading;
    modelError_.clear();
    modelProblem_ = ModelProblem::none;
    cancelRequested_ = false;
    clearStatus();
    refreshDetectButton();
    modelThread_ = std::make_unique<ModelThread>(*this);
    modelThread_->startThread();
}

void MainComponent::onModelDownloading(float progress)
{
    if (modelState_ != kModelLoading && modelState_ != kModelDownloading) return;
    modelState_ = kModelDownloading;
    if (!progressBar->isVisible())
    {
        showProgress("Downloading model...");
        resized();
    }
    progressValue = progress;
    clearStatus();
    refreshDetectButton();
}

void MainComponent::onModelThreadDone(bool ok, bool downloaded, ModelProblem problem, const juce::String& error)
{
    modelThread_.reset();  // it posted this as its final statement
    progressBar->setVisible(false);
    progressLabel.setVisible(false);
    cancelRequested_ = false;

    modelLoaded_ = ok;
    modelState_ = ok ? kModelReady : kModelFailed;
    modelProblem_ = problem;
    modelError_ = error;
    clearStatus();
    if (ok && downloaded)
        setStatus("Model downloaded. Ready.", Colors::text);
    else if (problem == ModelProblem::cancelled)
        setStatus("Download cancelled", Colors::text);
    refreshDetectButton();
    updateControls();
}

void MainComponent::refreshDetectButton()
{
    const bool hasAudio = !currentItem_.audioPath.empty();
    juce::String text = "Detect Beats", tip;
    bool enabled = false, gold = false;

    if (discardConfirmUntil_ != 0
        && static_cast<int32_t>(juce::Time::getMillisecondCounter() - discardConfirmUntil_) >= 0)
    {
        discardConfirmUntil_ = 0;
        if (statusLabel.getText() == kDiscardText) clearStatus();
    }

    if (detecting_)
    {
        // The button doubles as Cancel: the pipeline polls for it, so this is
        // a clean cooperative stop
        text = "Cancel";
        tip = "Cancel the running detection";
        enabled = !cancelRequested_;
    }
    else if (modelState_ == kModelLoading)
    {
        text = "Loading model...";
        tip = "Loading the detection model";
    }
    else if (modelState_ == kModelDownloading)
    {
        text = "Cancel";
        tip = "Cancel the download of the detection model";
        enabled = !cancelRequested_;
    }
    else if (modelState_ == kModelFailed && !OrtRuntime::isUsable())
    {
        // It is loaded once, when REAPER starts, so trying again is pointless
        tip = modelError_ + ". Restart REAPER afterwards.";
    }
    else if (modelState_ == kModelFailed)
    {
        text = "Try again";
        tip = emptyLabel.getText();
        enabled = gold = true;
    }
    else if (discardConfirmUntil_ != 0)
    {
        text = "Discard edits?";
        tip = kDiscardText;
        enabled = true;
    }
    else
    {
        tip = hasAudio ? "Run neural beat detection on the selected audio item"
            : currentItem_.item ? "Selected item has no audio (MIDI or empty)"
                                : "Select an audio item in REAPER";
        enabled = hasAudio;
        gold = enabled && !detected_;  // with a result, the next step is Apply
    }

    setGold(detectButton, gold);
    detectButton.setButtonText(text);
    detectButton.setEnabled(enabled);
    if (detectButton.getTooltip() != tip) detectButton.setTooltip(tip);
    updateEmptyScreen();
}
