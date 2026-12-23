#include "MainComponent.h"
#include "ReaperActions.h"
#include "ActionRunner.h"
#include "MeterOverride.h"
#include "ModelManager.h"
#include "FilenameParser.h"
#include "BinaryData.h"
#include "OrtRuntime.h"

#include "ReaperApi.h"  // REAPER API (minimal function set)


// --- Custom LookAndFeel for radio buttons (circles instead of checkboxes) ---

class RadioLookAndFeel : public juce::LookAndFeel_V4
{
public:
    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& btn,
                          bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override
    {
        auto fontSize = juce::jmin(15.0f, static_cast<float>(btn.getHeight()) * 0.75f);
        auto tickWidth = fontSize * 1.1f;
        auto r = juce::Rectangle<float>(4.0f, (btn.getHeight() - tickWidth) * 0.5f, tickWidth, tickWidth);

        if (btn.getRadioGroupId() > 0)
        {
            // Draw as radio button (circle)
            g.setColour(juce::Colour(0xff3a3a3a));
            g.fillEllipse(r);
            g.setColour(juce::Colour(0xff555555));
            g.drawEllipse(r.reduced(0.5f), 1.0f);

            if (btn.getToggleState())
            {
                auto inner = r.reduced(tickWidth * 0.25f);
                g.setColour(juce::Colour(0xffc8a040));
                g.fillEllipse(inner);
            }
        }
        else
        {
            // Draw as checkbox (square with tick)
            g.setColour(juce::Colour(0xff3a3a3a));
            g.fillRoundedRectangle(r, 2.0f);
            g.setColour(juce::Colour(0xff555555));
            g.drawRoundedRectangle(r.reduced(0.5f), 2.0f, 1.0f);

            if (btn.getToggleState())
            {
                g.setColour(juce::Colour(0xffc8a040));
                auto tick = r.reduced(3.0f);
                g.drawLine(tick.getX(), tick.getCentreY(),
                           tick.getCentreX(), tick.getBottom(), 2.0f);
                g.drawLine(tick.getCentreX(), tick.getBottom(),
                           tick.getRight(), tick.getY(), 2.0f);
            }
        }

        g.setColour(btn.findColour(juce::ToggleButton::textColourId));
        g.setFont(fontSize);
        g.drawFittedText(btn.getButtonText(),
                         btn.getLocalBounds().withTrimmedLeft(static_cast<int>(tickWidth + 8.0f)),
                         juce::Justification::centredLeft, 1);
    }
};

static RadioLookAndFeel radioLookAndFeel;

// --- Text helpers ---

// REAPER and std::string carry UTF-8. juce::String's char* constructor expects
// plain ASCII, and cutting a std::string by bytes can split a character.
static juce::String fromUtf8(const std::string& s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

static juce::String shortened(const juce::String& s, int maxChars)
{
    return s.length() > maxChars ? s.substring(0, maxChars - 3) + "..." : s;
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
static const char* const kBpmRangeText = "BPM must be between 20 and 960";

// An empty field is fine: it means "use the detected / project tempo"
static bool isUsableBpmText(const juce::String& text)
{
    if (text.trim().isEmpty()) return true;
    const double v = text.getDoubleValue();
    return v >= kMinBpm && v <= kMaxBpm;
}

// Layout; the rows themselves are in headerRows(), resultRows() and actionRows()
static constexpr int kMarginX = 16, kMarginY = 10;
static constexpr int kMinWaveH = 60;
static constexpr int kWaveGap = 6;         // between the waveform and the BPM row
static constexpr int kMinActionsH = 72;    // less is not worth scrolling in
static constexpr int kApplyGap = 8, kApplyH = 28, kApplyStatusGap = 4;
static constexpr int kStatusH = 28;        // two lines: warnings can be long
static constexpr int kCompactApplyW = 110; // Apply next to the status
static constexpr int kMinCompactW = 400;
static constexpr int kMinResultsW = 466;   // BPM row with beat count and confidence
static constexpr int kScrollBarW = 8;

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
    DetectionThread(MainComponent& owner, const std::string& filePath,
                    const std::string& itemGuid, const std::string& itemName)
        : juce::Thread("ReaBeat Detection"),
          safeOwner_(&owner),
          filePath_(filePath),
          itemGuid_(itemGuid),
          itemName_(itemName),
          detector_(owner.beatDetector_) {}

    void run() override
    {
        // shouldCancel makes stopThread() cooperative - without it the
        // destructor's timeout would killThread() mid Ort::Run
        auto result = detector_.detectFile(filePath_,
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
            [this]() { return threadShouldExit(); });

        auto safe = safeOwner_;
        juce::MessageManager::callAsync(
            [safe, result = std::move(result), guid = itemGuid_, name = itemName_]()
        {
            if (auto* owner = safe.getComponent())
                owner->onDetectionComplete(result, guid, name);
        });
    }

private:
    juce::Component::SafePointer<MainComponent> safeOwner_;
    std::string filePath_;
    std::string itemGuid_;
    std::string itemName_;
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
        signalThreadShouldExit();
        download_.cancel();
        stopThread(20000);
    }

    void run() override
    {
        juce::String error;
        bool downloaded = false;
        const bool ok = loadExisting(error) || (!threadShouldExit() && canDownload_ && fetch(error, downloaded));

        juce::MessageManager::callAsync([safe = safeOwner_, ok, downloaded, error]()
        {
            if (auto* owner = safe.getComponent())
                owner->onModelThreadDone(ok, downloaded, error);
        });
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
                error = "The model file is fine but ONNX Runtime could not load it";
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
        error = "The model was downloaded but ONNX Runtime could not load it";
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

    juce::Component::SafePointer<MainComponent> safeOwner_;
    BeatDetector& detector_;
    ModelDownload download_;
    bool canDownload_ = true;
};

// UI scale for a user who never chose one. Only Windows needs it: macOS sizes
// are points already, and on Linux JUCE has its own display scale. A process
// without DPI awareness reports 96 dpi here and is scaled by Windows itself.
static float defaultUiScale()
{
#ifdef _WIN32
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);  // Windows 10 1607+
    static const auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    const float dpiScale = getDpi ? static_cast<float>(getDpi(GetMainHwnd())) / 96.0f : 1.0f;
    float best = 1.0f;
    for (float s : {1.25f, 1.5f, 2.0f})  // the largest menu entry that is not too big
        if (s <= dpiScale + 0.01f) best = s;
    return best;
#else
    return 1.0f;
#endif
}

// --- Constructor ---

