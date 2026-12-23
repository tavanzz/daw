#pragma once

#include "daw/controller/CoopSession.h"
#include "daw/controller/Session.h"
#include "daw/controller/TimelineViewport.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace daw::ui::desktop
{

/** What the parts of the arrange view (ruler, track lanes) share: the session, the
    visible part of the timeline, and the selected clips. */
struct ArrangeState
{
    static constexpr int laneHeight = 72;
    static constexpr int headerWidth = 270;

    explicit ArrangeState(controller::Session& sessionToEdit)
        : session(sessionToEdit)
    {
    }

    controller::Session& session;
    controller::TimelineViewport viewport;
    std::set<model::ObjectId> selection;

    /** The co-op session (null: none): the lanes show where the others are, the headers
        who holds a track. */
    const controller::CoopSession* coop = nullptr;
    /** Where the pointer is over the lanes (a track and a position), for the others. */
    std::optional<std::pair<model::ObjectId, model::Ticks>> pointer;
    /** The track looked at: under the pointer, or the last one clicked. */
    model::ObjectId lookedAt = 0;

    [[nodiscard]] bool inCoop() const { return coop != nullptr && coop->isActive(); }

    /** Automation view: each row shows one target's lane over its clips, and the
        buses and the master get rows of their own after the tracks. */
    bool showAutomation = false;
    std::map<controller::ChainOwner, model::AutomationTarget> automationTargets;

    /** Rows: the tracks, then (in the automation view) the buses and the master. */
    [[nodiscard]] int numRows() const
    {
        const auto& project = session.getProject();
        return project.getNumTracks() + (showAutomation ? project.getNumBuses() + 1 : 0);
    }

    [[nodiscard]] controller::ChainOwner ownerOfRow(int row) const
    {
        const auto& project = session.getProject();
        if (row < project.getNumTracks())
            return controller::ChainOwner::track(project.getTrack(row).getId());
        const int bus = row - project.getNumTracks();
        if (bus < project.getNumBuses())
            return controller::ChainOwner::bus(project.getBus(bus).getId());
        return controller::ChainOwner::master();
    }

    /** What a row's lane shows (volume until another target is chosen). */
    [[nodiscard]] model::AutomationTarget targetOf(const controller::ChainOwner& owner) const
    {
        const auto found = automationTargets.find(owner);
        return found != automationTargets.end() ? found->second : model::AutomationTarget::volume();
    }

    /** Called after zooming or scrolling, so every part redraws. */
    std::function<void()> onViewChanged;

    /** Opens a MIDI clip in the piano roll (a double-click on it). */
    std::function<void(model::ObjectId clipId)> onOpenClip;

    /** Imports files that need the project saved first (an MP3): the owner asks where. */
    std::function<void(juce::Array<juce::File>, model::Ticks, std::optional<model::ObjectId>)>
        onImportAfterSave;

    /** Trackpad and wheel: Cmd + vertical zooms around the pointer, horizontal (or
        Shift + vertical) scrolls the timeline. Returns false for plain vertical
        movement, which scrolls the tracks instead. */
    bool handleWheel(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
    {
        if (event.mods.isCommandDown())
        {
            viewport.zoomAround(std::pow(2.0, wheel.deltaY * 2.0), event.position.x);
        }
        else if (std::abs(wheel.deltaX) > std::abs(wheel.deltaY) || event.mods.isShiftDown())
        {
            const float delta = std::abs(wheel.deltaX) > 0.0f ? wheel.deltaX : wheel.deltaY;
            viewport.scrollByPixels(-delta * 400.0);
        }
        else
        {
            return false;
        }

        viewChanged();
        return true;
    }

    void handleMagnify(const juce::MouseEvent& event, float scaleFactor)
    {
        viewport.zoomAround(scaleFactor, event.position.x);
        viewChanged();
    }

    void viewChanged()
    {
        if (onViewChanged)
            onViewChanged();
    }

    /** Where position snaps to, as set in the project, at this zoom. */
    [[nodiscard]] model::Ticks snap(model::Ticks position, const juce::ModifierKeys& mods) const
    {
        return session.makeSnapper(viewport.getTicksPerPixel(), mods.isCommandDown())(position);
    }
};

} // namespace daw::ui::desktop
