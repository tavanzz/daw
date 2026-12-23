#pragma once

#include "daw/controller/Session.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace daw::ui::desktop
{

/**
    The browser's page of presets: every one in the session's presets folder, searched,
    dragged onto a track or a mixer slot, or loaded with a double-click; a right-click
    moves one to the bin.
*/
class PresetBrowserPanel final : public juce::Component, private juce::ListBoxModel
{
public:
    /** What a dragged preset is described as: this, then its path (see
        controller::draggedItemFor()). */
    static inline const juce::String dragPrefix{"preset:"};

    explicit PresetBrowserPanel(controller::Session& sessionToEdit);
    ~PresetBrowserPanel() override;

    /** Lists the folder again. */
    void rescan();
    /** Lists it again if a preset was saved or deleted since. At the UI's rate. */
    void refresh()
    {
        if (session.getPresetsRevision() != shownRevision)
            rescan();
    }

    /** A preset was double-clicked. */
    std::function<void(const juce::File&)> onUse;

    [[nodiscard]] int getNumPresets() const noexcept { return static_cast<int>(items.size()); }

    void resized() override;
    void paint(juce::Graphics& g) override;
    void lookAndFeelChanged() override;
    void visibilityChanged() override;

private:
    struct Item
    {
        juce::File file;
        juce::String name;
        juce::String kind; ///< what it is for
    };

    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& event) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& event) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override;
    bool mayDragToExternalWindows() const override { return true; }

    void search();

    controller::Session& session;
    std::vector<Item> all, items;
    int shownRevision = 0;
    juce::TextEditor searchField;
    juce::ListBox list;
    juce::Label footer;
};

} // namespace daw::ui::desktop