MainComponent::MainComponent()
    : icon_(juce::ImageFileFormat::loadFrom(BinaryData::icon_png, BinaryData::icon_pngSize))
{
    // Header
    titleLabel.setText("ReaBeat", juce::dontSendNotification);
    titleLabel.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    titleLabel.setColour(juce::Label::textColourId, Colors::accent);
    titleLabel.setInterceptsMouseClicks(true, false);
    titleLabel.addMouseListener(this, false);
    addAndMakeVisible(titleLabel);

    versionLabel.setText("v" REABEAT_VERSION, juce::dontSendNotification);
    versionLabel.setFont(juce::FontOptions(11.0f));
    versionLabel.setColour(juce::Label::textColourId, Colors::textDim);
    addAndMakeVisible(versionLabel);

    metronomeBtn.setColour(juce::TextButton::buttonColourId, Colors::buttonBg);
    metronomeBtn.setColour(juce::TextButton::textColourOnId, Colors::textDim);
    metronomeBtn.setTooltip("Toggle REAPER metronome");
    metronomeBtn.addListener(this);
    resultsPanel_.addChildComponent(metronomeBtn);

    supportButton.setColour(juce::TextButton::buttonColourId, Colors::buttonBg);
    supportButton.setColour(juce::TextButton::textColourOnId, Colors::textDim);
    supportButton.addListener(this);
    addAndMakeVisible(supportButton);

    // Source
    sourceLabel.setText("Select an audio item in REAPER", juce::dontSendNotification);
    sourceLabel.setFont(juce::FontOptions(12.0f));
    sourceLabel.setColour(juce::Label::textColourId, Colors::textDim);
    addAndMakeVisible(sourceLabel);

    detectButton.setColour(juce::TextButton::buttonColourId, Colors::accent);
    detectButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xff1e1e1e));
    detectButton.addListener(this);
    detectButton.setEnabled(false);
    detectButton.setTooltip("Run neural beat detection on the selected audio item");
    addAndMakeVisible(detectButton);

    // Waveform
    resultsPanel_.addChildComponent(waveformView);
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
        updateGrid();

        // Update beat/bar counts
        int bars = downbeats.empty() ? 0 : static_cast<int>(downbeats.size());
        char bc[64];
        snprintf(bc, sizeof(bc), "%zu beats | %d bars", beats.size(), bars);
        beatCountLabel.setText(bc, juce::dontSendNotification);

        char msg[64];
        snprintf(msg, sizeof(msg), "%zu beats (edited)", beats.size());
        setStatus(msg, Colors::warning);
    };

    waveformView.onMeterRestored = [this](int id)
    {
        setMeterFields(id);
        updateUI();
    };
    waveformView.onUndoRequested = [this](bool redo) { return undoLastApply(redo); };

    waveformView.onApplyRequested = [this]() { requestApply(); };

    // Marker edit mode callbacks: direct REAPER stretch marker manipulation.
    // Detection beat times ARE source positions (detection reads the source
    // file from 0), so srcTime maps to REAPER srcpos with no takeOffset term.
    waveformView.onMarkerAdd = [this](float srcTime)
    {
        if (!currentItemValid()) return;
        auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
        auto* item = static_cast<MediaItem*>(currentItem_.item);
        double src = static_cast<double>(srcTime);
        double dst = ReaperActions::interpolateDst(take, src);
        const bool ok = ReaperActions::addOneStretchMarker(take, item, src, dst) >= 0;
        lastStretchMarkerCount_ = -1;
        setStatus(ok ? "Stretch marker added" : "Could not add a stretch marker here",
                  ok ? Colors::success : Colors::warning);
    };

    waveformView.onMarkerMove = [this](float oldSrc, float newSrc)
    {
        if (!currentItemValid()) return;
        auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
        auto* item = static_cast<MediaItem*>(currentItem_.item);
        const bool ok = ReaperActions::moveOneStretchMarker(take, item,
            static_cast<double>(oldSrc), static_cast<double>(newSrc));
        lastStretchMarkerCount_ = -1;
        setStatus(ok ? "Stretch marker moved" : "Could not move the stretch marker",
                  ok ? Colors::success : Colors::warning);
    };

    waveformView.onMarkerDelete = [this](float srcTime)
    {
        if (!currentItemValid()) return;
        auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
        auto* item = static_cast<MediaItem*>(currentItem_.item);
        const bool ok = ReaperActions::deleteOneStretchMarker(take, item,
            static_cast<double>(srcTime));
        lastStretchMarkerCount_ = -1;
        setStatus(ok ? "Stretch marker deleted" : "Could not delete the stretch marker",
                  ok ? Colors::success : Colors::warning);
    };

    // Progress
    progressBar = std::make_unique<juce::ProgressBar>(progressValue);
    progressBar->setColour(juce::ProgressBar::foregroundColourId, Colors::accent);
    addChildComponent(progressBar.get());

    progressLabel.setFont(juce::FontOptions(11.0f));
    progressLabel.setColour(juce::Label::textColourId, Colors::textDim);
    progressLabel.setJustificationType(juce::Justification::centred);
    addChildComponent(progressLabel);

    // Results
    bpmLabel.setText("BPM:", juce::dontSendNotification);
    bpmLabel.setFont(juce::FontOptions(13.0f));
    bpmLabel.setColour(juce::Label::textColourId, Colors::text);
    resultsPanel_.addChildComponent(bpmLabel);

    auto setupOctaveBtn = [this](juce::TextButton& btn, const juce::String& tooltip) {
        btn.setColour(juce::TextButton::buttonColourId, Colors::inputBg);
        btn.setColour(juce::TextButton::textColourOnId, Colors::textDim);
        btn.setTooltip(tooltip);
        btn.addListener(this);
        resultsPanel_.addChildComponent(btn);
    };
    setupOctaveBtn(bpmHalfBtn, "Half tempo (octave down)");
    setupOctaveBtn(bpmDoubleBtn, "Double tempo (octave up)");

    bpmEditor.setFont(juce::FontOptions(16.0f, juce::Font::bold));
    bpmEditor.setColour(juce::TextEditor::backgroundColourId, Colors::inputBg);
    bpmEditor.setColour(juce::TextEditor::textColourId, Colors::accent);
    bpmEditor.setJustification(juce::Justification::centred);
    bpmEditor.setInputFilter(new BpmInputFilter(), true);
    bpmEditor.onTextChange = [this]()
    {
        bpmEditor.applyColourToAllText(isUsableBpmText(bpmEditor.getText()) ? Colors::accent : Colors::error);
        const auto text = bpmEditor.getText();
        if (isUsableBpmText(text))
        {
            bpm_ = text.trim().isEmpty() ? detection_.tempo : text.getDoubleValue();
            updateBpmHint();
        }
    };
    bpmEditor.onFocusLost = [this]()
    {
        if (detected_ && bpmEditor.isEmpty()) setBpm(bpm_);
    };
    resultsPanel_.addChildComponent(bpmEditor);

    bpmOriginalLabel.setFont(juce::FontOptions(10.0f));
    bpmOriginalLabel.setColour(juce::Label::textColourId, Colors::textDim);
    resultsPanel_.addChildComponent(bpmOriginalLabel);

    setSessionTempoBtn.setColour(juce::TextButton::buttonColourId, Colors::buttonBg);
    setSessionTempoBtn.setColour(juce::TextButton::textColourOnId, Colors::accent);
    setSessionTempoBtn.setTooltip("Set the REAPER session tempo to this BPM");
    setSessionTempoBtn.addListener(this);
    resultsPanel_.addChildComponent(setSessionTempoBtn);

    // Time signature: shows the detected meter, allows manual override.
    // Compound meters (6/8, 9/8, 12/8) are commonly detected as 4/4 - the
    // override recomputes downbeats from the chosen meter.
    timeSigCombo.addItem("Auto", 1);
    for (int id = 2; id < 2 + static_cast<int>(std::size(kMeters)); ++id)
        timeSigCombo.addItem(meterText(kMeters[id - 2]), id);
    timeSigCombo.setSelectedId(1, juce::dontSendNotification);
    timeSigCombo.setColour(juce::ComboBox::backgroundColourId, Colors::inputBg);
    timeSigCombo.setColour(juce::ComboBox::textColourId, Colors::text);
    timeSigCombo.setTooltip("Time signature. Auto = neural detection; pick a meter to recompute bars manually (6/8, 9/8, 12/8 are often misdetected as 4/4)");
    timeSigCombo.onChange = [this]() { applyTimeSigSelection(timeSigCombo.getSelectedId()); };
    resultsPanel_.addChildComponent(timeSigCombo);

    beatCountLabel.setFont(juce::FontOptions(11.0f));
    beatCountLabel.setColour(juce::Label::textColourId, Colors::textDim);
    resultsPanel_.addChildComponent(beatCountLabel);

    confidenceLabel.setFont(juce::FontOptions(11.0f));
    confidenceLabel.setTooltip("How much of the result was really detected at an even spacing. "
                               "Lower means more filled-in or uneven beats: check them in the waveform first");
    resultsPanel_.addChildComponent(confidenceLabel);

    // Action mode - use custom LookAndFeel for radio circles
    actionLabel.setText("Action", juce::dontSendNotification);
    actionLabel.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    actionLabel.setColour(juce::Label::textColourId, Colors::text);
    actionsPanel_.addChildComponent(actionLabel);

    matchTempoRadio.setRadioGroupId(1);
    tempoMapRadio.setRadioGroupId(1);
    stretchRadio.setRadioGroupId(1);
    clickTrackRadio.setRadioGroupId(1);
    matchTempoRadio.setToggleState(true, juce::dontSendNotification);

    auto setupRadio = [this](juce::ToggleButton& btn, const juce::String& tooltip) {
        btn.setLookAndFeel(&radioLookAndFeel);
        btn.setColour(juce::ToggleButton::textColourId, Colors::text);
        btn.setColour(juce::ToggleButton::tickColourId, Colors::accent);
        btn.setTooltip(tooltip);
        btn.onClick = [this]() {
            if (matchTempoRadio.getToggleState()) setActionMode(kMatchTempo);
            else if (tempoMapRadio.getToggleState()) setActionMode(kTempoMap);
            else if (stretchRadio.getToggleState()) setActionMode(kStretchMarkers);
            else if (clickTrackRadio.getToggleState()) setActionMode(kClickTrack);
            // The options appear below the button that was clicked
            int bottom = 0;
            for (auto* child : actionsPanel_.getChildren())
                if (child->isVisible() && dynamic_cast<juce::ToggleButton*>(child) == nullptr)
                    bottom = std::max(bottom, child->getBottom());
            for (auto* radio : {&matchTempoRadio, &tempoMapRadio, &stretchRadio, &clickTrackRadio})
                if (radio->getToggleState())
                    reveal(actionsPanel_.getY() + radio->getY(),
                           actionsPanel_.getY() + std::max(radio->getBottom(), bottom));
        };
        actionsPanel_.addChildComponent(btn);
    };
    setupRadio(matchTempoRadio, "Adjust playrate to target BPM (pitch preserved via elastique)");
    setupRadio(tempoMapRadio, "Sync REAPER's grid to audio without modifying the item");
    setupRadio(stretchRadio, "Place stretch markers at detected beat positions");
    setupRadio(clickTrackRadio, "New track with one MIDI note per beat (downbeats: other note, louder)");

    clickTrackHint.setText("Creates a new track below - add an instrument to hear it",
                           juce::dontSendNotification);
    clickTrackHint.setFont(juce::FontOptions(11.0f));
    clickTrackHint.setColour(juce::Label::textColourId, Colors::textDim);
    actionsPanel_.addChildComponent(clickTrackHint);

    // Match Tempo options
    matchRefLabel.setText("Match to:", juce::dontSendNotification);
    matchRefLabel.setFont(juce::FontOptions(11.0f));
    matchRefLabel.setColour(juce::Label::textColourId, Colors::textDim);
    actionsPanel_.addChildComponent(matchRefLabel);

    matchRefCombo.setColour(juce::ComboBox::backgroundColourId, Colors::inputBg);
    matchRefCombo.setColour(juce::ComboBox::textColourId, Colors::text);
    matchRefCombo.setTooltip("Select reference track for tempo matching");
    matchRefCombo.onChange = [this]()
    {
        int id = matchRefCombo.getSelectedId();

        // Save selection immediately for this item
        if (!currentItem_.guid.empty())
        {
            if (id >= 2)
            {
                int idx = id - 2;
                if (idx >= 0 && idx < static_cast<int>(matchRefGuids_.size()))
                    matchRefSelection_[currentItem_.guid] = matchRefGuids_[idx];
            }
            else
                matchRefSelection_[currentItem_.guid] = "";
        }

        targetTyped_ = false;
        refreshTarget();
    };
    actionsPanel_.addChildComponent(matchRefCombo);

    targetBpmLabel.setText("Target BPM:", juce::dontSendNotification);
    targetBpmLabel.setFont(juce::FontOptions(11.0f));
    targetBpmLabel.setColour(juce::Label::textColourId, Colors::textDim);
    actionsPanel_.addChildComponent(targetBpmLabel);

    targetBpmEditor.setFont(juce::FontOptions(13.0f));
    targetBpmEditor.setColour(juce::TextEditor::backgroundColourId, Colors::inputBg);
    targetBpmEditor.setColour(juce::TextEditor::textColourId, Colors::text);
    targetBpmEditor.setInputFilter(new BpmInputFilter(), true);
    targetBpmEditor.onTextChange = [this]()
    {
        const auto text = targetBpmEditor.getText();
        const bool usable = isUsableBpmText(text);
        targetBpmEditor.applyColourToAllText(usable ? Colors::text : Colors::error);
        targetTyped_ = text.trim().isNotEmpty();
        if (targetTyped_ && usable) targetBpm_ = text.getDoubleValue();
    };
    actionsPanel_.addChildComponent(targetBpmEditor);

    alignCheckbox.setToggleState(true, juce::dontSendNotification);
    alignCheckbox.setLookAndFeel(&radioLookAndFeel);
    alignCheckbox.setColour(juce::ToggleButton::textColourId, Colors::text);
    alignCheckbox.setColour(juce::ToggleButton::tickColourId, Colors::accent);
    actionsPanel_.addChildComponent(alignCheckbox);

    // Tempo Map mode
    tempoMapModeCombo.addItem("Constant", 1);
    tempoMapModeCombo.addItem("Variable - bars", 2);
    tempoMapModeCombo.addItem("Variable - beats", 3);
    tempoMapModeCombo.setSelectedId(1);
    tempoMapModeCombo.setColour(juce::ComboBox::backgroundColourId, Colors::inputBg);
    tempoMapModeCombo.setColour(juce::ComboBox::textColourId, Colors::text);
    actionsPanel_.addChildComponent(tempoMapModeCombo);

    // Stretch Markers options
    markerModeCombo.addItem("Every beat", 1);
    markerModeCombo.addItem("Downbeats only", 2);
    markerModeCombo.setSelectedId(1);
    markerModeCombo.setColour(juce::ComboBox::backgroundColourId, Colors::inputBg);
    markerModeCombo.setColour(juce::ComboBox::textColourId, Colors::text);
    actionsPanel_.addChildComponent(markerModeCombo);

    quantizeLabel.setText("Quantize:", juce::dontSendNotification);
    quantizeLabel.setFont(juce::FontOptions(11.0f));
    quantizeLabel.setColour(juce::Label::textColourId, Colors::textDim);
    actionsPanel_.addChildComponent(quantizeLabel);

    quantizeCombo.addItem("Off", 1);
    quantizeCombo.addItem("Straight", 2);
    quantizeCombo.addItem("Bars", 3);
    quantizeCombo.addItem("Project grid", 4);
    quantizeCombo.setSelectedId(2);
    quantizeCombo.setColour(juce::ComboBox::backgroundColourId, Colors::inputBg);
    quantizeCombo.setColour(juce::ComboBox::textColourId, Colors::text);
    quantizeCombo.setTooltip("Off = no stretch | Straight = mathematical grid | Bars = follow downbeats | Project grid = align to REAPER grid (multi-track sync)");
    quantizeCombo.onChange = [this]()
    {
        // Visibility derives from the combo state, not from the slider's
        // pre-update visibility (which lags one change behind)
        bool showStrength = quantizeCombo.getSelectedId() > 1 && quantizeCombo.isVisible();
        strengthLabel.setVisible(showStrength);
        strengthSlider.setVisible(showStrength);
        resized();
    };
    actionsPanel_.addChildComponent(quantizeCombo);

    strengthLabel.setText("Strength:", juce::dontSendNotification);
    strengthLabel.setFont(juce::FontOptions(11.0f));
    strengthLabel.setColour(juce::Label::textColourId, Colors::textDim);
    actionsPanel_.addChildComponent(strengthLabel);

    strengthSlider.setRange(0, 100, 1);
    strengthSlider.setValue(100, juce::dontSendNotification);
    strengthSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 36, 18);
    strengthSlider.setColour(juce::Slider::trackColourId, juce::Colour(0xffc8a040));
    strengthSlider.setColour(juce::Slider::thumbColourId, juce::Colour(0xffc8a040));
    strengthSlider.setColour(juce::Slider::backgroundColourId, juce::Colour(0xff2a2a2a));
    strengthSlider.setColour(juce::Slider::textBoxTextColourId, Colors::text);
    strengthSlider.setColour(juce::Slider::textBoxBackgroundColourId, Colors::inputBg);
    strengthSlider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    strengthSlider.setTextValueSuffix("%");
    strengthSlider.setTooltip("Quantize strength: 100% = full grid snap, 50% = halfway, 0% = no change");
    actionsPanel_.addChildComponent(strengthSlider);

    stretchQualityCombo.addItem("Balanced", 1);
    stretchQualityCombo.addItem("Transient", 2);
    stretchQualityCombo.addItem("Tonal", 3);
    stretchQualityCombo.setSelectedId(1);
    stretchQualityCombo.setColour(juce::ComboBox::backgroundColourId, Colors::inputBg);
    stretchQualityCombo.setColour(juce::ComboBox::textColourId, Colors::text);
    actionsPanel_.addChildComponent(stretchQualityCombo);

    // Containers
    resultsPanel_.onPaint = [this](juce::Graphics& g) { paintBeatDot(g); };
    addChildComponent(resultsPanel_);
    scrollBody_.addAndMakeVisible(actionsPanel_);
    viewport_.setViewedComponent(&scrollBody_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollBarThickness(kScrollBarW);
    viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, Colors::textDim);
    addChildComponent(viewport_);

    // Apply
    applyButton.setColour(juce::TextButton::buttonColourId, Colors::accent);
    applyButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xff1e1e1e));
    applyButton.setTooltip("Apply selected action (Enter)");
    applyButton.addListener(this);
    addChildComponent(applyButton);

    // Status
    statusLabel.setFont(juce::FontOptions(11.0f));
    statusLabel.setColour(juce::Label::textColourId, Colors::textDim);
    statusLabel.setJustificationType(juce::Justification::topLeft);
    statusLabel.setMinimumHorizontalScale(0.85f);
    addAndMakeVisible(statusLabel);

    // Tooltips
    tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 600);
    tooltipCheckbox.setToggleState(true, juce::dontSendNotification);
    tooltipCheckbox.setLookAndFeel(&radioLookAndFeel);
    tooltipCheckbox.setColour(juce::ToggleButton::textColourId, Colors::textDim);
    tooltipCheckbox.setColour(juce::ToggleButton::tickColourId, Colors::textDim);
    tooltipCheckbox.onClick = [this]()
    {
        if (tooltipCheckbox.getToggleState())
            tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 600);
        else
            tooltipWindow_.reset();
    };
    addAndMakeVisible(tooltipCheckbox);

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
    keepFocusHere(resultsPanel_);

    // Return / Escape finish typing and give the shortcuts back
    for (auto* field : {&bpmEditor, &targetBpmEditor})
    {
        field->onReturnKey = [this]() { grabKeyboardFocus(); };
        field->onEscapeKey = [this]() { grabKeyboardFocus(); };
    }

    setSize(460, 660);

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
    matchTempoRadio.setLookAndFeel(nullptr);
    tempoMapRadio.setLookAndFeel(nullptr);
    stretchRadio.setLookAndFeel(nullptr);
    clickTrackRadio.setLookAndFeel(nullptr);
    alignCheckbox.setLookAndFeel(nullptr);
    tooltipCheckbox.setLookAndFeel(nullptr);
    tooltipWindow_.reset();

    stopTimer();
    if (detectionThread_)
        detectionThread_->stopThread(5000);
    modelThread_.reset();
}

