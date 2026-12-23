#include "daw/controller/MidiControl.h"

#include "daw/controller/PluginCatalogue.h"

#include <algorithm>
#include <cmath>

namespace daw::controller
{

namespace
{

constexpr int firstModeController = 120; // 120 to 127 are channel mode messages
constexpr double pickupDistance = 2.0 / 127.0;

struct KindName
{
    MidiTarget::Kind kind;
    const char* name;
};

constexpr KindName kindNames[] = {
    {MidiTarget::Kind::play, "play"},
    {MidiTarget::Kind::stop, "stop"},
    {MidiTarget::Kind::record, "record"},
    {MidiTarget::Kind::loop, "loop"},
    {MidiTarget::Kind::masterVolume, "masterVolume"},
    {MidiTarget::Kind::trackVolume, "trackVolume"},
    {MidiTarget::Kind::trackPan, "trackPan"},
    {MidiTarget::Kind::parameter, "parameter"},
};

std::optional<TransportAction> transportOf(MidiTarget::Kind kind)
{
    switch (kind)
    {
    case MidiTarget::Kind::play:
        return TransportAction::play;
    case MidiTarget::Kind::stop:
        return TransportAction::stop;
    case MidiTarget::Kind::record:
        return TransportAction::record;
    case MidiTarget::Kind::loop:
        return TransportAction::loop;
    case MidiTarget::Kind::masterVolume:
    case MidiTarget::Kind::trackVolume:
    case MidiTarget::Kind::trackPan:
    case MidiTarget::Kind::parameter:
        break;
    }
    return std::nullopt;
}

} // namespace

juce::String MidiTarget::describe() const
{
    switch (kind)
    {
    case Kind::play:
        return "Play";
    case Kind::stop:
        return "Stop";
    case Kind::record:
        return "Record";
    case Kind::loop:
        return "Loop";
    case Kind::masterVolume:
        return "Master volume";
    case Kind::trackVolume:
        return "Track " + juce::String(track + 1) + " volume";
    case Kind::trackPan:
        return "Track " + juce::String(track + 1) + " pan";
    case Kind::parameter:
        break;
    }
    return (effectName.isNotEmpty() ? effectName : effect) + ": " +
           (parameterName.isNotEmpty() ? parameterName : parameter);
}

void MidiControl::assign(int channel, int number, const MidiTarget& target)
{
    if (channel < 0 || channel > 15 || number < 0 || number >= firstModeController)
        return;
    for (auto i = assignments.size(); i-- > 0;)
        if ((assignments[i].channel == channel && assignments[i].number == number)
            || assignments[i].target == target)
        {
            assignments.erase(assignments.begin() + static_cast<std::ptrdiff_t>(i));
            pickups.erase(pickups.begin() + static_cast<std::ptrdiff_t>(i));
        }
    assignments.push_back({channel, number, target});
    pickups.push_back({});
    changed();
}

void MidiControl::remove(int index)
{
    if (index < 0 || index >= static_cast<int>(assignments.size()))
        return;
    assignments.erase(assignments.begin() + index);
    pickups.erase(pickups.begin() + index);
    changed();
}

engine::io::ControllerSet MidiControl::getAssignedControllers() const
{
    engine::io::ControllerSet set;
    for (const auto& assignment : assignments)
        set.set(static_cast<std::size_t>(assignment.channel * 128 + assignment.number));
    return set;
}

juce::var MidiControl::toJson() const
{
    juce::Array<juce::var> list;
    for (const auto& [channel, number, target] : assignments)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty("channel", channel);
        object->setProperty("controller", number);
        for (const auto& name : kindNames)
            if (name.kind == target.kind)
                object->setProperty("target", name.name);
        if (target.kind == MidiTarget::Kind::trackVolume || target.kind == MidiTarget::Kind::trackPan)
            object->setProperty("track", target.track);
        if (target.kind == MidiTarget::Kind::parameter)
        {
            object->setProperty("effect", target.effect);
            object->setProperty("parameter", target.parameter);
            object->setProperty("effectName", target.effectName);
            object->setProperty("parameterName", target.parameterName);
        }
        list.add(juce::var(object));
    }
    return list;
}

