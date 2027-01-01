#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "ActionRunner.h"
#include "SavedResults.h"
#include "BeatDetector.h"
#include "ReaBeatLookAndFeel.h"
#include "WaveformView.h"
#include <array>
#include <optional>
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
    // A click gives the keyboard to the text field or waveform under the mouse,
    // or else to the window, whose shortcuts then work. late: called again some
    // time after the click, see DockableWindow::keepFocusAfterClick
    void giveKeysTo(juce::Component* clicked, bool late);
    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override;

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

    ReaBeatLookAndFeel lookAndFeel_;  // before every component that uses it

    // --- UI Components ---

    juce::Image icon_;  // a member: a static image would outlive JUCE's shutdown

    // The parts of a BPM. Anything else, such as a Space, changes nothing: an
    // edit would replace the exact BPM by the rounded one in the field.
    struct BpmField : juce::TextEditor
    {
        void insertTextAtCaret(const juce::String& text) override
        {
            if (text.isEmpty() || text.containsAnyOf("0123456789.,")) juce::TextEditor::insertTextAtCaret(text);
        }
    };

    // Hears every mouse button press in the window
    struct ClickListener : juce::MouseListener
    {
        explicit ClickListener(MainComponent& mc) : owner(mc) {}
        void mouseDown(const juce::MouseEvent& e) override { owner.giveKeysTo(e.originalComponent, false); }
        MainComponent& owner;
    };
    ClickListener clickListener_{*this};

    // Transparent container; clicks on its background go to the parent
    struct Panel : juce::Component
    {
        std::function<void(juce::Graphics&)> onPaint;
        Panel() { setInterceptsMouseClicks(false, true); }
        void paint(juce::Graphics& g) override { if (onPaint) onPaint(g); }
    };
    // Header, Apply and status belong to the window itself. Between them: the
    // waveform with its help line, the BPM rows, and the actions with their
    // options, which scroll when the window is too low. In a very low window
    // the waveform and the BPM rows move into the scrolled part as well.
    Panel headerPanel_, wavePanel_, bpmPanel_, actionsPanel_, scrollBody_;
    juce::Viewport viewport_;

    // Header
    juce::Label titleLabel;
    juce::Label versionLabel;
    juce::TextButton optionsButton{"Options"};
    juce::TextButton supportButton{"Support"};

    // Source info
    juce::Label sourceLabel;
    juce::TextButton detectButton{"Detect Beats"};

    // Waveform with beat markers, and what the mouse and N do in it
    WaveformView waveformView;
    juce::Label helpLabel;
    juce::Label gapLabel;

    // Empty screen, below the logo: what is wrong (red), what to do next
    juce::Label emptyErrorLabel;
    juce::Label emptyLabel;
    int splashY_ = 0;               // top of the logo, 0 = no room for it

    // Progress
    std::unique_ptr<juce::ProgressBar> progressBar;
    void showProgress(const juce::String& text);  // from 0 %
    double progressValue = 0.0;
    juce::Label progressLabel;

    // Results
    juce::Label bpmLabel;
    juce::TextButton bpmHalfBtn{"/2"};
    BpmField bpmEditor;
    juce::TextButton bpmDoubleBtn{"x2"};
    juce::Label bpmHintLabel;       // detected / file name / quarter-note BPM
    juce::TextButton setSessionTempoBtn{"Set project tempo"};
    juce::TextButton metronomeBtn{"Metronome"};
    juce::ComboBox timeSigCombo;    // Auto / 2/4 / 3/4 / 4/4 / 6/8 / 9/8 / 12/8
    juce::Label beatCountLabel;
    juce::Label confidenceLabel;

    // Actions
    juce::ToggleButton matchTempoRadio{"Match Tempo"};
    juce::ToggleButton tempoMapRadio{"Insert Tempo Map"};
    juce::ToggleButton stretchRadio{"Insert Stretch Markers"};
    juce::ToggleButton clickTrackRadio{"MIDI Click Track"};

    // Match Tempo options
    juce::Label matchRefLabel;      // "Match to:"
    juce::ComboBox matchRefCombo;   // Reference item dropdown
    juce::Label targetBpmLabel;     // "Target BPM:"
    BpmField targetBpmEditor;
    juce::ToggleButton alignCheckbox{"Align first downbeat to bar"};
    juce::Label refNoteLabel;       // side effects of matching to an item

    // Tempo Map options
    juce::Label tempoModeLabel;
    juce::ComboBox tempoMapModeCombo;
    juce::Label midiLabel;
    juce::ComboBox midiCombo;

    // Stretch Markers options
    juce::Label markerModeLabel;
    juce::ComboBox markerModeCombo;
    juce::Label quantizeLabel;
    juce::ComboBox quantizeCombo;
    juce::Label strengthLabel;
    juce::Slider strengthSlider;
    juce::Label stretchQualityLabel;
    juce::ComboBox stretchQualityCombo;

    // What Apply will do
    juce::Label hintLabel;

    // Apply
    juce::TextButton applyButton{"Apply"};

    // Status
    juce::Label statusLabel;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;

    // --- State ---

    enum ActionMode { kMatchTempo = 0, kTempoMap = 1, kStretchMarkers = 2, kClickTrack = 3 };
    ActionMode actionMode_ = kMatchTempo;

    struct ItemState
    {
        void* item = nullptr;
        void* take = nullptr;
        std::string guid;  // ReaperActions::itemKey: project, item GUID, take GUID
        int companions = 0;  // items that are edited together with it
        std::string name;
        float duration = 0;
        std::string audioPath;
        double sourceLength = 0;  // seconds, 0 = unknown
        SourceRange part;         // of the source: what the item played when a detection started
    };
    ItemState currentItem_;

    void placeWaveform();  // where the item is, for clicks and the playhead

    // After a detection the item can be made longer, or cut to a part with another tempo.
    // Then the status line says that the result no longer fits
    void checkPart();
    // What the item plays of the result: the window shows and counts this
    void updateShown();
    SourceRange shown_;
    std::array<double, 3> shownFor_{};      // length, start, rate of the item it belongs to
    int shownBeats() const { return static_cast<int>(shown_.count(detection_.beats)); }
    std::array<double, 4> checkedEdges_{};  // length, start, rate, markers of the item when it was checked
    juce::String outdated_;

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
    bool playing_ = false;
    void repaintBeatDot() { bpmPanel_.repaint(0, 0, kMarginX, 24); }

    std::unordered_map<std::string, DetectionResult> cache_;
    std::vector<double> editedMarkers_;     // the markers of the take after the last edit by hand
    int lastStretchMarkerCount_ = -1; // poll for REAPER stretch marker changes
    int markerModeRereadCounter_ = 0; // periodic re-read in marker mode (every ~1s)

    // Reference item info for "Match to:" dropdown
    struct CachedItemInfo {
        std::string name;
        double sourceLength = 0;       // tells whether the take still plays the same recording
        double tempo = 0;              // incl. the user's correction
        float confidence = 0;
        int meterId = 1;
        std::vector<float> autoDownbeats;
        int autoTimeSigNum = 4, autoTimeSigDenom = 4;
        bool markerMode = false;       // stretch markers were being edited
        bool edited = false;           // beats changed by hand
        SourceRange shown;             // see updateShown()
        std::array<double, 3> shownFor{};
        std::string path;              // of the recording; empty: not known yet
        int order = 0;                 // the higher, the later it was in the window
    };
    std::unordered_map<std::string, CachedItemInfo> cacheInfo_;
    int cacheOrder_ = 0;
    // Results are kept in the project file
    SavedResult toSaved(const std::string& guid) const;
    void addSaved(const std::string& guid, const SavedResult& saved);
    void importSavedResults();
    // The selected item the window is about, and how it was found the last time
    MediaItem* itemToShow();
    int selectedCount_ = 0;
    void* touchedTrack_ = nullptr;
    void* keptFrom_ = nullptr;      // touched without a click on its item: the window stayed
    double keptAt_ = 0;             // edit cursor then
    // Stretch marker edits are for the items recorded with this one too, see Companions::inStep
    void editMarker(const std::function<bool(MediaItem*, MediaItem_Take*, const std::vector<MediaItem*>&)>& edit,
                    const char* done, const char* failed);
    bool takeResultOfSameRecording();
    std::vector<std::string> matchRefGuids_;
    std::unordered_map<std::string, std::string> matchRefSelection_; // itemGUID -> refGUID
    std::vector<juce::String> matchRefNames_;  // "2: file.wav", in full
    void rebuildMatchRefCombo();
    void updateMatchRefTexts();        // entries, shortened to the list's width
    bool hasReference() const;         // "Match to:" is an item, not the project

    // An edited result that a new detection replaced, or, after undo brought
    // it back, that new detection (redo). Cmd+Z / Cmd+Shift+Z swap them.
    struct ReplacedResult
    {
        std::string guid;
        DetectionResult result;
        CachedItemInfo info;
        std::string applyUndoPoint;
        bool redo = false;
    };
    std::optional<ReplacedResult> replaced_, beingReplaced_;
    bool swapReplacedResult(bool redo);
    uint32_t discardConfirmUntil_ = 0;  // the button asks "Discard edits?" until then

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
    // What the user can do about it: download again, or it was their own Cancel
    enum class ModelProblem { none, download, cancelled, other };
    ModelProblem modelProblem_ = ModelProblem::none;
    juce::String detectError_;      // why the current item has no result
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
    static constexpr int kMarginX = 16, kMarginY = 10;
    struct Cell
    {
        juce::Component* component;
        int x, dy;  // from the left edge of the area; x < 0: from its right edge
        int w, h;   // w <= 0: up to the right edge, less that many pixels
    };
    struct Row { int height; std::vector<Cell> cells; };
    using Rows = std::vector<Row>;
    Rows headerRows(bool oneRow);
    Rows bpmRows(int width, bool withNumbers);
    Rows actionGridRows(int width);
    Rows optionRows(ActionMode mode, int width, bool withHint);
    static int heightOf(const Rows& rows);
    static void place(const Rows& rows, juce::Rectangle<int> area);
    void layoutEmptyScreen(juce::Rectangle<int> area);
    // BPM, actions, Apply and status below top; the waveform too unless it has
    // a column of its own
    bool layoutColumn(juce::Rectangle<int> area, bool withWaveform, int scrolledHeaderH = 0);
    void placeWaveform(juce::Rectangle<int> panel, bool withHelp);
    void moveInto(juce::Component& parent, Panel& panel);
    // Scrolls just enough to show a control (or a span of the scrolled part)
    void reveal(const juce::Component& c);
    void reveal(int top, int bottom);
    void revealSelectedAction();
    int optionsY_ = 0;              // top of the options in actionsPanel_
    juce::Rectangle<int> footerLine_;  // edge of the scrolled part, empty = not scrolling

    // --- Methods ---

    void updateSelectedItem();
    bool currentItemValid() const;
    static bool sameRecording(double sourceLength, double otherLength);
    void setBpm(double bpm);           // state + field + hint
    void updateBpmHint();
    void finishTyping(juce::TextEditor& field);  // show the number as all others are
    void updateNumbers();              // beats, bars, confidence
    void updateHelpLine();
    void updateSourceLabel();
    void updateEmptyScreen();
    void clearStatus();                // nothing to report about the current item
    void updateGrid();                 // grid overlay in the waveform
    // Session tempo that "Match to: Project" aims at - the one place that says
    // which tempo that is; label, target field and Apply all follow it
    double projectTempo() const;
    void refreshTarget();              // label and target field, from the timer too
    // Remember edits, BPM, meter and reference choice of the current item
    void saveCurrentItemState();
    void startDetection();
    // startedFor: the item as it was then - the user may have selected a
    // different one while the detection ran
    void onDetectionComplete(const DetectionResult& result, const ItemState& startedFor);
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
    // meterId_ and the meter of detection_, which counts detected beats: 4/4
    // picked at half the beat rate is 8. Needs bpm_ and the beats.
    void setMeterFields(int meterId);
    std::vector<float> barsForMeter() const;  // the downbeats the meter of detection_ gives
    // After a BPM change: a picked meter stays what it is. Bar lines set by
    // hand are only replaced by a BPM change, and then undo brings them back.
    void recountBars();
    void barsCounted();      // the bars belong to the BPM shown
    double barsBpm_ = 0.0;
    void updateMeterText();  // the list next to the BPM
    // How a meter in detected beats is written into the project at the BPM shown
    juce::String writtenMeter(int num, int denom) const;
    int meterKey() const { return meterId_ * 1000 + detection_.timeSigNum; }  // for the undo steps
    // Show cache_[current item] as it was left (BPM, meter, marker mode)
    bool showCachedResult();
    bool undoLastApply(bool redo);
    // Visibility and texts that follow from detected_, the action and its options
    void updateControls();
    void setActionMode(ActionMode mode);
    void showOptionsMenu(juce::Component& target);
    void setTooltipsEnabled(bool enabled);
    void setStatus(const juce::String& msg, juce::Colour colour);
    void startModelThread();
    void onModelDownloading(float progress);
    void onModelThreadDone(bool ok, bool downloaded, ModelProblem problem, const juce::String& error);
    // Text, colour, enabled state and tooltip of the Detect / Cancel / Try again
    // button, derived from the state above - the only place that sets them
    void refreshDetectButton();

    void paintBeatDot(juce::Graphics& g);

    // Colors
    struct Colors
    {
        static inline juce::Colour bg{0xff1e1e1e};
        static inline juce::Colour accent{0xffc8a040};
        static inline juce::Colour text{0xffe8e8e8};
        static inline juce::Colour textDim{0xffa8a8a8};
        static inline juce::Colour success{0xff5cb85c};
        static inline juce::Colour error{0xfff07070};
        static inline juce::Colour warning{0xffe8a838};
        static inline juce::Colour onAccent{0xff1e1e1e};
        static inline juce::Colour buttonBg{0xff3a3a3a};
        static inline juce::Colour confHigh{0xff5cb85c};
        static inline juce::Colour confMed{0xffc8a040};
        static inline juce::Colour confLow{0xfff07070};
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