// --- Paint ---

void MainComponent::paintBeatDot(juce::Graphics& g)
{
    // Beat indicator dot - left of "BPM:" label
    float dotX = static_cast<float>(kMarginX - 12);
    float dotY = static_cast<float>(bpmRowY_ + 8);

    if (beatFlashing_)
    {
        float sz = beatFlashDownbeat_ ? 9.0f : 7.0f;
        float offset = (9.0f - sz) * 0.5f;
        g.setColour(Colors::accent);
        g.fillEllipse(dotX + offset, dotY + offset, sz, sz);
    }
    else
    {
        g.setColour(Colors::accent.withAlpha(0.15f));
        g.fillEllipse(dotX + 1.0f, dotY + 1.0f, 7.0f, 7.0f);
    }
}

void MainComponent::paint(juce::Graphics& g)
{
    g.fillAll(Colors::bg);

    auto area = getLocalBounds().reduced(kMarginX, 0);
    g.setColour(juce::Colour(0xff333333));

    if (detected_)
    {
        g.drawHorizontalLine(62, static_cast<float>(area.getX()), static_cast<float>(area.getRight()));
        if (footerLineY_ > 0)
            g.drawHorizontalLine(footerLineY_, 0.0f, static_cast<float>(getWidth()));
    }
    else
    {
        // Splash:  [icon] ReaBeat
        //          ─────────────────────────
        //          Neural beat detection for REAPER
        int splashTop = 120;
        int splashH = getHeight() - splashTop - 30;
        if (splashH < 100) return;

        // Title
        juce::String title("ReaBeat");
        juce::String tagline("Neural beat detection for REAPER");
        float titleFontSize = 44.0f;
        auto titleFont = juce::Font(juce::FontOptions(titleFontSize, juce::Font::bold));
        juce::GlyphArrangement titleGa;
        titleGa.addLineOfText(titleFont, title, 0, 0);
        float titleW = titleGa.getBoundingBox(0, -1, false).getWidth();

        // Icon inline with title: visual height = title cap height
        // SVG content is ~62% of bounding box, so draw bigger to compensate
        int iconVis = static_cast<int>(titleFontSize);
        int iconDraw = static_cast<int>(static_cast<float>(iconVis) / 0.62f);
        int iconPad = (iconDraw - iconVis) / 2;
        int iconGap = 8;

        // Block width = visible icon + gap + title
        float blockW = static_cast<float>(iconVis + iconGap) + titleW;
        float blockX = (static_cast<float>(getWidth()) - blockW) * 0.5f;

        // Compute tagline font size (needed for centering)
        float tagFontSize = 11.0f;
        for (int iter = 0; iter < 5; ++iter)
        {
            auto tagFont = juce::Font(juce::FontOptions(tagFontSize));
            juce::GlyphArrangement tagGa;
            tagGa.addLineOfText(tagFont, tagline, 0, 0);
            float measuredW = tagGa.getBoundingBox(0, -1, false).getWidth();
            tagFontSize *= (blockW / measuredW);
            tagFontSize = std::min(tagFontSize, 16.0f);
        }
        tagFontSize *= 0.95f;

        // Center splash block vertically: title(44) + gap(8) + line(1) + gap(6) + tagline
        int splashBlockH = static_cast<int>(titleFontSize) + 14 + static_cast<int>(tagFontSize) + 6;
        int cy = splashTop + (splashH - splashBlockH) * 2 / 5;  // slightly above center

        // Icon (drawn bigger, offset to compensate SVG padding)
        if (icon_.isValid())
        {
            g.setOpacity(0.85f);
            g.drawImage(icon_,
                static_cast<int>(blockX) - iconPad, cy - iconPad,
                iconDraw, iconDraw,
                0, 0, icon_.getWidth(), icon_.getHeight());
            g.setOpacity(1.0f);
        }

        // "ReaBeat" next to icon
        float tx = blockX + static_cast<float>(iconVis + iconGap);
        g.setColour(Colors::accent.withAlpha(0.8f));
        g.setFont(titleFont);
        g.drawText(title, static_cast<int>(tx), cy,
                   static_cast<int>(titleW + 4), static_cast<int>(titleFontSize),
                   juce::Justification::centredLeft);

        // Separator line - full block width
        float lineY = static_cast<float>(cy) + titleFontSize + 8;
        g.setColour(Colors::textDim.withAlpha(0.25f));
        g.drawHorizontalLine(static_cast<int>(lineY), blockX, blockX + blockW);

        g.setColour(Colors::textDim.withAlpha(0.5f));
        g.setFont(juce::FontOptions(tagFontSize));
        g.drawText(tagline, static_cast<int>(blockX - 10), static_cast<int>(lineY + 6),
                   static_cast<int>(blockW + 20), static_cast<int>(tagFontSize + 6),
                   juce::Justification::centred);
    }
}

