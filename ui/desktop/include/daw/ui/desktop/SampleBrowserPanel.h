#pragma once

#include "daw/controller/SampleLibrary.h"
#include "daw/controller/Session.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace daw::services
{
class UserSettings;
}

namespace daw::ui::desktop
{

/**
    The browser's page of samples: the audio files of folders the user adds, searched,
    listened to with a click (when "Preview" is on), dragged onto tracks, the sampler or a
    drum pad, or imported with a double-click. Folders, favourites and the preview
    choices are kept in the user settings.
*/
class SampleBrowserPanel final : public juce::Component, private juce::ListBoxModel
{
public:
    /** What a dragged sample is described as: this, then its path. */
    static inline const juce::String dragPrefix{"sample:"};

    explicit SampleBrowserPanel(controller::Session& sessionToHear);
    ~SampleBrowserPanel() override;

    /** Where folders and preview choices are read from and written to; null: nowhere. */
    void setSettings(services::UserSettings* settingsToUse);
    /** Takes in finished listings. At the UI's rate. */
    void refresh();

    /** A sample was double-clicked. */
    std::function<void(const juce::File&)> onImport;

    [[nodiscard]] controller::SampleLibrary& getLibrary() noexcept { return library; }

    void resized() override;
    void paint(juce::Graphics& g) override;
    void lookAndFeelChanged() override;
    void visibilityChanged() override;

private:
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& event) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& event) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override;
    bool mayDragToExternalWindows() const override { return true; }

    void search();
    void save();
    void chooseFolder();
    void showFolderMenu();
    [[nodiscard]] float gain() const;

    controller::Session& session;
    services::UserSettings* settings = nullptr;
    controller::SampleLibrary library;
    std::vector<controller::LibrarySample> items;
    int shownRevision = -1;

    juce::TextButton addButton{"Add Folder..."};
    juce::TextButton foldersButton{"Folders"};
    juce::TextEditor searchField;
    juce::ToggleButton previewButton{"Preview"};
    juce::Slider volume;
    juce::ToggleButton favouritesButton{"Favourites"};
    juce::ListBox list;
    juce::Label footer;
    std::unique_ptr<juce::FileChooser> chooser;
};

} // namespace daw::ui::desktop
