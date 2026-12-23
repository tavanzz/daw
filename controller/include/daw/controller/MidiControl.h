#pragma once

#include "daw/controller/Session.h"
#include "daw/engine/io/AudioDeviceHost.h"

#include <functional>
#include <optional>
#include <vector>

namespace daw::controller
{

enum class TransportAction : std::uint8_t
{
    play,
    stop,
    record,
    loop
};

/** What a MIDI controller can be assigned to. It names no object of one project, so
    that assignments, kept for the computer, mean something in every project. */
struct MidiTarget
{
    enum class Kind : std::uint8_t
    {
        play,
        stop,
        record,
        loop,
        masterVolume,
        trackVolume, ///< of the track at position track
        trackPan,
        parameter ///< of an effect or instrument kind
    };

    Kind kind = Kind::play;
    int track = 0;          ///< from 0, the first
    juce::String effect;    ///< a built-in effect's type, or "plugin:<format>:<id>"
    juce::String parameter; ///< the parameter's id
    juce::String effectName{};    ///< for the list; not what makes two targets the same
    juce::String parameterName{}; ///< likewise

    bool operator==(const MidiTarget& other) const
    {
        return kind == other.kind && track == other.track && effect == other.effect &&
               parameter == other.parameter;
    }

    /** For the user: "Track 3 volume", "compressor: threshold". */
    [[nodiscard]] juce::String describe() const;
};

struct MidiAssignment
{
    int channel = 0; ///< 0..15
    int number = 0;  ///< the controller, 0..119
    MidiTarget target;
};

/**
    The knobs and buttons of MIDI controllers on the controls of the session and on the
    transport: the assignments, learning them, and applying what the controller sends.

    - Learning: move a control on screen (or choose a transport action), then the knob.
      Learning stays on, for the next one.
    - A knob takes over a control only once it passes its value (pickup), so nothing
      jumps; a switch follows at once. A button acts when it goes past the middle.
    - A parameter's assignment moves the effect of its kind whose editor was used last
      (Session::setFocusedEffect()), else the first in the project.

    Message thread only.
*/
class MidiControl
{
public:
    explicit MidiControl(Session& sessionToControl) : session(sessionToControl) {}

    [[nodiscard]] const std::vector<MidiAssignment>& getAssignments() const noexcept { return assignments; }
    /** Replaces what the controller or the target had. */
    void assign(int channel, int number, const MidiTarget& target);
    void remove(int index);
    /** The controllers assigned: they must not reach the tracks. */
    [[nodiscard]] engine::io::ControllerSet getAssignedControllers() const;
    /** For the user settings; reading leaves out what it cannot understand. */
    [[nodiscard]] juce::var toJson() const;
    void readJson(const juce::var& json);

    void setLearning(bool shouldLearn);
    [[nodiscard]] bool isLearning() const noexcept { return learning; }
    /** What the next knob or button moved gets, while learning. */
    [[nodiscard]] const std::optional<MidiTarget>& getChosen() const noexcept { return chosen; }
    void chooseTransport(TransportAction action);
    /** While learning, takes the control last moved on screen (call regularly). */
    void update();

    /** A controller message: learns or applies it. Returns the transport action a button
        asks for. */
    std::optional<TransportAction> handle(const engine::io::ControlChange& change);

    /** After assignments change. */
    std::function<void()> onAssignmentsChanged;

private:
    struct Pickup
    {
        bool engaged = false;
        double last = -1.0; ///< the knob's last value; -1: none yet
        double set = 0.0;   ///< what it set last
    };
    struct Resolved
    {
        ChainOwner owner;
        model::AutomationTarget target;
        bool isSwitch = false;
    };

    [[nodiscard]] std::optional<Resolved> resolve(const MidiTarget& target) const;
    [[nodiscard]] std::optional<MidiTarget> targetOf(const Session::MovedControl& moved) const;
    [[nodiscard]] juce::String kindOf(const model::Effect& effect) const;
    void changed();

    Session& session;
    std::vector<MidiAssignment> assignments;
    std::vector<Pickup> pickups; // one per assignment
    std::optional<MidiTarget> chosen;
    bool learning = false;
};

} // namespace daw::controller
