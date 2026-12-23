#pragma once

#include "daw/controller/PluginBrowser.h"
#include "daw/ui/desktop/ArrangeState.h"
#include "daw/ui/desktop/TimelineRuler.h"
#include "daw/ui/desktop/TrackHeaderList.h"
#include "daw/ui/desktop/TrackLanes.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace daw::ui::desktop
{

/**
    The arrange window: ruler on top, track headers on the left, the track lanes,
    and a scroll bar for the timeline. Tracks scroll vertically; the timeline zooms
    and scrolls with Cmd + wheel / pinch and horizontal wheel movement, and follows
    the playhead while playing.
*/
class ArrangeView final : public juce::Component, private juce::ScrollBar::Listener
{
public:
    explicit ArrangeView(controller::Session& session);
    ~ArrangeView() override;

    /** Call from the UI's refresh timer: redraws what changed, moves the playhead. */
    void refresh();

    /** The tracks' input meters (after Session::takeInputPeaks()). */
    void updateMeters(double elapsedSeconds);

    void zoomIn();
    void zoomOut();
    void zoomToFit();

    [[nodiscard]] bool hasSelection() const noexcept { return !state.selection.empty(); }

    /** The automation view (A): each row's automation lane over its clips. */
    [[nodiscard]] bool isShowingAutomation() const noexcept { return state.showAutomation; }
    [[nodiscard]] ArrangeState& getStateForTesting() noexcept { return state; }

    /** The co-op session whose others and locks the view shows (null: none). */
    void setCoop(const controller::CoopSession* coop);
    /** What this participant looks at in the arrange view (the playhead is the session's). */
    [[nodiscard]] coop::Presence getPresence() const;
    /** The component items from the plugin browser are dropped on. Tests. */
    [[nodiscard]] juce::DragAndDropTarget& getDropTargetForTesting() noexcept;
    void setShowingAutomation(bool show);
    void deleteSelection();

    /** Where new material goes: the playhead. */
    [[nodiscard]] model::Ticks getInsertPosition() const;

    /** Copies the selected clips right after themselves. */
    void duplicateSelection();
    /** The selected clips with takes play the next (or the one before), going round. */
    void stepTakes(int by);
    /** Splits the selected clips the playhead is inside. */
    void splitSelection();
    /** Crossfades the selected clips where they overlap others. */
    void crossfadeSelection();
    void copySelection();
    void cutSelection();
    /** Pastes at the playhead, onto the selected clip's track if they fit there. */
    void paste();

    /** A MIDI clip to open in the piano roll (double-clicked). */
    std::function<void(model::ObjectId clipId)> onOpenClip;
    /** Dropped files that need the project saved before they can be imported. */
    std::function<void(juce::Array<juce::File>, model::Ticks, std::optional<model::ObjectId>)>
        onImportAfterSave;

    /** An effect or instrument dropped from the plugin browser was added (to open its
        editor). */
    std::function<void(model::ObjectId effectId)> onEffectAdded;

    /** Where the plugin browser's double-click puts an item: the track of the first
        selected clip, else a new track. */
    [[nodiscard]] controller::BrowserTarget getSelectedTrackTarget() const;

    /** A problem to show the user (a MIDI file that could not be read). */
    std::function<void(const juce::String& title, const juce::String& message)> onProblem;

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    class TrackArea;

    void scrollBarMoved(juce::ScrollBar* bar, double newRangeStart) override;
    void viewChanged();
    void updateScrollBar();

    ArrangeState state;
    TimelineRuler ruler{state};
    std::unique_ptr<TrackArea> trackArea;
    juce::Viewport trackViewport;
    juce::ScrollBar timelineScrollBar{false};

    juce::uint64 shownRevision = 0;
    std::uint64_t shownCoopRevision = 0;
    juce::uint32 filesShownAt = 0;
    bool filesWereMoving = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ArrangeView)
};

} // namespace daw::ui::desktop