void MidiControl::readJson(const juce::var& json)
{
    assignments.clear();
    pickups.clear();
    if (const auto* list = json.getArray())
        for (const auto& entry : *list)
        {
            const auto text = entry["target"].toString();
            const auto found = std::find_if(std::begin(kindNames), std::end(kindNames),
                                            [&text](const KindName& name) { return text == name.name; });
            if (found == std::end(kindNames) || !entry["channel"].isInt() || !entry["controller"].isInt())
                continue;
            MidiTarget target{found->kind, std::max(0, static_cast<int>(entry["track"])),
                              entry["effect"].toString(), entry["parameter"].toString(),
                              entry["effectName"].toString(), entry["parameterName"].toString()};
            assign(entry["channel"], entry["controller"], target);
        }
    changed();
}

void MidiControl::setLearning(bool shouldLearn)
{
    learning = shouldLearn;
    chosen.reset();
    [[maybe_unused]] const auto before = session.takeMovedControl(); // only what moves from now on
}

void MidiControl::chooseTransport(TransportAction action)
{
    if (!learning)
        return;
    constexpr MidiTarget::Kind kinds[] = {MidiTarget::Kind::play, MidiTarget::Kind::stop,
                                          MidiTarget::Kind::record, MidiTarget::Kind::loop};
    chosen = MidiTarget{kinds[static_cast<std::size_t>(action)], 0, {}, {}};
}

void MidiControl::update()
{
    if (const auto moved = session.takeMovedControl(); moved && learning)
        if (const auto target = targetOf(*moved))
            chosen = target;
}

std::optional<TransportAction> MidiControl::handle(const engine::io::ControlChange& change)
{
    if (change.number >= firstModeController)
        return std::nullopt;

    if (learning)
    {
        update();
        if (chosen)
        {
            assign(change.channel, change.number, *chosen);
            chosen.reset();
        }
        return std::nullopt;
    }

    for (std::size_t i = 0; i < assignments.size(); ++i)
    {
        const auto& assignment = assignments[i];
        if (assignment.channel != change.channel || assignment.number != change.number)
            continue;

        auto& pickup = pickups[i];
        const double value = change.value / 127.0;
        const double last = pickup.last;
        pickup.last = value;

        if (const auto action = transportOf(assignment.target.kind))
            return value >= 0.5 && last < 0.5 ? action : std::nullopt;

        const auto found = resolve(assignment.target);
        if (!found)
            return std::nullopt;
        const auto current = session.getControlValue(found->owner, found->target);
        if (!current)
            return std::nullopt;

        if (!found->isSwitch)
        {
            // Moved from elsewhere since: the knob has to catch it again.
            if (pickup.engaged && std::abs(*current - pickup.set) > pickupDistance)
                pickup.engaged = false;
            const bool passes = last >= 0.0 && (last - *current) * (value - *current) <= 0.0;
            if (!pickup.engaged && !passes && std::abs(value - *current) > pickupDistance)
                return std::nullopt;
        }
        if (!session.setControl(found->owner, found->target, value))
            return std::nullopt; // held: the knob has to catch it once it can move
        pickup.engaged = true;
        pickup.set = session.getControlValue(found->owner, found->target).value_or(value);
        return std::nullopt;
    }
    return std::nullopt;
}

juce::String MidiControl::kindOf(const model::Effect& effect) const
{
    if (effect.getType() != model::pluginEffectType)
        return effect.getType();
    const auto plugin = effect.getPlugin().value_or(model::PluginReference{});
    return "plugin:" + PluginKey{plugin.format, plugin.uniqueId}.toString();
}

