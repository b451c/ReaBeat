#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "ActionRunner.h"
#include "BeatDetector.h"
#include "WaveformView.h"
#include <unordered_map>

// Main UI component for ReaBeat native extension.

class MainComponent : public juce::Component,
                      public juce::Timer,
                      public juce::Button::Listener,
                      public juce::ComboBox::Listener
{
public:
    MainComponent();
    ~MainComponent() override;

    // Callback: toggle dock/undock (set by DockableWindow)
    std::function<void()> onToggleDock;
    std::function<bool()> onIsDocked;
    // Callback: UI scale changed - host window must re-fit the component
    std::function<void()> onUiScaleChanged;

    // UI scale (1.0-2.0), persisted in REAPER ExtState. It is reported to JUCE
    // as this window's desktop scale factor: painting, repaint regions, mouse
    // positions, screen coordinates and popup menus then all use it. Do NOT
    // use setTransform() for this - JUCE ignores a transform on the top-level
    // component when it maps the mouse, so controls are painted in one place
    // and clickable in another (GitHub issue #3).
    float getUiScale() const { return uiScale_; }
    void setUiScale(float scale);
    float getDesktopScaleFactor() const override
    {
        return uiScale_ * juce::Desktop::getInstance().getGlobalScaleFactor();
    }

    // Polling and playhead timers run only while the window is on screen
    void setHostVisible(bool visible);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void timerCallback() override;
    void buttonClicked(juce::Button* button) override;
    void comboBoxChanged(juce::ComboBox* combo) override;

private:
    friend struct UiTestAccess;  // TestUiHooks.cpp

    // --- UI Components ---

    juce::Image icon_;  // a member: a static image would outlive JUCE's shutdown

    // Transparent container; clicks on its background go to the parent
    struct Panel : juce::Component
    {
        std::function<void(juce::Graphics&)> onPaint;
        Panel() { setInterceptsMouseClicks(false, true); }
        void paint(juce::Graphics& g) override { if (onPaint) onPaint(g); }
    };
    // Header and footer (Apply, status) belong to the window itself. Between
    // them: the results (waveform, BPM row), then the actions, which scroll
    // when the window is too low. In a very low window the results move into
    // the scrolled part as well.
    Panel resultsPanel_, actionsPanel_, scrollBody_;
    juce::Viewport viewport_;

    // Header
    juce::Label titleLabel;
    juce::Label versionLabel;
    juce::TextButton metronomeBtn{"Met"};
    juce::TextButton supportButton{"Support"};

    // Source info
    juce::Label sourceLabel;
    juce::TextButton detectButton{"Detect Beats"};

    // Waveform with beat markers
    WaveformView waveformView;

    // Progress
    std::unique_ptr<juce::ProgressBar> progressBar;
    double progressValue = 0.0;
    juce::Label progressLabel;

    // Results
    juce::Label bpmLabel;
    juce::TextButton bpmHalfBtn{"/2"};
    juce::TextEditor bpmEditor;
    juce::TextButton bpmDoubleBtn{"x2"};
    juce::Label bpmOriginalLabel;   // "(was X)" after editing
    juce::TextButton setSessionTempoBtn{"Set session"};
    juce::ComboBox timeSigCombo;    // Auto / 2/4 / 3/4 / 4/4 / 6/8 / 9/8 / 12/8
    juce::Label beatCountLabel;
    juce::Label confidenceLabel;

    // Action mode (painted as radio circles in paint())
    juce::Label actionLabel;
    juce::ToggleButton matchTempoRadio{"Match Tempo"};
    juce::ToggleButton tempoMapRadio{"Insert Tempo Map"};
    juce::ToggleButton stretchRadio{"Insert Stretch Markers"};
    juce::ToggleButton clickTrackRadio{"MIDI Click Track"};

    // Match Tempo options
    juce::Label matchRefLabel;      // "Match to:"
    juce::ComboBox matchRefCombo;   // Reference item dropdown
    juce::Label targetBpmLabel;     // "Target BPM:"
    juce::TextEditor targetBpmEditor;
    juce::ToggleButton alignCheckbox{"Align first downbeat to bar"};

    // Tempo Map options
    juce::ComboBox tempoMapModeCombo;

    // Stretch Markers options
    juce::ComboBox markerModeCombo;
    juce::Label quantizeLabel;
    juce::ComboBox quantizeCombo;
    juce::Label strengthLabel;
    juce::Slider strengthSlider;
    juce::ComboBox stretchQualityCombo;

    // Click track: no options, only a hint
    juce::Label clickTrackHint;

    // Apply
    juce::TextButton applyButton{"Apply"};

    // Status
    juce::Label statusLabel;
    juce::ToggleButton tooltipCheckbox{"Tooltips"};
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;

    // --- State ---

    enum ActionMode { kMatchTempo = 0, kTempoMap = 1, kStretchMarkers = 2, kClickTrack = 3 };
    ActionMode actionMode_ = kMatchTempo;

    struct ItemState
    {
        void* item = nullptr;
        void* take = nullptr;
        std::string guid;  // ReaperActions::itemKey: item GUID + take GUID
        std::string name;
        float duration = 0;
        std::string audioPath;
    };
    ItemState currentItem_;

    bool hostVisible_ = false;
    bool detecting_ = false;
    bool detected_ = false;
    DetectionResult detection_;

    // Exact BPM of the current item (detected beats per minute). The field only
    // shows it: rounding to its one decimal would drift by 0.1 s in 5 minutes.
    // Set by detection, cache restore, /2 and x2; by the text only when typed.
    double bpm_ = 0;

    // Match Tempo target. Follows the project / the reference item until the
    // user types a value.
    double targetBpm_ = 0;
    bool targetTyped_ = false;

    float uiScale_ = 1.0f;

    // Time signature choice: 1 = Auto, else a timeSigCombo item. Kept here
    // because the combo has no selected item while it shows the detected meter.
    int meterId_ = 1;
    // Bars of the detected meter, incl. manual edits made in Auto - "Auto"
    // brings them back after another meter was chosen
    std::vector<float> autoDownbeats_;
    int autoTimeSigNum_ = 4;
    int autoTimeSigDenom_ = 4;

    // Beat flash indicator
    bool beatFlashing_ = false;
    bool beatFlashDownbeat_ = false;
    uint32_t beatFlashTime_ = 0;
    int bpmRowY_ = 0;  // y position of the BPM row in resultsPanel_, set in resized()
    void repaintBeatDot() { resultsPanel_.repaint(2, bpmRowY_ + 6, 14, 14); }

    std::unordered_map<std::string, DetectionResult> cache_;
    int lastStretchMarkerCount_ = -1; // poll for REAPER stretch marker changes
    int markerModeRereadCounter_ = 0; // periodic re-read in marker mode (every ~1s)

    // Reference item info for "Match to:" dropdown
    struct CachedItemInfo {
        std::string name;
        double tempo = 0;              // incl. the user's correction
        float confidence = 0;
        int meterId = 1;
        std::vector<float> autoDownbeats;
        int autoTimeSigNum = 4, autoTimeSigDenom = 4;
        bool markerMode = false;       // stretch markers were being edited
    };
    std::unordered_map<std::string, CachedItemInfo> cacheInfo_;
    std::vector<std::string> matchRefGuids_;
    std::unordered_map<std::string, std::string> matchRefSelection_; // itemGUID -> refGUID
    void rebuildMatchRefCombo();

    class DetectionThread;
    std::unique_ptr<DetectionThread> detectionThread_;

    BeatDetector beatDetector_;

    // The model is loaded (and downloaded when missing) on a worker thread;
    // beatDetector_ belongs to that thread until modelState_ is kModelReady.
    class ModelThread;
    std::unique_ptr<ModelThread> modelThread_;
    enum ModelState { kModelLoading, kModelDownloading, kModelReady, kModelFailed };
    ModelState modelState_ = kModelLoading;
    juce::String modelError_;
    bool modelLoaded_ = false;      // same as modelState_ == kModelReady
    // Undo point of the last Apply as REAPER names it. In beat mode Cmd+Z
    // undoes the Apply only while it still is REAPER's newest undo point.
    std::string applyUndoPoint_, applyRedoPoint_;

    ActionRunner::Options lastRun_;    // for the UI test hooks

    bool cancelRequested_ = false;  // Cancel clicked, detection still winding down

    // --- Layout ---
    //
    // Every part of the window is a list of rows. Order, heights and positions
    // of the controls are written there and nowhere else.
    struct Cell
    {
        juce::Component* component;
        int x, dy;  // from the left edge of the area; x < 0: from its right edge
        int w, h;   // w <= 0: up to the right edge, less that many pixels
    };
    struct Row { int height; std::vector<Cell> cells; };
    using Rows = std::vector<Row>;
    Rows headerRows();
    Rows resultRows(bool withBpmHint);
    Rows actionRows(ActionMode mode, bool withStrength);
    static int heightOf(const Rows& rows);
    static void place(const Rows& rows, juce::Rectangle<int> area);
    void layoutStatus(int y, int rightInset);
    // Scrolls just enough to show a control (or a span of the scrolled part)
    void reveal(const juce::Component& c);
    void reveal(int top, int bottom);
    int footerLineY_ = 0;           // edge of the scrolled part, 0 = not scrolling

    // --- Methods ---

    void updateSelectedItem();
    bool currentItemValid() const;
    void setBpm(double bpm);           // state + field + "(was X)" hint
    void updateBpmHint();
    void updateGrid();                 // grid overlay in the waveform
    // Session tempo that "Match to: Project" aims at - the one place that says
    // which tempo that is; label, target field and Apply all follow it
    double projectTempo() const;
    void refreshTarget();              // label and target field, from the timer too
    // Remember edits, BPM, meter and reference choice of the current item
    void saveCurrentItemState();
    void startDetection();
    // forGuid/forName identify the item the detection was STARTED for -
    // the user may have selected a different item while it ran
    void onDetectionComplete(const DetectionResult& result,
                             const std::string& forGuid,
                             const std::string& forName);
    // User entry point (Apply button, Enter): validates the fields, then applies
    void requestApply();
    void applyAction();
    // False (with a status message) when the field holds a number outside kMinBpm..kMaxBpm
    bool checkBpmField(juce::TextEditor& field);
    // Run on the current item and show the status. Returns true if anything changed.
    bool runAction(const ActionRunner::Options& options,
                   const ActionRunner::Reference* reference = nullptr);
    void updateUI();
    // Apply a time-sig dropdown selection: override meter + recompute
    // downbeats (or restore neural ones for Auto)
    void applyTimeSigSelection(int meterId);
    void setMeterFields(int meterId);  // meterId_ and the meter of detection_
    // Show cache_[current item] as it was left (BPM, meter, marker mode)
    bool showCachedResult();
    bool undoLastApply(bool redo);
    void showResults(bool show);
    void setActionMode(ActionMode mode);
    void setStatus(const juce::String& msg, juce::Colour colour);
    void startModelThread();
    void onModelDownloading(float progress);
    void onModelThreadDone(bool ok, bool downloaded, const juce::String& error);
    // Text, enabled state and tooltip of the Detect / Cancel / Retry button,
    // derived from the state above - the only place that sets them for good
    void refreshDetectButton();

    void paintBeatDot(juce::Graphics& g);

    // Custom radio button painting
    void paintRadioButton(juce::Graphics& g, juce::ToggleButton& btn);

    // Colors
    struct Colors
    {
        static inline juce::Colour bg{0xff1e1e1e};
        static inline juce::Colour accent{0xffc8a040};
        static inline juce::Colour text{0xffe8e8e8};
        static inline juce::Colour textDim{0xff808080};
        static inline juce::Colour success{0xff5cb85c};
        static inline juce::Colour error{0xffd94848};
        static inline juce::Colour warning{0xffe8a838};
        static inline juce::Colour inputBg{0xff2a2a2a};
        static inline juce::Colour buttonBg{0xff3a3a3a};
        static inline juce::Colour confHigh{0xff5cb85c};
        static inline juce::Colour confMed{0xffc8a040};
        static inline juce::Colour confLow{0xffd94848};
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