// --- Layout ---

MainComponent::Rows MainComponent::headerRows()
{
    return {
        {36, {{&titleLabel, 0, 0, 80, 22}, {&versionLabel, 80, 6, 60, 16}, {&supportButton, -70, 0, 70, 22}}},
        {36, {{&sourceLabel, 0, 0, -118, 20}, {&detectButton, -110, -2, 110, 24}}},
    };
}

MainComponent::Rows MainComponent::resultRows(bool withBpmHint)
{
    // In a narrow window (docked at the side) the two numbers get their own row
    const bool narrow = getWidth() - 2 * kMarginX < kMinResultsW;
    Rows rows{
        {32, {{&bpmLabel, 0, 0, 36, 24}, {&bpmHalfBtn, 36, 2, 24, 20}, {&bpmEditor, 62, 0, 70, 24},
              {&bpmDoubleBtn, 134, 2, 24, 20}, {&setSessionTempoBtn, 162, 1, 78, 22},
              {&metronomeBtn, 244, 1, 32, 22}, {&timeSigCombo, 280, 1, 58, 22}}},
    };
    const int dy = narrow ? 0 : 2;
    std::vector<Cell> numbers{{&beatCountLabel, narrow ? 0 : 342, dy, 80, 20}, {&confidenceLabel, -44, dy, 44, 20}};
    if (narrow) rows.push_back({22, numbers});
    else rows[0].cells.insert(rows[0].cells.end(), numbers.begin(), numbers.end());
    if (withBpmHint) rows.insert(rows.begin() + 1, {14, {{&bpmOriginalLabel, 62, -6, 120, 14}}});
    return rows;
}

