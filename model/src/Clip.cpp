#include "daw/model/Clip.h"

#include "Identifiers.h"

#include <algorithm>

namespace daw::model
{

Clip::Clip(juce::ValueTree clipState)
    : state(std::move(clipState))
{
    jassert(state.hasType(ids::clip));
}

ObjectId Clip::getId() const
{
    return static_cast<ObjectId>(state[ids::id]);
}

bool Clip::isMidi() const
{
    return state[ids::kind].toString() == "midi";
}

juce::String Clip::getName() const
{
    return state[ids::name].toString();
}

void Clip::setName(const juce::String& name, juce::UndoManager* undoManager)
{
    state.setProperty(ids::name, name, undoManager);
}

juce::File Clip::getAudioFile() const
{
    const auto path = state[ids::audioFile].toString();
    return path.isEmpty() ? juce::File() : juce::File(path);
}

void Clip::setAudioFile(const juce::File& file, juce::UndoManager* undoManager)
{
    state.setProperty(ids::audioFile, file.getFullPathName(), undoManager);
}

ClipBounds Clip::getBounds() const
{
    return {getPosition(), getOffset(), getLength()};
}

Ticks Clip::getPosition() const
{
    return static_cast<Ticks>(state[ids::position]);
}

Ticks Clip::getOffset() const
{
    return static_cast<Ticks>(state[ids::offset]);
}

std::optional<Ticks> Clip::getLength() const
{
    if (!state.hasProperty(ids::length))
        return std::nullopt;

    return static_cast<Ticks>(state[ids::length]);
}

std::optional<Ticks> Clip::getEnd() const
{
    if (const auto length = getLength())
        return getPosition() + *length;

    return std::nullopt;
}

void Clip::setBounds(const ClipBounds& bounds, juce::UndoManager* undoManager)
{
    state.setProperty(ids::position, std::max(Ticks{0}, bounds.position), undoManager);
    state.setProperty(ids::offset, std::max(Ticks{0}, bounds.offset), undoManager);

    if (bounds.length)
        state.setProperty(ids::length, std::max(minimumLength, *bounds.length), undoManager);
    else
        state.removeProperty(ids::length, undoManager);
}

void Clip::setPosition(Ticks position, juce::UndoManager* undoManager)
{
    state.setProperty(ids::position, std::max(Ticks{0}, position), undoManager);
}

double Clip::getGain() const
{
    return state.hasProperty(ids::gain) ? static_cast<double>(state[ids::gain]) : 1.0;
}

void Clip::setGain(double gain, juce::UndoManager* undoManager)
{
    state.setProperty(ids::gain, std::clamp(gain, 0.0, maximumGain), undoManager);
}

Ticks Clip::getFadeIn() const
{
    return static_cast<Ticks>(state.getProperty(ids::fadeIn, juce::int64{0}));
}

double Clip::getStretch() const
{
    return static_cast<double>(state.getProperty(ids::stretch, 1.0));
}

void Clip::setStretch(double stretch, juce::UndoManager* undoManager)
{
    if (!std::isfinite(stretch))
        return;
    stretch = std::clamp(stretch, minimumStretch, maximumStretch);
    if (juce::exactlyEqual(stretch, 1.0))
        state.removeProperty(ids::stretch, undoManager);
    else
        state.setProperty(ids::stretch, stretch, undoManager);
}

Ticks Clip::getFadeOut() const
{
    return static_cast<Ticks>(state.getProperty(ids::fadeOut, juce::int64{0}));
}

void Clip::setFadeIn(Ticks length, juce::UndoManager* undoManager)
{
    state.setProperty(ids::fadeIn, std::max(Ticks{0}, length), undoManager);
}

void Clip::setFadeOut(Ticks length, juce::UndoManager* undoManager)
{
    state.setProperty(ids::fadeOut, std::max(Ticks{0}, length), undoManager);
}

std::optional<ClipTakes> Clip::getTakes() const
{
    ClipTakes result;
    for (const auto& start : juce::StringArray::fromTokens(state.getProperty(ids::takes).toString(), ",", {}))
        result.starts.push_back(std::max(Ticks{0}, static_cast<Ticks>(start.getLargeIntValue())));
    if (result.starts.size() < 2)
        return std::nullopt;
    result.active = std::clamp(static_cast<int>(state.getProperty(ids::take, 0)), 0,
                               static_cast<int>(result.starts.size()) - 1);
    return result;
}

void Clip::setTakes(const ClipTakes& takes, juce::UndoManager* undoManager)
{
    if (takes.starts.size() < 2)
    {
        state.removeProperty(ids::takes, undoManager);
        state.removeProperty(ids::take, undoManager);
        return;
    }
    juce::StringArray starts;
    for (const auto start : takes.starts)
        starts.add(juce::String(start));
    state.setProperty(ids::takes, starts.joinIntoString(","), undoManager);
    state.setProperty(ids::take, std::clamp(takes.active, 0, starts.size() - 1), undoManager);
}

bool Clip::selectTake(int index, juce::UndoManager* undoManager)
{
    const auto takes = getTakes();
    if (!takes || index < 0 || index >= static_cast<int>(takes->starts.size()) || index == takes->active)
        return false;
    const auto moved = takes->starts[static_cast<std::size_t>(index)]
                       - takes->starts[static_cast<std::size_t>(takes->active)];
    auto bounds = getBounds();
    bounds.offset += moved;
    // Extended to before where the other take begins in the file: the clip starts where
    // that one does, so that what plays stays in time.
    if (bounds.offset < 0)
    {
        const auto short_ = -bounds.offset;
        bounds.offset = 0;
        bounds.position += short_;
        if (bounds.length)
        {
            if (*bounds.length <= short_)
                return false;
            bounds.length = *bounds.length - short_;
        }
    }
    setBounds(bounds, undoManager);
    state.setProperty(ids::take, index, undoManager);
    return true;
}

void Clip::resolveLength(Ticks fileLength)
{
    if (state.hasProperty(ids::length))
        return;

    state.setProperty(ids::length, std::max(minimumLength, fileLength - getOffset()), nullptr);
}

} // namespace daw::model
