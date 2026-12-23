#pragma once

#include "daw/services/UserSettings.h"
#include "daw/ui/desktop/AppServices.h"

#include "daw/controller/CoopSession.h"
#include "daw/controller/PluginLibrary.h"
#include "daw/controller/Session.h"
#include "daw/ui/desktop/ArrangeView.h"
#include "daw/ui/desktop/CoopPanels.h"
#include "daw/ui/desktop/EffectEditorWindow.h"
#include "daw/ui/desktop/HazardBand.h"
#include "daw/ui/desktop/LevelMeter.h"
#include "daw/ui/desktop/MixerView.h"
#include "daw/ui/desktop/MidiAssignmentsPanel.h"
#include "daw/ui/desktop/PanelWindow.h"
#include "daw/ui/desktop/PianoRoll.h"
#include "daw/ui/desktop/PluginBrowserPanel.h"
#include "daw/ui/desktop/PresetBrowserPanel.h"
#include "daw/ui/desktop/SampleBrowserPanel.h"
#include "daw/ui/desktop/StatusBar.h"
#include "daw/ui/desktop/ThemeManager.h"
#include "daw/ui/desktop/TransportBar.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace daw::controller
{
class ProjectRecovery;
}

namespace daw::ui::desktop
{

/**
    Content of the main window: transport bar, arrange view, master meter, the mixer
    (shown or hidden with X) and the status bar.

    Edits go to the Session; the commands (menus and shortcuts) are handled here.
    It refreshes from the session and the engine on a timer.
*/
class MainComponent final : public juce::Component,
                            public juce::ApplicationCommandTarget,
                            public juce::DragAndDropContainer,
                            public juce::FileDragAndDropTarget,
                            private juce::Timer,
                            private ThemeManager::Listener
{
public:
    enum CommandIds
    {
        newProject = 0x2001,
        openProject,
        saveProject,
        saveProjectAs,
        importAudio,
        exportMix,
        audioSettings,
        undo,
        redo,
        newTrack,
        deleteSelection,
        playPause,
        stop,
        toggleLoop,
        toggleSnap,
        zoomIn,
        zoomOut,
        zoomToFit,
        toggleMixer,
        record,
        discardRecording,
        toggleMetronome,
        toggleCountIn,
        togglePunch,
        newBus,
        toggleAutomation,
        showThemePreviews,
        showAnimations,
        toggleAllAnimations,
        newMidiTrack,
        duplicate,
        togglePianoRoll,
        quantiseNotes,
        exportMidi,
        panic,
        togglePluginBrowser,
        openWithoutPlugins,
        showPluginManager,
        openLogFolder,
        showAbout,
        checkForUpdates,
        toggleCheckAtLaunch,
        toggleIncludePreReleases,
        toggleCrashReports,
        showPrivacy,
        coopHost,
        coopJoin,
        coopShowSession,
        coopCopyInvite,
        coopPlayForEveryone,
        coopStopForEveryone,
        coopToggleFollow,
        coopLeave,
        coopClose,
        // One command per theme of the library, in menu order (Cmd+1, Cmd+2, ...).
        firstTheme = 0x2100,
        lastTheme = firstTheme + 8,
        splitClips,
        cutSelection,
        copySelection,
        pasteClipboard,
        crossfadeClips,
        nextTake,
        previousTake,
        newGroup,
        midiAssignments
    };

    /** pluginLibrary: the app's plugins (null: only the built-in effects). */
    MainComponent(controller::Session& sessionToShow, juce::AudioDeviceManager& audioDeviceManager,
                  juce::ApplicationCommandManager& applicationCommandManager,
                  ThemeManager& themeManager, controller::PluginLibrary* libraryToUse = nullptr);
    ~MainComponent() override;

    /** Opens a project or imports an audio file (e.g. given on the command line). */
    void openFile(const juce::File& file);

    /** Opens windows for a review of the interface (the app's --show option):
        "previews" (the themes), "animations" (their settings), "mixer", "editors" (those
        of the first track with effects), "browser" (the plugin browser), "plugins" (the
        Plugin Manager). */
    void showForReview(const juce::StringArray& what);

    /** What the app provides for the Help menu (log folder, ...). */
    void setAppServices(AppServices servicesToUse);

    /** The app's co-op session (null: the Co-op menu is off). The app updates it before
        the session, at the same rate. */
    void setCoopSession(controller::CoopSession* coopToUse);

    /** A knob or button of a MIDI controller: learns it, moves what it is assigned to,
        or does its transport action. */
    void handleControlChange(const engine::io::ControlChange& change);
    [[nodiscard]] controller::MidiControl& getMidiControl() noexcept { return midiControl; }

    /** Co-op > Host a Session... or Join a Session..., with a link filled in (the app's
        micinstation:// links). */
    void showCoopStart(CoopStartPanel::Mode mode, const juce::String& link = {});
    void showCoopSession();

    /** A micinstation:// link the system handed the app: an invite opens Join a Session,
        a server link Host a Session, with the link filled in. */
    void openCoopLink(const juce::String& link);

    /** Opens the co-op copy in this folder and goes back into its session. */
    juce::Result rejoinCoop(const juce::File& copyFolder);

    /** The co-op windows' content, when they are open (tests). */
    [[nodiscard]] CoopStartPanel* findCoopStartPanel() const;
    [[nodiscard]] CoopSessionPanel* findCoopSessionPanel() const;

    /** Shows the update panel (the app does when a check at launch found a release). */
    void showUpdatePanel();

    /** The first launch's questions; `finished` gets the crash-report answer (nothing if
        that page was not shown or the window was closed). */
    void showFirstLaunch(services::FirstLaunchPages pages, std::function<void(std::optional<bool>)> finished);

    void showError(const juce::String& title, const juce::String& message);

    /** Offers the newest recovery copy left by a run that ended without closing its
        project (Recover / Delete / Not Now), the next one after Delete. withPlugins
        as for Session::openProject(); declined runs if none is recovered. */
    void offerProjectRecovery(controller::ProjectRecovery& recovery, bool withPlugins,
                              std::function<void()> declined);

    /** If the project has unsaved changes, asks whether to save them first; then
        runs next, unless the user cancelled (or saving failed). */
    void askToSaveChanges(std::function<void()> next);

    void resized() override;
    void paint(juce::Graphics& g) override;
    void lookAndFeelChanged() override;

    [[nodiscard]] ArrangeView& getArrangeViewForTesting() noexcept { return arrangeView; }
    [[nodiscard]] PianoRoll& getPianoRollForTesting() noexcept { return pianoRoll; }
    [[nodiscard]] EffectEditors& getEffectEditorsForTesting() noexcept { return effectEditors; }
    [[nodiscard]] PluginBrowserPanel& getPluginBrowserForTesting() noexcept { return pluginBrowser; }
    [[nodiscard]] SampleBrowserPanel& getSampleBrowserForTesting() noexcept { return sampleBrowser; }
    [[nodiscard]] PresetBrowserPanel& getPresetBrowserForTesting() noexcept { return presetBrowser; }
    [[nodiscard]] MixerView& getMixerForTesting() noexcept { return mixerView; }
    [[nodiscard]] StatusBar& getStatusBarForTesting() noexcept { return statusBar; }

    /** Where plugin editor windows were last; the app keeps them in the user settings. */
    [[nodiscard]] WindowPositions& getPluginWindowPositions() noexcept { return pluginWindows; }

    /** Opens a MIDI clip in the piano roll (the lower panel), as a double-click does. */
    void editClip(model::ObjectId clipId);

    // juce::ApplicationCommandTarget
    juce::ApplicationCommandTarget* getNextCommandTarget() override;
    void getAllCommands(juce::Array<juce::CommandID>& commands) override;
    void getCommandInfo(juce::CommandID commandId, juce::ApplicationCommandInfo& result) override;
    bool perform(const InvocationInfo& info) override;

    // juce::FileDragAndDropTarget: project files dropped anywhere (audio files go to
    // the track lanes).
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    /** The pages of the browser (B). */
    enum class BrowserPage
    {
        plugins,
        samples,
        presets
    };
    void showBrowserPage(BrowserPage page);

private:
    void timerCallback() override;
    void themeAboutToChange() override;
    void animationSettingsChanged() override;
    void showMixer(bool shouldShow);
    void showPianoRoll(bool shouldShow);
    void showLowerPanel(bool shouldShow);
    void chooseMidiExport();
    void themeChanged() override;
    void showPanel(std::unique_ptr<PanelWindow>& window, const juce::String& title,
                   const std::function<std::unique_ptr<juce::Component>()>& makeContent);
    void mixerFrame(double seconds);
    void togglePlayPause();
    void openProjectFile(const juce::File& file, bool withPlugins = true);
    void showPluginBrowser(bool shouldShow);
    void reportUnavailablePlugins();
    void offerRecovery();
    void chooseAudioToImport();
    void chooseProjectToOpen(bool withPlugins = true);
    void chooseProjectToSave(std::function<void()> afterSaving = {},
                             const juce::String& title = "Save the project");
    void saveThen(std::function<void()> afterSaving);
    /** Imports audio, first asking where to save a project that needs a folder for it. */
    void importAudioFiles(juce::Array<juce::File> files, model::Ticks position,
                          std::optional<model::ObjectId> ontoTrack);
    void showAudioSettings();
    void toggleRecording();
    void startRecording();
    void confirmDiscardRecording();
    void startCoop(CoopStartPanel::Mode mode, const juce::String& link, const juce::String& name,
                   std::function<void(juce::Result)> started);
    void confirmLeaveCoop();
    void confirmCloseCoop();
    void refreshCoop();
    [[nodiscard]] juce::File coopFolder() const;

    controller::Session& session;
    juce::AudioDeviceManager& deviceManager;
    juce::ApplicationCommandManager& commandManager;
    ThemeManager& themes;
    controller::PluginLibrary* pluginLibrary;
    AppServices appServices;

    TransportBar transportBar;
    HazardBand hazardBand;
    ArrangeView arrangeView;
    LevelMeter masterMeter;
    MixerView mixerView;
    PianoRoll pianoRoll{session};
    bool mixerVisible = true;      // the lower panel: the mixer or the piano roll
    bool showingPianoRoll = false; // which of them
    float mixerAmount = 1.0f; // how much of the mixer shows, while it slides
    float mixerFrom = 1.0f;
    double mixerSlideStart = -1.0;
    AnimationLink mixerSlide{*this, appearance::AnimationEffect::panelTransitions,
                             [this](double seconds) { mixerFrame(seconds); }};
    std::unique_ptr<ThemeCrossfade> crossfade;
    controller::MidiControl midiControl{session}; // above the windows: the panel ends learning
    std::unique_ptr<PanelWindow> previewsWindow;
    std::unique_ptr<PanelWindow> animationsWindow;
    std::unique_ptr<PanelWindow> pluginManagerWindow;
    std::unique_ptr<PanelWindow> midiAssignmentsWindow;
    std::unique_ptr<PanelWindow> aboutWindow;
    std::unique_ptr<PanelWindow> updateWindow;
    std::unique_ptr<PanelWindow> firstLaunchWindow;
    std::unique_ptr<PanelWindow> coopStartWindow;
    std::unique_ptr<PanelWindow> coopSessionWindow;
    controller::CoopSession* coop = nullptr;
    std::uint64_t lastCoopRevision = 0;
    coop::Client::Status lastCoopStatus = coop::Client::Status::idle;
    StatusBar statusBar{session};
    PluginBrowserPanel pluginBrowser;
    // The browser's other pages, and the buttons that choose one.
    SampleBrowserPanel sampleBrowser;
    PresetBrowserPanel presetBrowser;
    juce::TextButton pluginsTab{"Plugins"}, samplesTab{"Samples"}, presetsTab{"Presets"};
    BrowserPage browserPage = BrowserPage::plugins;
    bool browserVisible = false;
    int unavailableCheck = 0; // updates to wait before naming plugins a project lacks
    WindowPositions pluginWindows;
    EffectEditors effectEditors{session, pluginWindows};
    double lastSlowWarning = 0.0;
    juce::TooltipWindow tooltipWindow{this};

    std::unique_ptr<juce::FileChooser> fileChooser;
    double lastRefreshSeconds = 0.0;
    engine::TransportState lastState = engine::TransportState::stopped;
    juce::uint64 lastRevision = 0;
    bool lastSelection = false;
    bool lastRecording = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};

} // namespace daw::ui::desktop