MainComponent::Rows MainComponent::actionRows(ActionMode mode, bool withStrength)
{
    constexpr int indent = 24;  // options of the selected action
    Rows rows;
    auto add = [&rows](int height, std::vector<Cell> cells) { rows.push_back({height, std::move(cells)}); };

    add(26, {{&actionLabel, 0, 0, 100, 20}});

    add(28, {{&matchTempoRadio, 0, 0, 250, 22}});
    if (mode == kMatchTempo)
    {
        add(30, {{&matchRefLabel, indent, 2, 60, 18}, {&matchRefCombo, 86, 0, 0, 22}});
        add(30, {{&targetBpmLabel, indent, 2, 76, 18}, {&targetBpmEditor, 100, 0, 80, 22}});
        add(28, {{&alignCheckbox, indent, 0, 280, 22}});
    }

    add(28, {{&tempoMapRadio, 0, 0, 250, 22}});
    if (mode == kTempoMap)
        add(30, {{&tempoMapModeCombo, indent, 0, 200, 22}});

    add(28, {{&stretchRadio, 0, 0, 250, 22}});
    if (mode == kStretchMarkers)
    {
        add(30, {{&markerModeCombo, indent, 0, 160, 22}});
        add(28, {{&quantizeLabel, indent, 2, 62, 18}, {&quantizeCombo, 88, 0, 150, 22}});
        if (withStrength)
            add(28, {{&strengthLabel, indent, 2, 62, 18}, {&strengthSlider, 86, 0, 0, 22}});
        add(30, {{&stretchQualityCombo, indent, 0, 160, 22}});
    }

    add(28, {{&clickTrackRadio, 0, 0, 250, 22}});
    if (mode == kClickTrack)
        add(24, {{&clickTrackHint, indent, 0, 0, 18}});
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

void MainComponent::layoutStatus(int y, int rightInset)
{
    const auto area = getLocalBounds().reduced(kMarginX, 0).withTrimmedRight(rightInset);
    statusLabel.setBounds(area.getX(), y, area.getWidth() - 76, kStatusH);
    tooltipCheckbox.setBounds(area.getRight() - 72, y - 2, 72, 16);
}

void MainComponent::resized()
{
    const auto area = getLocalBounds().reduced(kMarginX, kMarginY);
    const int bottom = area.getBottom();

    const auto header = headerRows();
    place(header, area);
    const int top = area.getY() + heightOf(header);

    progressBar->setBounds(area.getX(), top, area.getWidth(), 16);
    progressLabel.setBounds(area.getX(), top + 18, area.getWidth(), 16);

    footerLineY_ = 0;
    if (!detected_)
    {
        // Status bar + tooltip toggle must be laid out even before the first
        // detection - model-load and download errors land in statusLabel and
        // would otherwise render into a zero-size (invisible) label.
        layoutStatus(std::max(top + 40, bottom - kStatusH), 0);
        return;
    }

    const auto rows = actionRows(actionMode_, strengthSlider.isVisible());
    const int actionsH = heightOf(rows);
    int maxActionsH = 0;
    for (auto mode : {kMatchTempo, kTempoMap, kStretchMarkers, kClickTrack})
        maxActionsH = std::max(maxActionsH, heightOf(actionRows(mode, true)));

    // The waveform takes what the action with the most options leaves, so its
    // height does not change with the action. In a low window it shrinks first,
    // then the actions scroll; Apply and the status always stay in view.
    const int maxBpmH = kWaveGap + heightOf(resultRows(true));
    int footerH = kApplyGap + kApplyH + kApplyStatusGap + kStatusH;
    int waveH = std::max(kMinWaveH, bottom - top - maxBpmH - maxActionsH - footerH);

    // Very low (a docker): Apply moves next to the status, which saves a row.
    // If that is not enough either, waveform and BPM row scroll too. Neither
    // depends on the selected action, so nothing jumps when it changes.
    auto roomForActions = [&] { return bottom - top - footerH - waveH - maxBpmH; };
    const bool compact = roomForActions() < kMinActionsH && area.getWidth() >= kMinCompactW;
    if (compact) footerH = kApplyGap + kApplyH;
    const bool resultsScroll = roomForActions() < kMinActionsH;
    if (resultsScroll) waveH = std::clamp(bottom - footerH - top, kMinWaveH / 2, waveH);  // all of it in view

    const auto bpmRows = resultRows(bpmOriginalLabel.isVisible());
    const int resultsH = waveH + kWaveGap + heightOf(bpmRows);
    const int contentH = actionsH + (resultsScroll ? resultsH : 0);
    const int viewY = top + (resultsScroll ? 0 : resultsH);
    const int viewH = std::clamp(bottom - footerH - viewY, 0, contentH);
    const bool scrolls = viewH < contentH;

    juce::Component& resultsParent = resultsScroll ? static_cast<juce::Component&>(scrollBody_) : *this;
    if (resultsPanel_.getParentComponent() != &resultsParent)
    {
        const bool focused = waveformView.hasKeyboardFocus(true);
        resultsParent.addChildComponent(resultsPanel_);
        if (focused && waveformView.isShowing()) waveformView.grabKeyboardFocus();
    }

    // Controls keep their x: the scroll bar fits into the right margin
    const int width = getWidth();
    const auto rowArea = juce::Rectangle<int>(area.getX(), 0, area.getWidth(), 0);
    resultsPanel_.setBounds(0, resultsScroll ? 0 : top, width, resultsH);
    waveformView.setBounds(rowArea.withHeight(waveH));
    bpmRowY_ = waveH + kWaveGap;
    place(bpmRows, rowArea.withY(bpmRowY_));

    actionsPanel_.setBounds(0, contentH - actionsH, width, actionsH);
    place(rows, rowArea);
    scrollBody_.setSize(width - (scrolls ? kScrollBarW : 0), contentH);
    viewport_.setBounds(0, viewY, width, viewH);
    // The wheel scrolls then; it must not change the strength on the way
    strengthSlider.setScrollWheelEnabled(!scrolls);

    const int applyY = viewY + viewH + kApplyGap;
    if (scrolls) footerLineY_ = viewY + viewH;
    if (compact)
    {
        applyButton.setBounds(area.getRight() - kCompactApplyW, bottom - kApplyH, kCompactApplyW, kApplyH);
        layoutStatus(bottom - kStatusH, kCompactApplyW + 8);
    }
    else
    {
        applyButton.setBounds(area.getX(), applyY, area.getWidth(), kApplyH);
        layoutStatus(std::max(applyY + kApplyH + kApplyStatusGap, bottom - kStatusH), 0);
    }
}

void MainComponent::reveal(int spanTop, int spanBottom)
{
    int y = viewport_.getViewPositionY();
    const int h = viewport_.getViewHeight();
    y = std::max(y, spanBottom + 6 - h);
    y = std::min(y, spanTop);  // the top wins when the span is too high
    viewport_.setViewPosition(0, y);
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
        stopTimer();
}

void MainComponent::timerCallback()
{
    updateSelectedItem();
    refreshDetectButton();
    if (detected_) refreshTarget();  // the tempo map or the item may have changed

    // Keep waveform item position in sync (user may move item on timeline)
    if (detected_ && currentItem_.item && currentItem_.take)
    {
        auto* mi = static_cast<MediaItem*>(currentItem_.item);
        auto* mt = static_cast<MediaItem_Take*>(currentItem_.take);
        double takeOffset = GetMediaItemTakeInfo_Value(mt, "D_STARTOFFS");
        waveformView.setItemInfo(
            GetMediaItemInfo_Value(mi, "D_POSITION"),
            takeOffset,
            GetMediaItemTakeInfo_Value(mt, "D_PLAYRATE"));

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
                if (beatTime >= 0 && beatTime <= detection_.duration)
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

    // Update metronome button appearance to reflect REAPER state
    if (GetToggleCommandState)
    {
        bool metOn = GetToggleCommandState(40364) == 1;
        auto targetColour = metOn ? Colors::accent : Colors::buttonBg;
        auto targetText = metOn ? juce::Colour(0xff1e1e1e) : Colors::textDim;

        if (metronomeBtn.findColour(juce::TextButton::buttonColourId) != targetColour)
        {
            metronomeBtn.setColour(juce::TextButton::buttonColourId, targetColour);
            metronomeBtn.setColour(juce::TextButton::textColourOnId, targetText);
        }
    }
}

void MainComponent::updateSelectedItem()
{
    if (!CountSelectedMediaItems || !GetSelectedMediaItem)
        return;

    // Nothing selected, an empty item, or the analysed item/take was deleted:
    // keep the edits in the cache and reset the UI
    auto clearCurrentItem = [this]()
    {
        if (currentItem_.item == nullptr)
            return;
        saveCurrentItemState();
        currentItem_ = {};
        detected_ = false;
        sourceLabel.setText("Select an audio item in REAPER", juce::dontSendNotification);
        // While detecting, the button is the Cancel button - keep it alive
        detectButton.setEnabled(detecting_);
        waveformView.clear();
        waveformView.setVisible(false);
        showResults(false);
        repaint();
    };

    if (currentItem_.item && !currentItemValid())
        clearCurrentItem();

    auto* item = CountSelectedMediaItems(nullptr) > 0 ? GetSelectedMediaItem(nullptr, 0) : nullptr;
    auto* take = item ? GetActiveTake(item) : nullptr;
    if (!take)
    {
        clearCurrentItem();
        return;
    }

    // Another take of the same item is different audio, so switching takes
    // ("T" in REAPER) counts as switching items
    if (item == currentItem_.item && take == currentItem_.take)
        return;

    const std::string guid = ReaperActions::itemKey(item, take);
    saveCurrentItemState();

    currentItem_ = {};
    currentItem_.item = item;
    currentItem_.take = take;
    currentItem_.guid = guid;
    lastStretchMarkerCount_ = -1; // force re-read of REAPER stretch markers
    currentItem_.duration = static_cast<float>(GetMediaItemInfo_Value(item, "D_LENGTH"));

    auto* source = GetMediaItemTake_Source(take);
    if (source)
    {
        char pathBuf[1024] = {};
        GetMediaSourceFileName(source, pathBuf, sizeof(pathBuf));
        currentItem_.audioPath = pathBuf;

        std::string path(pathBuf);
        auto lastSlash = path.find_last_of("/\\");
        currentItem_.name = (lastSlash != std::string::npos) ? path.substr(lastSlash + 1) : path;
    }

    // Require an actual audio source - MIDI items and in-project sources have empty audioPath.
    bool hasAudio = !currentItem_.audioPath.empty();

    juce::String displayName = hasAudio ? shortened(fromUtf8(currentItem_.name), 40)
                                        : juce::String("[No audio source]");

    int mins = static_cast<int>(currentItem_.duration) / 60;
    int secs = static_cast<int>(currentItem_.duration) % 60;
    char length[24];
    snprintf(length, sizeof(length), "  (%d:%02d)", mins, secs);
    sourceLabel.setText(displayName + juce::String(length), juce::dontSendNotification);
    sourceLabel.setColour(juce::Label::textColourId, hasAudio ? Colors::text : Colors::textDim);
    // While detecting, the button acts as Cancel - don't retitle/disable it
    // just because the selection changed under a running detection
    if (!detecting_)
    {
        detectButton.setEnabled(modelLoaded_ && hasAudio);
        if (!hasAudio)
            detectButton.setTooltip("Selected item has no audio source (MIDI or empty)");
        else if (!modelLoaded_)
            detectButton.setTooltip("Model not loaded - check status bar");
        else
            detectButton.setTooltip("Run neural beat detection on the selected audio item");
    }

    if (!showCachedResult())
    {
        detected_ = false;
        waveformView.clear();
        waveformView.setVisible(false);
        showResults(false);
    }

    targetTyped_ = false;
    rebuildMatchRefCombo();
    resized();
    repaint();
}

bool MainComponent::showCachedResult()
{
    const auto it = cache_.find(currentItem_.guid);
    if (it == cache_.end()) return false;

    detection_ = it->second;
    detected_ = true;

    auto& info = cacheInfo_[currentItem_.guid];
    autoDownbeats_ = info.autoDownbeats;
    autoTimeSigNum_ = info.autoTimeSigNum;
    autoTimeSigDenom_ = info.autoTimeSigDenom;
    setMeterFields(info.meterId);
    setBpm(info.tempo > 0 ? info.tempo : detection_.tempo);

    auto* item = static_cast<MediaItem*>(currentItem_.item);
    auto* take = static_cast<MediaItem_Take*>(currentItem_.take);
    waveformView.setData(detection_.peaks, detection_.beats, detection_.downbeats,
                         detection_.duration, meterId_);
    waveformView.setItemInfo(GetMediaItemInfo_Value(item, "D_POSITION"),
                             GetMediaItemTakeInfo_Value(take, "D_STARTOFFS"),
                             GetMediaItemTakeInfo_Value(take, "D_PLAYRATE"));
    lastStretchMarkerCount_ = -1;
    if (info.markerMode && GetTakeNumStretchMarkers(take) > 0)
        waveformView.setMarkerEditMode(true);
    waveformView.setVisible(true);
    updateUI();
    if (detection_.warning.empty()) setStatus("(cached)", Colors::textDim);
    else setStatus("(cached) " + fromUtf8(detection_.warning), Colors::warning);
    return true;
}

bool MainComponent::currentItemValid() const
{
    return ReaperActions::isValid(static_cast<MediaItem*>(currentItem_.item),
                                  static_cast<MediaItem_Take*>(currentItem_.take));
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

    const bool visible = std::abs(bpm_ - detection_.tempo) > 0.05;
    if (visible)
        bpmOriginalLabel.setText("(was " + bpmText(detection_.tempo) + ")", juce::dontSendNotification);
    // The layout reserves an extra row for the label
    const bool changed = visible != bpmOriginalLabel.isVisible();
    bpmOriginalLabel.setVisible(visible);
    if (changed) resized();
}

void MainComponent::updateGrid()
{
    waveformView.setGridBpm(static_cast<float>(bpm_),
                            detection_.beats.empty() ? 0.0f : detection_.beats.front());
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
    const int refIdx = id - 2;
    if (refIdx >= 0 && refIdx < static_cast<int>(matchRefGuids_.size()))
    {
        const auto it = cacheInfo_.find(matchRefGuids_[static_cast<size_t>(refIdx)]);
        if (it != cacheInfo_.end()) target = it->second.tempo;
        targetTyped_ = false;
    }
    // Sync takes the tempo from the reference item, a typed one has no effect
    targetBpmEditor.setEnabled(refIdx < 0);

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
    const int refIdx = matchRefCombo.getSelectedId() - 2;
    matchRefSelection_[currentItem_.guid] =
        (refIdx >= 0 && refIdx < static_cast<int>(matchRefGuids_.size())) ? matchRefGuids_[refIdx] : "";

    if (!detected_)
        return;
    cache_[currentItem_.guid] = detection_;
    // Preserve the user's BPM correction (/2, x2, typed) - restoring the raw
    // detection_.tempo would silently revert it on every click away and back
    cacheInfo_[currentItem_.guid] = {currentItem_.name, bpm_, detection_.confidence, meterId_,
                                     autoDownbeats_, autoTimeSigNum_, autoTimeSigDenom_,
                                     waveformView.isMarkerEditMode()};
}

// --- Detection ---

void MainComponent::startDetection()
{
    if (!modelLoaded_ || currentItem_.audioPath.empty() || detecting_ || !currentItemValid())
        return;

    if (auto problem = ActionRunner::unsupportedSource(static_cast<MediaItem_Take*>(currentItem_.take));
        !problem.empty())
    {
        setStatus(problem, Colors::warning);
        return;
    }

    saveCurrentItemState();  // comes back if the detection is cancelled or fails
    detecting_ = true;
    detected_ = false;
    progressValue = 0.0;
    cancelRequested_ = false;
    refreshDetectButton();
    waveformView.setVisible(false);
    showResults(false);

    progressBar->setVisible(true);
    progressLabel.setVisible(true);
    progressLabel.setText("Starting...", juce::dontSendNotification);

    detectionThread_ = std::make_unique<DetectionThread>(
        *this, currentItem_.audioPath, currentItem_.guid, currentItem_.name);
    detectionThread_->startThread();
}

void MainComponent::onDetectionComplete(const DetectionResult& result,
                                        const std::string& forGuid,
                                        const std::string& forName)
{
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
    refreshDetectButton();

    // No new result: the item keeps the one it had, with all manual edits
    if (!result.error.empty() && forGuid == currentItem_.guid && !detected_ && currentItemValid())
    {
        showCachedResult();
        refreshTarget();
    }

    if (result.error == BeatDetector::kCancelledError)
    {
        setStatus("Detection cancelled", Colors::textDim);
        return;
    }

    if (!result.error.empty())
    {
        setStatus(fromUtf8(result.error), Colors::error);  // may contain a file path
        return;
    }

    // The user may have selected a DIFFERENT item (or none) while detection
    // ran - displaying or caching the result under the current item would
    // attach item A's beats to item B. Cache under the original GUID only.
    if (forGuid != currentItem_.guid)
    {
        if (!forGuid.empty())
        {
            cache_[forGuid] = result;
            cacheInfo_[forGuid] = {forName, result.tempo, result.confidence, 1,
                                   result.downbeats, result.timeSigNum, result.timeSigDenom};
            rebuildMatchRefCombo();
        }
        setStatus("Detection of '" + shortened(fromUtf8(forName), 40)
                      + "' finished (cached) - re-select it to view",
                  Colors::warning);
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

    // Waveform with beat overlay + grid BPM for overlay
    waveformView.setData(result.peaks, result.beats, result.downbeats, result.duration);
    waveformView.setVisible(true);

    targetTyped_ = false;

    // Check filename for BPM hint
    if (!currentItem_.name.empty())
    {
        auto hints = FilenameParser::parse(currentItem_.name);
        if (hints.bpm > 0 && result.tempo > 0)
        {
            float diff = std::abs(hints.bpm - result.tempo) / result.tempo;
            if (diff > 0.05f)  // >5% difference = worth showing
            {
                char hint[64];
                snprintf(hint, sizeof(hint), "(filename: %.0f BPM)", hints.bpm);
                bpmOriginalLabel.setText(hint, juce::dontSendNotification);
                bpmOriginalLabel.setVisible(true);
            }
        }
    }

    // Save to cache info for "Match to:" dropdown
    saveCurrentItemState();
    rebuildMatchRefCombo();

    updateUI();

    char status[128];
    snprintf(status, sizeof(status), "%zu beats, %.1f BPM (beat-this, %.1fs)",
             result.beats.size(), result.tempo, result.detectionTime);
    if (result.warning.empty())
        setStatus(status, Colors::success);
    else
        setStatus(juce::String(status) + " - " + fromUtf8(result.warning), Colors::warning);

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
                    it = cache_.erase(it);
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
            const int refIdx = matchRefCombo.getSelectedId() - 2;
            if (refIdx < 0)
            {
                options.action = ActionRunner::Action::kMatchTempo;
                options.alignDownbeat = alignCheckbox.getToggleState();
                options.targetBpm = targetTyped_ ? targetBpm_ : 0;  // 0 = project tempo
                break;
            }
            options.action = ActionRunner::Action::kSync;
            const std::string refKey = refIdx < static_cast<int>(matchRefGuids_.size())
                ? matchRefGuids_[refIdx] : "";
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

    const auto result = runAction(options, referencePtr);

    // Apply replaced ALL stretch markers: re-enter marker mode with the new ones
    if (result && (options.action == ActionRunner::Action::kStretchMarkers
                   || options.action == ActionRunner::Action::kSync))
    {
        waveformView.setMarkerEditMode(false);
        lastStretchMarkerCount_ = -1; // force re-read
        waveformView.setMarkerEditMode(true);
    }
}

bool MainComponent::runAction(const ActionRunner::Options& options,
                              const ActionRunner::Reference* reference)
{
    const auto result = ActionRunner::run(static_cast<MediaItem*>(currentItem_.item),
                                          static_cast<MediaItem_Take*>(currentItem_.take),
                                          toBeatData(detection_, detection_.tempo), options, reference);
    setStatus(result.message, result.level == ActionRunner::Level::kSuccess ? Colors::success
                            : result.level == ActionRunner::Level::kWarning ? Colors::warning
                                                                            : Colors::error);
    lastRun_ = options;
    if (result.count > 0)
    {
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
    setStatus(redo ? "Redone: " + fromUtf8(to) : "Undone: " + fromUtf8(to), Colors::textDim);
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
            setStatus("Cancelling...", Colors::warning);
            return;
        }
        if (modelState_ == kModelFailed)
            startModelThread();
        else
            startDetection();
    }
    else if (button == &applyButton)
        requestApply();
    else if (button == &bpmHalfBtn || button == &bpmDoubleBtn)
    {
        const double bpm = button == &bpmHalfBtn ? bpm_ / 2 : bpm_ * 2;
        if (bpm >= kMinBpm && bpm <= kMaxBpm) setBpm(bpm);
        else setStatus(kBpmRangeText, Colors::warning);  // and keep the value
    }
    else if (button == &setSessionTempoBtn)
    {
        if (!checkBpmField(bpmEditor)) return;
        ActionRunner::Options options;
        options.action = ActionRunner::Action::kSetSession;
        options.userBpm = bpm_;
        if (runAction(options))
        {
            targetTyped_ = false;
            refreshTarget();
        }
    }
    else if (button == &metronomeBtn)
    {
        if (Main_OnCommand)
            Main_OnCommand(40364, 0);  // Toggle metronome
    }
    else if (button == &supportButton)
    {
        juce::PopupMenu menu;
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
    // Click on "ReaBeat" title -> dock/undock + UI scale menu
    if (e.originalComponent == &titleLabel)
    {
        juce::PopupMenu menu;
        bool docked = onIsDocked ? onIsDocked() : false;
        menu.addItem(1, docked ? "Undock window" : "Dock window");

        juce::PopupMenu scaleMenu;
        scaleMenu.addItem(10, "100%", true, uiScale_ < 1.125f);
        scaleMenu.addItem(11, "125%", true, uiScale_ >= 1.125f && uiScale_ < 1.375f);
        scaleMenu.addItem(12, "150%", true, uiScale_ >= 1.375f && uiScale_ < 1.75f);
        scaleMenu.addItem(13, "200%", true, uiScale_ >= 1.75f);
        menu.addSubMenu("UI scale", scaleMenu);

        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&titleLabel),
            [safe = juce::Component::SafePointer<MainComponent>(this)](int choice)
        {
            auto* self = safe.getComponent();
            if (!self) return;
            if (choice == 1 && self->onToggleDock)
                self->onToggleDock();
            else if (choice == 10) self->setUiScale(1.0f);
            else if (choice == 11) self->setUiScale(1.25f);
            else if (choice == 12) self->setUiScale(1.5f);
            else if (choice == 13) self->setUiScale(2.0f);
        });
    }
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

    matchRefLabel.setVisible(false);
    matchRefCombo.setVisible(false);
    targetBpmLabel.setVisible(false);
    targetBpmEditor.setVisible(false);
    alignCheckbox.setVisible(false);
    tempoMapModeCombo.setVisible(false);
    markerModeCombo.setVisible(false);
    quantizeLabel.setVisible(false);
    quantizeCombo.setVisible(false);
    strengthLabel.setVisible(false);
    strengthSlider.setVisible(false);
    stretchQualityCombo.setVisible(false);
    clickTrackHint.setVisible(false);

    switch (mode)
    {
        case kMatchTempo:
            matchRefLabel.setVisible(true);
            matchRefCombo.setVisible(true);
            targetBpmLabel.setVisible(true);
            targetBpmEditor.setVisible(true);
            alignCheckbox.setVisible(true);
            break;
        case kTempoMap:
            tempoMapModeCombo.setVisible(true);
            break;
        case kStretchMarkers:
        {
            markerModeCombo.setVisible(true);
            quantizeLabel.setVisible(true);
            quantizeCombo.setVisible(true);
            bool showStrength = quantizeCombo.getSelectedId() > 1;
            strengthLabel.setVisible(showStrength);
            strengthSlider.setVisible(showStrength);
            stretchQualityCombo.setVisible(true);
            break;
        }
        case kClickTrack:
            clickTrackHint.setVisible(true);
            break;
    }

    resized();
}

void MainComponent::showResults(bool show)
{
    bpmLabel.setVisible(show);
    bpmHalfBtn.setVisible(show);
    bpmEditor.setVisible(show);
    bpmDoubleBtn.setVisible(show);
    setSessionTempoBtn.setVisible(show);
    metronomeBtn.setVisible(show);
    timeSigCombo.setVisible(show);
    beatCountLabel.setVisible(show);
    confidenceLabel.setVisible(show);
    actionLabel.setVisible(show);
    matchTempoRadio.setVisible(show);
    tempoMapRadio.setVisible(show);
    stretchRadio.setVisible(show);
    clickTrackRadio.setVisible(show);
    applyButton.setVisible(show);
    resultsPanel_.setVisible(show);
    viewport_.setVisible(show);

    if (!show)
    {
        bpmOriginalLabel.setVisible(false);
        matchRefLabel.setVisible(false);
        matchRefCombo.setVisible(false);
        targetBpmLabel.setVisible(false);
        targetBpmEditor.setVisible(false);
        alignCheckbox.setVisible(false);
        tempoMapModeCombo.setVisible(false);
        markerModeCombo.setVisible(false);
        quantizeLabel.setVisible(false);
        quantizeCombo.setVisible(false);
        strengthLabel.setVisible(false);
        strengthSlider.setVisible(false);
        stretchQualityCombo.setVisible(false);
        clickTrackHint.setVisible(false);
    }
    else
    {
        setActionMode(actionMode_);
    }
}

void MainComponent::updateUI()
{
    if (!detected_) return;

    const TimeSignature autoMeter{autoTimeSigNum_, autoTimeSigDenom_};
    timeSigCombo.changeItemText(1, "Auto (" + meterText(autoMeter) + ")");
    // In Auto show just the meter. The trailing space keeps the combo from
    // selecting the manual entry of the same name.
    if (meterId_ == 1)
        timeSigCombo.setText(meterText(autoMeter) + " ", juce::dontSendNotification);
    else
        timeSigCombo.setSelectedId(meterId_, juce::dontSendNotification);

    int bars = detection_.downbeats.empty() ? 0 : static_cast<int>(detection_.downbeats.size());
    char bc[64];
    snprintf(bc, sizeof(bc), "%zu beats | %d bars", detection_.beats.size(), bars);
    beatCountLabel.setText(bc, juce::dontSendNotification);

    // Color-coded confidence
    int confPct = static_cast<int>(detection_.confidence * 100);
    char conf[16];
    snprintf(conf, sizeof(conf), "%d%%", confPct);
    confidenceLabel.setText(conf, juce::dontSendNotification);

    juce::Colour confColor = confPct >= 80 ? Colors::confHigh
                           : confPct >= 50 ? Colors::confMed
                           : Colors::confLow;
    confidenceLabel.setColour(juce::Label::textColourId, confColor);

    showResults(true);
    resized();
    repaint();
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
    detection_.timeSigNum = m.num;
    detection_.timeSigDenom = m.denom;
}

void MainComponent::applyTimeSigSelection(int meterId)
{
    if (!detected_ || meterId < 1) return;
    if (meterId != meterId_)
    {
        const TimeSignature autoMeter{autoTimeSigNum_, autoTimeSigDenom_};
        setMeterFields(meterId);

        // Beats may have been moved or deleted since the bars were noted
        std::vector<float> bars;
        for (float d : autoDownbeats_)
            for (auto it = std::lower_bound(detection_.beats.begin(), detection_.beats.end(), d - 0.025f);
                 it != detection_.beats.end() && *it <= d + 0.025f; ++it)
                if (bars.empty() || *it > bars.back()) { bars.push_back(*it); break; }

        detection_.downbeats = MeterOverride::downbeats(detection_.beats, bars, autoMeter,
            {detection_.timeSigNum, detection_.timeSigDenom});
        applyUndoPoint_.clear();
        applyRedoPoint_.clear();
        waveformView.setMeter(detection_.downbeats, meterId_);
        saveCurrentItemState();
    }
    updateUI();
}

void MainComponent::rebuildMatchRefCombo()
{
    matchRefCombo.clear(juce::dontSendNotification);
    matchRefGuids_.clear();

    // First option: project tempo
    matchRefCombo.addItem("Project", 1);  // refreshTarget() adds the tempo

    // Cached reference items (skip current item)
    int id = 2;
    for (auto& [guid, info] : cacheInfo_)
    {
        if (guid == currentItem_.guid) continue;

        // Shorten name for display
        char tempo[48];
        snprintf(tempo, sizeof(tempo), " %.1f BPM %d%%", info.tempo,
                 static_cast<int>(info.confidence * 100));
        matchRefCombo.addItem(shortened(fromUtf8(info.name), 28) + juce::String(tempo), id);
        matchRefGuids_.push_back(guid);
        ++id;
    }

    // Restore saved selection for this item
    auto selIt = matchRefSelection_.find(currentItem_.guid);
    if (selIt != matchRefSelection_.end() && !selIt->second.empty())
    {
        // Find the saved reference GUID in the rebuilt list
        for (int i = 0; i < static_cast<int>(matchRefGuids_.size()); ++i)
        {
            if (matchRefGuids_[i] == selIt->second)
            {
                matchRefCombo.setSelectedId(i + 2, juce::dontSendNotification);
                refreshTarget();
                return;
            }
        }
    }
    matchRefCombo.setSelectedId(1, juce::dontSendNotification);
    refreshTarget();
}

// --- Model ---

void MainComponent::startModelThread()
{
    if (modelThread_) return;
    modelState_ = kModelLoading;
    modelError_.clear();
    setStatus("Loading model...", Colors::textDim);
    refreshDetectButton();
    modelThread_ = std::make_unique<ModelThread>(*this);
    modelThread_->startThread();
}

void MainComponent::onModelDownloading(float progress)
{
    if (modelState_ != kModelLoading && modelState_ != kModelDownloading) return;
    modelState_ = kModelDownloading;
    progressValue = progress;
    const auto msg = "Downloading model (79 MB): " + juce::String(static_cast<int>(progress * 100)) + "%";
    progressBar->setVisible(true);
    progressLabel.setVisible(true);
    progressLabel.setText(msg, juce::dontSendNotification);
    setStatus(msg, Colors::warning);
    refreshDetectButton();
}

void MainComponent::onModelThreadDone(bool ok, bool downloaded, const juce::String& error)
{
    modelThread_.reset();  // it posted this as its final statement
    progressBar->setVisible(false);
    progressLabel.setVisible(false);

    modelLoaded_ = ok;
    modelState_ = ok ? kModelReady : kModelFailed;
    modelError_ = error;
    if (ok)
        setStatus(downloaded ? "Model downloaded - Ready" : "Ready",
                  downloaded ? Colors::success : Colors::textDim);
    else
        setStatus(error, Colors::error);
    refreshDetectButton();
}

void MainComponent::refreshDetectButton()
{
    const bool hasAudio = !currentItem_.audioPath.empty();
    juce::String text = "Detect Beats", tip;
    bool enabled = false;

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
        tip = "Loading the neural network";
    }
    else if (modelState_ == kModelDownloading)
    {
        text = "Downloading...";
        tip = "First-run download of the 79 MB neural network model";
    }
    else if (modelState_ == kModelFailed && !OrtRuntime::isUsable())
    {
        // It is loaded once, when REAPER starts, so trying again is pointless
        tip = modelError_ + ", then restart REAPER";
    }
    else if (modelState_ == kModelFailed)
    {
        text = "Retry model";
        tip = modelError_ + ". Click to try again, or place " + ModelManager::kModelFilename
            + " in " + fromUtf8(ModelManager::getModelDir()) + " or next to the plugin and click.";
        enabled = true;
    }
    else
    {
        tip = hasAudio ? "Run neural beat detection on the selected audio item"
            : currentItem_.item ? "Selected item has no audio source (MIDI or empty)"
                                : "Select an audio item in REAPER";
        enabled = hasAudio;
    }

    detectButton.setButtonText(text);
    detectButton.setEnabled(enabled);
    if (detectButton.getTooltip() != tip) detectButton.setTooltip(tip);
}
