#pragma once

#include "daw/engine/AudioSource.h"
#include "daw/engine/AutomationCurve.h"
#include "daw/engine/BeatGrid.h"
#include "daw/engine/dsp/PeakLevelMeter.h"
#include "daw/engine/fx/EffectInstance.h"
#include "daw/engine/midi/LiveInput.h"
#include "daw/engine/midi/MidiEvent.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace daw::engine
{

/** A stretch of a clip that is heard, in samples at the arrangement's rate. */
struct ClipSegment
{
    const AudioSource* source = nullptr;
    juce::int64 start = 0;       ///< timeline position of the first sample
    juce::int64 end = 0;         ///< timeline position just after the last sample
    juce::int64 sourceStart = 0; ///< the source sample played at start
    int fadeInLength = 0;        ///< samples fading in from start (on cut edges only)
    int fadeOutLength = 0;       ///< samples fading out before end (on cut edges only)

    // The clip's own gain and fades. The fades are measured from the clip's edges,
    // which a segment may not reach (another clip covers them).
    float gain = 1.0f;
    juce::int64 clipStart = 0;   ///< where the fade in starts
    juce::int64 clipFadeIn = 0;  ///< its length in samples
    juce::int64 clipEnd = 0;     ///< where the fade out ends
    juce::int64 clipFadeOut = 0; ///< its length in samples
    bool equalPowerIn = false;   ///< the fade in crossfades from what is below: constant power
    bool equalPowerOut = false;  ///< and the fade out into it

    // A piece heard below a crossfading clip (ArrangementTrack::underneath) also follows
    // that clip's fade, turned over: cos where the clip's own gain is sin.
    juce::int64 underStart = 0;  ///< where the fade above starts (or ends, if underFadesIn)
    juce::int64 underLength = 0; ///< its length in samples; 0 for an ordinary segment
    bool underFadesIn = false;   ///< under a fade out: this comes up as that one goes

    bool operator==(const ClipSegment&) const = default;
};

/** A note a MIDI track plays, in samples at the arrangement's rate: what the
    builder made of a clip's note (cut at the clip's end, covered by other clips). */
struct ArrangementNote
{
    juce::int64 start = 0; ///< the sample of its note-on
    juce::int64 end = 0;   ///< the sample of its note-off, after start
    std::uint8_t key = 60;
    std::uint8_t channel = 0;
    float velocity = 0.8f; ///< above 0, at most 1

    /** The same note in the next arrangement has the same identity (and start): a
        note sounding while the arrangement changes goes on if it is still there.
        0 for none. */
    std::uint64_t identity = 0;

    bool operator==(const ArrangementNote&) const = default;
};

/** Where a controller's value changes: from position on it is value. */
struct ControllerStep
{
    juce::int64 position = 0;
    float value = 0.0f;

    bool operator==(const ControllerStep&) const = default;
};

/** One controller of a MIDI track over the timeline, as steps (sorted by position;
    before the first step it is at midi::restValue()). */
struct ControllerLane
{
    midi::EventType type = midi::EventType::controller; ///< controller, pitch bend or pressure
    std::uint8_t number = 0;  ///< the controller's number (controllers only)
    std::uint8_t channel = 0;
    std::vector<ControllerStep> steps;

    /** The value at position: the last step at or before it. */
    [[nodiscard]] float valueAt(juce::int64 position) const noexcept;

    /** The value just before position: the last step before it. */
    [[nodiscard]] float valueBefore(juce::int64 position) const noexcept;

    bool operator==(const ControllerLane&) const = default;
};

/** When a track plays its input instead of its clips (see model::MonitoringMode). */
enum class InputMonitoring : std::uint8_t
{
    off,
    automatic, ///< while armed and stopped, during the count-in and while recording
    on
};

/** One effect of a chain, as an arrangement plays it. */
struct ChainSlot
{
    /** The effect. One instance per effect, shared by every arrangement that plays
        it, so that its state (tails, envelopes) goes on when the arrangement
        changes; never in two places of one arrangement. */
    std::shared_ptr<fx::EffectInstance> instance;

    std::vector<float> parameters; ///< normalised values set by the user, one per parameter
    bool enabled = true;           ///< false: bypassed, or fading out before it is removed
    std::uint32_t revival = 0;     ///< see fx::SlotSettings
    juce::int64 sidechain = 0;     ///< the id of the track that keys it, or 0

    /** Per parameter, its automation (normalised values) or null; may be shorter
        than the parameter list. */
    std::vector<std::shared_ptr<const AutomationCurve>> automation;

    /** The samples it plays, one per EffectDescription::sampleSlots (null where none
        is loaded), kept alive by the arrangement; and the same as plain pointers. */
    std::vector<std::shared_ptr<const Sample>> samples;
    std::vector<const Sample*> samplePointers;
};

/** A fader and pan that automation may move: the arrangement's fixed gains apply
    unless a curve is given (positions on the fader, dsp::faderGain(); pan from 0
    hard left to 1 hard right). Curves are only given where the result is heard. */
struct GainAutomation
{
    float volume = 1.0f; ///< linear gain, used while only the pan is automated
    float pan = 0.0f;    ///< -1 to 1, used while only the volume is automated
    std::shared_ptr<const AutomationCurve> volumeCurve;
    std::shared_ptr<const AutomationCurve> panCurve;

    [[nodiscard]] bool isActive() const noexcept
    {
        return volumeCurve != nullptr || panCurve != nullptr;
    }
};

/** Effects in series, processed in order. */
struct EffectChain
{
    std::vector<ChainSlot> slots;

    [[nodiscard]] bool isEmpty() const noexcept { return slots.empty(); }

    /** How many samples the chain delays its audio: the sum of its effects'
        latencies, bypassed ones included (bypassing never moves audio in time). */
    [[nodiscard]] int getLatency() const noexcept;
};

/** A track's send to an aux bus. */
struct ArrangementSend
{
    /** Also how a grouped track reaches its group: a post-fader send at unity whose id
        is minus the track's (see outputSendId()), the track itself not going to the mix.
        Such a send fades in when it appears on a track that goes on playing. */
    [[nodiscard]] static juce::int64 outputSendId(juce::int64 trackId) noexcept { return -trackId; }
    juce::int64 id = 0;   ///< the model's send id: keeps its gain ramp going across arrangements
    juce::int64 bus = 0;  ///< the bus's id
    int busIndex = -1;    ///< where that bus is in Arrangement::buses (checked against bus)
    float gain = 1.0f;    ///< the send level, 0 when the track is not heard
    bool preFader = false; ///< after the inserts and before volume and pan, or after both

    /** The level's automation (positions on the fader), or null. */
    std::shared_ptr<const AutomationCurve> levelCurve;
};

/** An aux or group bus: the sum of the sends it gets, through its effects and its
    fader, into the master. */
struct ArrangementBus
{
    juce::int64 id = 0;
    float leftGain = 1.0f; ///< volume × pan law, 0 when muted
    float rightGain = 1.0f;
    GainAutomation automation;
    EffectChain inserts; ///< before its fader

    /** Measures the bus after its fader, for the UI; may be null. */
    std::shared_ptr<dsp::PeakLevelMeter> meter;
};

/** A track as the mixer sees it. */
struct ArrangementTrack
{
    juce::int64 id = 0;    ///< the model's track id: keeps gain ramps going across arrangements
    bool heard = true;     ///< false when muted, or another track is soloed: plays no previews
    float leftGain = 1.0f; ///< volume × pan law, 0 when the track is not heard
    float rightGain = 1.0f;
    GainAutomation automation;
    bool toMix = true; ///< false: heard only through its sends (in a group, or a bus stem)
    bool muted = false; ///< it or its group: as a sidechain key it is then silent
    std::vector<ClipSegment> segments; ///< sorted by start, never overlapping
    /** What is heard below crossfading clips, added to the segments. */
    std::vector<ClipSegment> underneath;

    /** Effects on the track, before its fader. */
    EffectChain inserts;

    /** Sends to aux buses, at most one per bus. */
    std::vector<ArrangementSend> sends;

    int inputChannel = -1;  ///< first device input channel; -1 for none
    int numInputChannels = 0; ///< 1 (heard on both sides) or 2
    InputMonitoring monitoring = InputMonitoring::off;
    bool armed = false;

    /** Measures the track after its fader, for the UI; may be null. */
    std::shared_ptr<dsp::PeakLevelMeter> meter;

    /** Summary of the segments (see Arrangement::layoutHash). */
    std::uint64_t layoutHash = 0;

    /** A MIDI track: plays notes and controllers through the instrument in the first
        slot of its inserts (it has no clips to read), and its live MIDI input when
        monitoring says so (on, or automatic while armed). */
    bool playsNotes = false;
    midi::InputFilter midiInput;
    std::vector<ArrangementNote> notes; ///< sorted by start
    std::vector<ControllerLane> controllers;
};

/**
    Everything the audio thread needs to play the project: an immutable snapshot,
    built on the message thread from the model and swapped in as a whole.

    Positions are samples at sampleRate. The arrangement owns (shares) every source
    its segments read, so they stay alive as long as it does; it is always destroyed
    off the audio thread.
*/
struct Arrangement
{
    double sampleRate = 0.0;
    std::vector<ArrangementTrack> tracks;
    std::vector<ArrangementBus> buses;
    float masterGain = 1.0f;

    /** The master volume's automation (positions on the fader), or null. */
    std::shared_ptr<const AutomationCurve> masterCurve;

    /** Effects on the mix, after the master fader (so a limiter there holds its
        ceiling whatever the fader does). */
    EffectChain masterInserts;

    /** The project's tempo and metre, for tempo-synced effects. */
    double tempo = 120.0; ///< quarter notes per minute
    int numerator = 4;
    int denominator = 4;

    juce::int64 length = 0;    ///< where the last clip ends
    juce::int64 loopStart = 0; ///< loop region [loopStart, loopEnd); empty = [0, length)
    juce::int64 loopEnd = 0;

    std::vector<std::shared_ptr<const AudioSource>> sources;

    /** Where the beats are, for the metronome and the count-in; may be null. */
    std::shared_ptr<const BeatGrid> beats;
    bool metronomeEnabled = false; ///< clicks while playing (the count-in always clicks)
    float metronomeGain = 0.5f;

    /** Summary of the segments of every track. Two arrangements with different
        hashes sound different even at equal gains: swapping them while playing
        needs a crossfade (of the tracks whose own hashes differ). Computed by
        updateLayoutHash(), with the tracks' own. */
    std::uint64_t layoutHash = 0;

    void updateLayoutHash() noexcept;

    /** Whether any track, bus or the master has effects. */
    [[nodiscard]] bool hasEffects() const noexcept;
};

/** Audio thread (or any). Whether every source the arrangement plays in
    [position, position + length) can deliver it now (streamed files may still be
    loading). */
[[nodiscard]] bool isArrangementReady(const Arrangement& arrangement, juce::int64 position,
                                      juce::int64 length) noexcept;

/** A clip placed on a track, in samples, before overlaps are resolved. */
struct ClipPlacement
{
    std::shared_ptr<const AudioSource> source; ///< null for a clip whose file is not loaded
    juce::int64 start = 0;
    juce::int64 end = 0;
    juce::int64 sourceStart = 0;
    float gain = 1.0f;
    juce::int64 fadeIn = 0;  ///< the clip's own fade from start, in samples
    juce::int64 fadeOut = 0; ///< and to end
};

/** Length of the fade on clip edges that cut into the audio. */
inline constexpr double clipEdgeFadeSeconds = 0.005;

/**
    Resolves overlaps between the clips of one track.

    clips are in stacking order, the last on top: a clip hides whatever it covers
    below it (a clip without a source hides it too, and plays silence). Returns what
    is heard, sorted by start. Edges that cut into the audio (where a clip was
    trimmed, or where another clip covers it) get a fade of fadeLength samples; the
    natural start and end of a file never do, so an untrimmed file plays exactly as
    it is. Pieces that meet and go on with the same audio (a split clip) are one
    segment, with no fades between them.

    With underneath, a clip's own fade over another clip is a crossfade: it becomes
    constant power and the clip below, returned there, fades the other way.
    Message thread: allocates.
*/
[[nodiscard]] std::vector<ClipSegment> flattenClips(std::span<const ClipPlacement> clips,
                                                    int fadeLength,
                                                    std::vector<ClipSegment>* underneath = nullptr);

} // namespace daw::engine
