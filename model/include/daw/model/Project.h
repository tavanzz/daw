#pragma once

#include "daw/model/Bus.h"
#include "daw/model/Grid.h"
#include "daw/model/TempoMap.h"
#include "daw/model/Track.h"

#include <juce_data_structures/juce_data_structures.h>

#include <optional>

namespace daw::model
{

/** Where a clip is: its track and its index on that track. */
struct ClipLocation
{
    int trackIndex = -1;
    int clipIndex = -1;
};

/**
    Everything a project file stores: tempo and metre, loop region, snap settings,
    master volume, recording settings and the tracks with their clips.

    The state is a juce::ValueTree, so changes can be undone (pass an UndoManager)
    and watched (ValueTree::Listener). What is undoable is decided here, by which
    setters take an UndoManager: loop on/off, snap, grid, arming and the recording
    settings are switches the user flips while working, saved with the project but
    not part of its undo history.

    Message thread only; the engine never sees the model directly.
*/
class Project
{
public:
    static constexpr double defaultMetronomeVolume = 0.5; // -6 dB
    static constexpr int maximumCountInBars = 2;
    static constexpr int defaultRecordingBitsPerSample = 24;

    /** An empty project: no tracks or buses, 120 BPM in 4/4, loop off over the whole project,
        snap on with the automatic grid, master at 0 dB; metronome, count-in (one
        bar) and punch off; recordings in 24-bit. */
    Project();

    /** Wraps existing project state, as built by ProjectFile (or a copy of one). */
    explicit Project(juce::ValueTree projectState);

    // Tracks
    [[nodiscard]] int getNumTracks() const;
    [[nodiscard]] Track getTrack(int index) const;
    [[nodiscard]] int indexOfTrack(ObjectId trackId) const; ///< -1 if there is none
    /** An audio track at the end: 0 dB in the centre, input 1, monitoring auto. */
    Track addTrack(const juce::String& name, juce::UndoManager* undoManager = nullptr);

    /** A track of either kind at the end. A MIDI track hears every MIDI input on
        every channel, has its notes on channel 1, monitoring auto and no instrument. */
    Track addTrack(const juce::String& name, TrackKind kind,
                   juce::UndoManager* undoManager = nullptr);
    void removeTrack(int index, juce::UndoManager* undoManager = nullptr);

    /** Track mute and solo together: a track is heard if it is not muted and either
        no track is soloed or it is soloed itself. */
    [[nodiscard]] bool isAnyTrackSoloed() const;
    [[nodiscard]] bool isTrackAudible(int index) const;

    // Clips
    [[nodiscard]] std::optional<ClipLocation> findClip(ObjectId clipId) const;

    /** Puts a clip at a new position on a track (the same one or another), on top
        of the clips there. Keeps its id. */
    void moveClip(ObjectId clipId, int toTrackIndex, Ticks newPosition,
                  juce::UndoManager* undoManager = nullptr);
    void removeClip(ObjectId clipId, juce::UndoManager* undoManager = nullptr);

    /** Where the last clip ends (0 if there are none). Clips of unknown length count
        up to their start. */
    [[nodiscard]] Ticks getEnd() const;

    // Tempo and metre
    [[nodiscard]] TempoMap getTempoMap() const;
    void setTempo(double quarterNotesPerMinute, juce::UndoManager* undoManager = nullptr);
    /** Invalid time signatures are ignored. */
    void setTimeSignature(TimeSignature timeSignature, juce::UndoManager* undoManager = nullptr);

    // Loop
    [[nodiscard]] bool isLoopEnabled() const;
    void setLoopEnabled(bool shouldLoop);

    /** The loop region [start, end). An empty region (start == end) loops the whole
        project, from 0 to getEnd(). */
    [[nodiscard]] Ticks getLoopStart() const;
    [[nodiscard]] Ticks getLoopEnd() const;
    /** Swapped if end < start; negative times become 0. */
    void setLoopRange(Ticks start, Ticks end, juce::UndoManager* undoManager = nullptr);

    // Snap
    [[nodiscard]] bool isSnapEnabled() const;
    void setSnapEnabled(bool shouldSnap);
    [[nodiscard]] GridDivision getGridDivision() const;
    void setGridDivision(GridDivision division);

    // Aux buses
    [[nodiscard]] int getNumBuses() const;
    [[nodiscard]] Bus getBus(int index) const;
    [[nodiscard]] int indexOfBus(ObjectId busId) const; ///< -1 if there is none
    /** At the end, at 0 dB in the centre, with no effects. */
    Bus addBus(const juce::String& name, juce::UndoManager* undoManager = nullptr);
    /** A group bus: see Bus::isGroup(). */
    Bus addGroup(const juce::String& name, juce::UndoManager* undoManager = nullptr);
    /** Also removes every send to it (and their automation) and takes its tracks back to
        the master. */
    void removeBus(int index, juce::UndoManager* undoManager = nullptr);

    // Master bus
    [[nodiscard]] double getMasterVolume() const; ///< linear gain, as Track::getVolume()
    void setMasterVolume(double gain, juce::UndoManager* undoManager = nullptr);
    /** After the master fader. */
    [[nodiscard]] EffectList getMasterEffects() const;
    /** Of the master volume and the master's effects. */
    [[nodiscard]] Automation getMasterAutomation() const;

    // Recording (none of it undoable)
    [[nodiscard]] bool isMetronomeEnabled() const;
    void setMetronomeEnabled(bool shouldClick);
    [[nodiscard]] double getMetronomeVolume() const; ///< linear gain, 0 to 1
    void setMetronomeVolume(double gain);

    [[nodiscard]] bool isCountInEnabled() const;
    void setCountInEnabled(bool shouldCountIn);
    [[nodiscard]] int getCountInBars() const; ///< 1 to maximumCountInBars
    void setCountInBars(int bars);

    /** With punch on, recording happens only inside the loop region. */
    [[nodiscard]] bool isPunchEnabled() const;
    void setPunchEnabled(bool shouldPunch);

    /** 16 or 24 (integer) or 32 (floating point); other values are ignored. */
    [[nodiscard]] int getRecordingBitsPerSample() const;
    void setRecordingBitsPerSample(int bitsPerSample);

    /** Same settings, tracks and clips, in the same order. */
    [[nodiscard]] bool isEquivalentTo(const Project& other) const;

    [[nodiscard]] juce::ValueTree& getState() noexcept { return state; }
    [[nodiscard]] const juce::ValueTree& getState() const noexcept { return state; }

private:
    juce::ValueTree state;
};

} // namespace daw::model
