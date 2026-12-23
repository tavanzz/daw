#pragma once

#include "daw/model/TimelineTime.h"

#include <juce_data_structures/juce_data_structures.h>

#include <optional>

namespace daw::model
{

/** Identifies a track or a clip within its project; never 0. */
using ObjectId = juce::int64;

/** Where a clip sits on the timeline and which part of its file it plays. */
struct ClipBounds
{
    Ticks position = 0; ///< timeline position of the clip's first sample
    Ticks offset = 0;   ///< how far into the file the clip starts
    /** How much of the file it plays; empty means "up to the end of the file", for
        clips whose file has not been read yet (see Clip::resolveLength()). */
    std::optional<Ticks> length;

    bool operator==(const ClipBounds&) const = default;
};

/**
    A part of an audio file placed on a track's timeline, or (isMidi()) a MIDI clip:
    notes and controller events (see MidiClip), shown from its offset into them for
    its length. A MIDI clip always knows its length and has a name of its own.

    A lightweight handle onto part of a Project's state: copies refer to the same
    clip, and changes go straight into the project. Changes that take an
    UndoManager are undoable when one is passed.
*/
class Clip
{
public:
    /** The shortest clip that can be made by editing. */
    static constexpr Ticks minimumLength = 1;
    /** The most a clip's gain can be: +24 dB, linear. */
    static constexpr double maximumGain = 15.848931924611133;

    explicit Clip(juce::ValueTree clipState);

    [[nodiscard]] ObjectId getId() const;

    /** A MIDI clip (on a MIDI track) rather than a part of an audio file. */
    [[nodiscard]] bool isMidi() const;

    /** A MIDI clip's name (audio clips are named after their file). */
    [[nodiscard]] juce::String getName() const;
    void setName(const juce::String& name, juce::UndoManager* undoManager = nullptr);

    /** The audio file, as an absolute path (project files store it relative to the
        project when they can). */
    [[nodiscard]] juce::File getAudioFile() const;
    void setAudioFile(const juce::File& file, juce::UndoManager* undoManager = nullptr);

    [[nodiscard]] ClipBounds getBounds() const;
    [[nodiscard]] Ticks getPosition() const;
    [[nodiscard]] Ticks getOffset() const;
    [[nodiscard]] std::optional<Ticks> getLength() const;

    /** position + length, or empty while the length is unknown. */
    [[nodiscard]] std::optional<Ticks> getEnd() const;

    /** Position and offset are clamped to 0 or more, a length to minimumLength or more. */
    void setBounds(const ClipBounds& bounds, juce::UndoManager* undoManager = nullptr);
    void setPosition(Ticks position, juce::UndoManager* undoManager = nullptr);

    /** An audio clip's own level, linear: 0 (silence) to maximumGain; 1 is as the file. */
    [[nodiscard]] double getGain() const;
    void setGain(double gain, juce::UndoManager* undoManager = nullptr);

    /** How long an audio clip fades in from its start and out to its end (0: not at
        all). Where a clip is shorter than its fades, they are cut down when played. */
    [[nodiscard]] Ticks getFadeIn() const;
    [[nodiscard]] Ticks getFadeOut() const;
    void setFadeIn(Ticks length, juce::UndoManager* undoManager = nullptr);
    void setFadeOut(Ticks length, juce::UndoManager* undoManager = nullptr);

    /** Fills in an unknown length once the file has been read: what is left of the
        file after the offset. Not an edit, so never undoable; does nothing if the
        length is already known. */
    void resolveLength(Ticks fileLength);

    [[nodiscard]] const juce::ValueTree& getState() const noexcept { return state; }

private:
    juce::ValueTree state;
};

} // namespace daw::model
