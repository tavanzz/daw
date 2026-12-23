#pragma once

#include "daw/engine/Arrangement.h"
#include "daw/engine/AudioInputs.h"
#include "daw/engine/Audition.h"
#include "daw/engine/Mixer.h"
#include "daw/engine/Recorder.h"
#include "daw/engine/RenderClock.h"
#include "daw/engine/TimelineHistory.h"
#include "daw/engine/Transport.h"
#include "daw/engine/dsp/InputMeters.h"
#include "daw/engine/dsp/Metronome.h"
#include "daw/engine/dsp/PeakLevelMeter.h"
#include "daw/engine/midi/LiveInput.h"
#include "daw/engine/rt/SpscQueue.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace daw::engine
{

namespace detail
{
/** A transport command queued from the message thread to the audio thread.
    (At namespace scope: nested in Engine it would not count as nothrow
    constructible until Engine is complete, which SpscQueue checks.) */
struct EngineCommand
{
    enum class Type : std::uint8_t
    {
        play,
        pause,
        stop,
        seek,
        setLooping,
        resetTransport,
        countIn,
        record,
        panic,
        playAt
    };

    Type type = Type::play;
    juce::int64 value = 0;
    juce::int64 length = 0;
    const RecordingSetup* recording = nullptr; ///< for record
};

/** A preview note from the piano roll: on (velocity above 0) or off; or the end of
    every preview note of a track (or of every track). */
struct PreviewCommand
{
    juce::int64 track = 0;
    std::uint8_t key = 0;
    float velocity = 0.0f;
    bool endsAll = false;
};

/** An arrangement with the mixer state that goes with it: what the message thread
    hands to the audio thread in one piece. */
struct EngineSnapshot
{
    std::unique_ptr<Arrangement> arrangement;
    MixState mix;
};
} // namespace detail

/**
    Top-level audio engine: plays an Arrangement through a Transport and the Mixer.

    Threads:
    - Message thread: the constructor, the destructor, prepare() (while the audio
      device is stopped), setArrangement(), the transport commands and
      collectGarbage(). Commands are queued and take effect at the start of the next
      audio block, after any new arrangement.
    - Audio thread: process() only. It never allocates, frees, locks or blocks.
    - Any thread: the get...() functions, which return what the audio thread last
      published.

    A new arrangement replaces the current one as a whole, through one atomic
    pointer exchange. If it changes what a track plays while playback is running,
    that track's clips crossfade from the old to the new over crossfadeSeconds,
    before its effects (which are shared by both arrangements and run once); tracks
    that are gone fade out over the same time; gain changes ramp in the mixer.
    Replaced arrangements go back to the message thread on a queue and are freed by
    collectGarbage().

    Tracks that monitor their input are heard whatever the transport does: the
    mixer runs while stopped too, and the transport's fades only touch the clips.

    The metronome clicks on the arrangement's beats while playing (if it is on) and
    during a count-in: bars of clicks before playback starts, the timeline silent.
    Clicks are added after the master meter: they are not part of the mix.

    Recording (see Recorder) plays from a start position, after an optional count-in,
    and captures the targets' inputs aligned to the sample with what was played.

    Effects that delay their audio are compensated on every other path, so the
    output lags the timeline read by getLatency() samples. The playhead, the
    metronome, the count-in and recordings follow what is heard, through a history
    of what was read when (TimelineHistory). A change of latency while anything may
    be heard dips the output: it fades out, stays silent while the new delays fill
    and fades in again.
    While it runs the transport goes straight on: loop and the end of the timeline
    do not apply, seeks are ignored, pause stops.

    Live MIDI from devices arrives on a lock-free queue with its timestamps
    (pushMidi()) and is placed one block late, each message at the sample its time
    gives against the block's (AudioInputs::time), so its rhythm comes through
    without jitter (as JUCE's MidiMessageCollector does). MIDI tracks hear it while
    monitoring says so; previews from the piano roll play on their track at the
    start of the next block, whatever the monitoring.
*/
class Engine final : private TimelineRenderer
{
public:
    static constexpr double crossfadeSeconds = 0.005;

    /** Playback that would start on streamed audio not loaded yet waits for it (how
        much must be there, and for how long at most). */
    static constexpr double readyAheadSeconds = 0.2;
    static constexpr double maximumWaitSeconds = 2.0;

    Engine() = default;

    /** Message thread, with the audio device stopped: frees everything. */
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    /** Message thread, while process() is not running (before the device starts or
        while it restarts). Call whenever the sample rate or block size changes. */
    void prepare(double newSampleRate, int newMaximumBlockSize);

    /** Audio thread. Takes the device's input for this block (as many samples per
        channel as output has) and overwrites the whole output buffer with the next
        block of output. */
    void process(const AudioInputs& inputs, juce::AudioBuffer<float>& output) noexcept;

    /** Audio thread. A block without any input. */
    void process(juce::AudioBuffer<float>& output) noexcept { process(AudioInputs{}, output); }

    /** Message thread. Replaces what is played, from the next audio block. Its
        sample rate must match the one given to prepare(), otherwise the engine
        plays silence. An arrangement the audio thread has not picked up yet is
        replaced (and freed here). */
    void setArrangement(std::unique_ptr<Arrangement> arrangement);

    /** Message thread. Transport commands, see Transport for their behaviour. */
    void play();
    void pause();
    void stop();

    /** Message thread. Panic, in order with the transport commands: every instrument
        stops every voice at once (all notes off, all sound off) and every note the
        engine holds for it (timeline, live input, previews) is forgotten. The
        transport goes on; notes that start later play. Effects' tails ring on. */
    void panic();
    void seek(juce::int64 position);
    void setLooping(bool shouldLoop);
    /** Stops and goes to 0 (for a new project). */
    void resetTransport();

    /** Message thread. From stopped: clicks for countInLength samples, as if the
        timeline ran from position - countInLength, then plays from position (the
        return position, as play()). While playing, plays from position without a
        count-in. Stop, pause, seek and reset cancel it. */
    void playWithCountIn(juce::int64 position, juce::int64 countInLength);

    /** Message thread. Starts playback from position on the exact sample streamIndex
        (in the engine's stream: samples since it started, see getStreamClock()), for
        several computers starting together. Until then the timeline is silent (playback
        that runs fades out at once and waits at position, so streamed audio loads); it
        does not wait for audio still loading. A start already due starts at once. Any
        other transport command cancels it; ignored while recording. */
    void playAt(juce::int64 position, juce::int64 streamIndex);

    /** Where the engine's stream stood at the start of the last audio block and when
        that block came (midi::hostSeconds(); 0 when the device gave no time). */
    struct StreamClock
    {
        juce::int64 stream = 0;
        double time = 0.0;
        double sampleRate = 0.0;
    };

    /** Any thread. */
    [[nodiscard]] StreamClock getStreamClock() const noexcept;

    /** Any thread. True from playAt() until playback starts (or the start is cancelled). */
    [[nodiscard]] bool isStartScheduled() const noexcept
    {
        return publishedScheduled.load(std::memory_order_relaxed);
    }

    /** Message thread. Records setup's targets (see RecordingSetup), starting as
        soon as the transport is stopped and the audio at the start is loaded, until
        stop() or pause(); stop(), pause() or resetTransport() before it starts
        cancel it (it completes with nothing captured). setup must stay alive,
        unchanged, until getRecordingStatus() is complete. Not while another
        recording is in progress. */
    void startRecording(const RecordingSetup& setup);

    /** Any thread. */
    [[nodiscard]] RecordingStatus getRecordingStatus() const noexcept;

    /** Message thread. Measures latency (see LatencyTest) as soon as the transport is
        stopped and nothing records: while it runs, the output carries only the test
        signal (no monitoring, no playback, so a cable cannot feed back). test must
        stay alive, unchanged, until isLatencyTestDone(). */
    void startLatencyTest(LatencyTest& test);

    /** Any thread. */
    [[nodiscard]] bool isLatencyTestDone() const noexcept;
    [[nodiscard]] float getLatencyTestProgress() const noexcept;

    /** MIDI input thread (one at a time). Queues a device's message, stamped on
        midi::hostSeconds()'s clock; false if the queue is full. */
    bool pushMidi(const midi::TimedMessage& message) noexcept { return midiInput.push(message); }

    /** Message thread. Plays key on the track (velocity 0 to 1, above 0) until
        stopPreview(), through its instrument, at the next block. Stop and pause end
        every preview note, and a track that is not heard plays none. False if the
        queue is full (try again after the next block). */
    bool startPreview(juce::int64 trackId, int key, float velocity);
    bool stopPreview(juce::int64 trackId, int key);

    /** Message thread. Ends every preview note of the track (midi::LiveEvent::
        everyTrack: of every track) at the next block. False if the queue is full. */
    bool stopAllPreviews(juce::int64 trackId);

    /** Message thread. Frees arrangements the audio thread no longer uses.
        setArrangement() calls it too; call it regularly (a UI timer is fine). */
    void collectGarbage();

    /** Plays a sound over the output, after the master and its meter, whatever the
        transport does: never part of a recording or an export. Not while recording or
        measuring latency, when it is dropped. A new one replaces the one playing. */
    bool audition(std::unique_ptr<AuditionClip> clip) { return auditioning.play(std::move(clip)); }
    bool stopAudition() { return auditioning.stop(); }
    [[nodiscard]] bool isAuditioning() const noexcept { return auditioning.isPlaying(); }

    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate; }
    [[nodiscard]] int getMaximumBlockSize() const noexcept { return maximumBlockSize; }

    /** Marks the audio blocks, so that streamed audio is reused safely. */
    [[nodiscard]] const RenderClock& getRenderClock() const noexcept { return renderClock; }

    /** Any thread: state as of the last audio block. */
    [[nodiscard]] TransportState getTransportState() const noexcept;
    [[nodiscard]] juce::int64 getPlayheadPosition() const noexcept;
    [[nodiscard]] juce::int64 getLength() const noexcept;
    [[nodiscard]] bool isLooping() const noexcept;
    [[nodiscard]] juce::int64 getLoopStart() const noexcept;
    [[nodiscard]] juce::int64 getLoopEnd() const noexcept;
    [[nodiscard]] bool isCountingIn() const noexcept;

    /** How many samples what is heard lags behind what is read: the latency of the
        effects, compensated on every other path (see MixState). The playhead, the
        metronome and recordings follow what is heard. */
    [[nodiscard]] int getLatency() const noexcept;

    /** True while playback waits for streamed audio to load (it reports playing). */
    [[nodiscard]] bool isWaitingForData() const noexcept;

    /** One reader thread (the UI): highest absolute output sample on the channel
        (0 = left, 1 = right) since the previous call, as a linear gain. This is the
        master meter: after the master volume and the transport fades. */
    [[nodiscard]] float takeOutputPeak(int channel) noexcept;

    /** One reader thread (the UI): highest absolute sample on the device input
        channel since the previous call, as a linear gain, before any processing. */
    [[nodiscard]] float takeInputPeak(int channel) noexcept;

private:
    using Command = detail::EngineCommand;
    using Snapshot = detail::EngineSnapshot;

    void renderTimeline(juce::int64 timelineStart, juce::AudioBuffer<float>& output,
                        int outputStart, int numSamples,
                        const TimelineFade& fade) noexcept override;
    void renderStopped(juce::AudioBuffer<float>& output, int outputStart,
                       int numSamples) noexcept override;
    void processBlock(const AudioInputs& inputs, juce::AudioBuffer<float>& output) noexcept;
    void renderBlock(juce::AudioBuffer<float>& output, int numSamples) noexcept;
    void renderCountIn(juce::AudioBuffer<float>& output, int outputStart,
                       int numSamples) noexcept;
    void renderPiece(juce::int64 timelineStart, juce::AudioBuffer<float>& output,
                     int outputStart, int numSamples, const MixContext& context) noexcept;
    void recordRead(int outputStart, TimelineHistory::Kind kind, juce::int64 position,
                    bool clicks) noexcept;
    void finishPiece(juce::AudioBuffer<float>& output, int outputStart, int numSamples) noexcept;
    [[nodiscard]] int getCurrentLatency() const noexcept;
    [[nodiscard]] bool mayBeHeard() const noexcept;
    void applyLatencySwitch(juce::AudioBuffer<float>& output) noexcept;
    [[nodiscard]] MixContext makeContext(int outputStart) const noexcept;
    void startPendingRecording() noexcept;
    bool runLatencyTest(const AudioInputs& inputs, juce::AudioBuffer<float>& output) noexcept;
    void endRecording() noexcept;
    [[nodiscard]] bool autoMonitorsAt(juce::int64 timelinePosition) const noexcept;
    [[nodiscard]] bool isReadyAt(juce::int64 position) const noexcept;
    void startWhenReady() noexcept;
    [[nodiscard]] int pieceLength(juce::int64 timelinePosition, int available) const noexcept;

    void takeLiveInput(const AudioInputs& inputs, int numSamples) noexcept;

    void send(Command command);
    void apply(const Command& command) noexcept;
    void applyPanic() noexcept;
    void takeNewSnapshot() noexcept;
    void adopt(Snapshot* incoming) noexcept;
    void finishCrossfade() noexcept;
    [[nodiscard]] static bool hasEveryTrackOf(const Arrangement& arrangement,
                                              const Arrangement& other) noexcept;
    void retire(Snapshot* snapshot) noexcept;
    [[nodiscard]] bool canPlay(const Snapshot* snapshot) const noexcept;
    void publish() noexcept;

    double sampleRate = 0.0;
    int maximumBlockSize = 0;
    int crossfadeLength = 1;

    // Audio thread only.
    Transport transport;
    Mixer mixer;
    dsp::Metronome metronome;
    Audition auditioning;
    juce::int64 scheduledStart = -1;  // the stream index playAt() starts on; -1: none
    juce::int64 scheduledPosition = 0;
    juce::int64 countInRemaining = 0; // samples of count-in still to click
    juce::int64 countInPosition = 0;  // the timeline position the count-in stands for
    int meteredChannels = 2;          // the device's outputs, as far as the meter goes
    Recorder recorder;
    juce::int64 streamPosition = 0;   // samples processed since the engine started
    bool recordingTransport = false;  // the transport runs linear for a recording
    bool waitingForData = false;      // play was asked for; the audio is loading
    juce::int64 waitingSince = 0;     // stream index of the play request
    juce::int64 recordingWaitSince = 0; // since when a recording could start
    const RecordingSetup* pendingRecording = nullptr; // asked for, not started yet
    juce::int64 readyAheadLength = 1;
    juce::int64 maximumWait = 1;
    LatencyTest* latencyTest = nullptr;
    std::size_t latencyTestPosition = 0;
    Snapshot* current = nullptr;
    Snapshot* fadingOut = nullptr; // the previous snapshot, during a crossfade
    int crossfadeDone = 0;
    Arrangement silentArrangement; // what an arrangement at another rate sounds like
    MixState silentMix;
    Snapshot* held = nullptr; // taken from the message thread, waiting to be adopted

    // A change of latency: fade out, stay silent while the delays fill, fade in.
    enum class LatencySwitch : std::uint8_t
    {
        none,
        fadingOut,
        silent, ///< faded out, waiting to adopt the new arrangement
        filling,
        fadingIn
    };
    LatencySwitch latencySwitch = LatencySwitch::none;
    int switchLevel = 1; // the output gain is switchLevel / crossfadeLength
    juce::int64 fillRemaining = 0;

    TimelineHistory history; // what was read when, for what is heard now
    juce::int64 recordingLatency = 0;
    juce::AudioBuffer<float> stereoBuffer; // for devices with fewer than two outputs

    // The current block's inputs, and where the buffer being rendered starts in it
    // (devices with fewer than two outputs are rendered in pieces).
    const AudioInputs* blockInputs = nullptr;
    int renderOffset = 0;
    Snapshot* waitingToRetire = nullptr; // only if the retired queue was full

    // Live MIDI: messages waiting for their sample, and the current block's events.
    struct PendingMidi
    {
        juce::int64 stream = 0; ///< where it plays
        midi::LiveEvent live;
    };
    static constexpr int maximumPendingMidi = 1024;
    std::array<PendingMidi, maximumPendingMidi> pendingMidi{};
    int pendingMidiCount = 0;
    std::array<midi::LiveEvent, maximumPendingMidi> liveEvents{};
    int liveEventCount = 0;
    bool liveSkipped = false; // a block went by without hearing live MIDI
    bool releasePreviews = false; // stop or pause: every preview note ends
    bool liveMissed = false;  // this block could not render it

    // MIDI thread -> audio thread.
    rt::SpscQueue<midi::TimedMessage, 4096> midiInput;

    // Message thread -> audio thread.
    rt::SpscQueue<Command, 256> commands;
    rt::SpscQueue<detail::PreviewCommand, 256> previews;
    std::atomic<Snapshot*> pendingSnapshot{nullptr};

    std::atomic<LatencyTest*> pendingLatencyTest{nullptr};
    std::atomic<bool> latencyTestDone{false};
    std::atomic<float> latencyTestProgress{0.0f};

    // Audio thread -> message thread: snapshots to free.
    rt::SpscQueue<Snapshot*, 256> retired;

    // Audio thread -> any thread.
    std::atomic<TransportState> publishedState{TransportState::stopped};
    std::atomic<juce::int64> publishedPosition{0};
    std::atomic<juce::int64> publishedLength{0};
    std::atomic<bool> publishedLooping{false};
    std::atomic<bool> publishedCountingIn{false};
    std::atomic<bool> publishedScheduled{false};
    // The stream clock, published as a sequence lock: odd while being written.
    std::atomic<std::uint32_t> clockSequence{0};
    std::atomic<juce::int64> clockStream{0};
    std::atomic<double> clockTime{0.0};
    std::atomic<bool> publishedWaiting{false};
    std::atomic<int> publishedLatency{0};
    std::atomic<juce::int64> publishedLoopStart{0};
    std::atomic<juce::int64> publishedLoopEnd{0};
    dsp::PeakLevelMeter outputMeter;
    dsp::InputMeters inputMeters;
    RenderClock renderClock;
};

} // namespace daw::engine
