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

void Clip::resolveLength(Ticks fileLength)
{
    if (state.hasProperty(ids::length))
        return;

    state.setProperty(ids::length, std::max(minimumLength, fileLength - getOffset()), nullptr);
}

} // namespace daw::model