std::optional<MidiControl::Resolved> MidiControl::resolve(const MidiTarget& target) const
{
    const auto& project = session.getProject();
    switch (target.kind)
    {
    case MidiTarget::Kind::masterVolume:
        return Resolved{ChainOwner::master(), model::AutomationTarget::volume(), false};
    case MidiTarget::Kind::trackVolume:
    case MidiTarget::Kind::trackPan:
        if (target.track >= project.getNumTracks())
            return std::nullopt;
        return Resolved{ChainOwner::track(project.getTrack(target.track).getId()),
                        target.kind == MidiTarget::Kind::trackPan ? model::AutomationTarget::pan()
                                                                  : model::AutomationTarget::volume(),
                        false};
    case MidiTarget::Kind::parameter:
        break;
    case MidiTarget::Kind::play:
    case MidiTarget::Kind::stop:
    case MidiTarget::Kind::record:
    case MidiTarget::Kind::loop:
        return std::nullopt;
    }

    // The effect used last if it is of the kind, else the first of the kind.
    std::optional<model::ObjectId> found;
    const auto consider = [&](const model::Effect& effect) {
        if (kindOf(effect) != target.effect)
            return;
        if (!found || effect.getId() == session.getFocusedEffect())
            found = effect.getId();
    };
    const auto considerAll = [&consider](const model::EffectList& effects) {
        for (int e = 0; e < effects.getNumEffects(); ++e)
            consider(effects.getEffect(e));
    };
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        if (const auto instrument = track.isMidi() ? track.getInstrument() : std::nullopt)
            consider(*instrument);
        considerAll(track.getEffects());
    }
    for (int b = 0; b < project.getNumBuses(); ++b)
        considerAll(project.getBus(b).getEffects());
    considerAll(project.getMasterEffects());

    if (!found)
        return std::nullopt;
    const auto location = session.findEffect(*found);
    const auto instance = session.getEffectInstance(*found);
    if (!location || instance == nullptr)
        return std::nullopt;
    const auto& description = instance->getDescription();
    const int index = description.indexOf(target.parameter);
    if (index < 0)
        return std::nullopt;
    const auto& info = description.parameters[static_cast<std::size_t>(index)];
    return Resolved{location->owner, model::AutomationTarget::effectParameter(*found, target.parameter),
                    !info.choices.isEmpty()};
}

std::optional<MidiTarget> MidiControl::targetOf(const Session::MovedControl& moved) const
{
    const auto& project = session.getProject();
    const auto& [owner, control] = moved;
    if (control.kind == model::AutomationTarget::Kind::effectParameter)
    {
        const auto effect = session.getEffect(control.object);
        if (!effect)
            return std::nullopt;
        MidiTarget target{MidiTarget::Kind::parameter, 0, kindOf(*effect), control.parameter};
        if (const auto instance = session.getEffectInstance(control.object))
        {
            const auto& description = instance->getDescription();
            target.effectName = description.name;
            if (const int index = description.indexOf(control.parameter); index >= 0)
                target.parameterName = description.parameters[static_cast<std::size_t>(index)].name;
        }
        return target;
    }
    if (control.kind == model::AutomationTarget::Kind::sendLevel)
        return std::nullopt; // not assignable
    if (owner.kind == ChainOwner::Kind::master)
        return MidiTarget{MidiTarget::Kind::masterVolume, 0, {}, {}};
    if (owner.kind != ChainOwner::Kind::track)
        return std::nullopt;
    const int track = project.indexOfTrack(owner.id);
    if (track < 0)
        return std::nullopt;
    return MidiTarget{control.kind == model::AutomationTarget::Kind::pan ? MidiTarget::Kind::trackPan
                                                                        : MidiTarget::Kind::trackVolume,
                      track, {}, {}};
}

void MidiControl::changed()
{
    if (onAssignmentsChanged)
        onAssignmentsChanged();
}

} // namespace daw::controller
