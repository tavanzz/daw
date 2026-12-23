#include "daw/engine/Mixer.h"

#include "daw/engine/dsp/FaderLaw.h"
#include "daw/engine/dsp/PanLaw.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace daw::engine
{

namespace
{

// Reads what of the segment falls in [timelineStart, timelineEnd) into left and right,
// which start at timelineStart, at its level.
void readSegment(const ClipSegment& segment, juce::int64 timelineStart, juce::int64 timelineEnd,
                 float* left, float* right) noexcept;

// The clip's own gain and fades; a neutral clip's samples are left as they are.
void applyClipLevel(const ClipSegment& segment, juce::int64 from, int length, float* left,
                    float* right) noexcept
{
    if (segment.gain != 1.0f)
    {
        juce::FloatVectorOperations::multiply(left, segment.gain, length);
        juce::FloatVectorOperations::multiply(right, segment.gain, length);
    }

    const juce::int64 to = from + length;
    // A fade's gain at x (0 to 1 of its length): linear, or a quarter sine in a crossfade.
    const auto shaped = [](double x, bool equalPower) {
        return static_cast<float>(equalPower ? std::sin(x * juce::MathConstants<double>::halfPi) : x);
    };
    if (segment.underLength > 0)
        for (juce::int64 position = from; position < to; ++position)
        {
            const auto distance = segment.underFadesIn ? segment.underStart - position
                                                       : position - segment.underStart + 1;
            const double x = std::clamp(static_cast<double>(distance)
                                            / static_cast<double>(segment.underLength), 0.0, 1.0);
            const auto gain = static_cast<float>(std::cos(x * juce::MathConstants<double>::halfPi));
            const auto i = static_cast<std::size_t>(position - from);
            left[i] *= gain;
            right[i] *= gain;
        }

    if (segment.clipFadeIn > 0)
    {
        const juce::int64 fadeEnd = segment.clipStart + segment.clipFadeIn;
        for (juce::int64 position = from; position < std::min(to, fadeEnd); ++position)
        {
            const auto gain = shaped(static_cast<double>(position - segment.clipStart + 1)
                                         / static_cast<double>(segment.clipFadeIn),
                                     segment.equalPowerIn);
            const auto i = static_cast<std::size_t>(position - from);
            left[i] *= gain;
            right[i] *= gain;
        }
    }

    if (segment.clipFadeOut > 0)
    {
        const juce::int64 fadeStart = segment.clipEnd - segment.clipFadeOut;
        for (juce::int64 position = std::max(from, fadeStart); position < to; ++position)
        {
            const auto gain = shaped(static_cast<double>(segment.clipEnd - position)
                                         / static_cast<double>(segment.clipFadeOut),
                                     segment.equalPowerOut);
            const auto i = static_cast<std::size_t>(position - from);
            left[i] *= gain;
            right[i] *= gain;
        }
    }
}

// Multiplies the samples of [from, from + length) that fall in the segment's fades
// by their fade gains. Each gain depends only on the sample's place in the segment.
void applyFades(const ClipSegment& segment, juce::int64 from, int length, float* left,
                float* right) noexcept
{
    const juce::int64 to = from + length;

    if (segment.fadeInLength > 0)
    {
        const juce::int64 fadeEnd = segment.start + segment.fadeInLength;
        const auto fullLevel = static_cast<float>(segment.fadeInLength);

        for (juce::int64 position = from; position < std::min(to, fadeEnd); ++position)
        {
            const auto level = static_cast<float>(position - segment.start + 1);
            const float gain = level / fullLevel;
            const auto i = static_cast<std::size_t>(position - from);
            left[i] *= gain;
            right[i] *= gain;
        }
    }

    if (segment.fadeOutLength > 0)
    {
        const juce::int64 fadeStart = segment.end - segment.fadeOutLength;
        const auto fullLevel = static_cast<float>(segment.fadeOutLength);

        for (juce::int64 position = std::max(from, fadeStart); position < to; ++position)
        {
            const auto level = static_cast<float>(segment.end - position);
            const float gain = level / fullLevel;
            const auto i = static_cast<std::size_t>(position - from);
            left[i] *= gain;
            right[i] *= gain;
        }
    }
}

void readSegment(const ClipSegment& segment, juce::int64 timelineStart, juce::int64 timelineEnd,
                 float* left, float* right) noexcept
{
    const juce::int64 from = std::max(segment.start, timelineStart);
    const juce::int64 to = std::min(segment.end, timelineEnd);
    const auto offset = static_cast<int>(from - timelineStart);
    const auto length = static_cast<int>(to - from);
    const juce::int64 sourcePosition = segment.sourceStart + (from - segment.start);

    // Mono sources play on both channels; sources beyond stereo give their first two.
    const auto* source = segment.source;
    source->read(0, sourcePosition, left + offset, length);
    if (source->getNumChannels() > 1)
        source->read(1, sourcePosition, right + offset, length);
    else
        juce::FloatVectorOperations::copy(right + offset, left + offset, length);

    applyClipLevel(segment, from, length, left + offset, right + offset);
    applyFades(segment, from, length, left + offset, right + offset);
}

// The track with that id, looking at the same position first: tracks usually keep
// their order from one arrangement to the next.
const ArrangementTrack* findTrack(const Arrangement& arrangement, juce::int64 id,
                                  std::size_t hint) noexcept
{
    const auto& tracks = arrangement.tracks;
    if (hint < tracks.size() && tracks[hint].id == id)
        return &tracks[hint];

    for (const auto& track : tracks)
        if (track.id == id)
            return &track;

    return nullptr;
}

// The bus with that id, looking at hint first; -1 if there is none.
int findBus(const Arrangement& arrangement, juce::int64 id, int hint) noexcept
{
    const auto& buses = arrangement.buses;
    if (hint >= 0 && static_cast<std::size_t>(hint) < buses.size() &&
        buses[static_cast<std::size_t>(hint)].id == id)
        return hint;

    for (std::size_t i = 0; i < buses.size(); ++i)
        if (buses[i].id == id)
            return static_cast<int>(i);

    return -1;
}

} // namespace

void MixState::forgetNotes() noexcept
{
    for (auto& track : tracks)
    {
        if (track.notes != nullptr)
            track.notes->forget();
        if (track.live != nullptr)
            track.live->forget();
        if (track.previews != nullptr)
            track.previews->forget();
    }
}

MixState MixState::startingAt(const Arrangement& arrangement, int busBlockSize)
{
    MixState state;
    state.tracks.resize(arrangement.tracks.size());
    state.buses.resize(arrangement.buses.size());

    // The tracks in an order that renders every key before what it keys. A key that
    // would close a circle is left out, the same way for everyone who builds this.
    const auto numTracks = arrangement.tracks.size();
    const auto trackOf = [&arrangement](juce::int64 id) {
        for (std::size_t i = 0; i < arrangement.tracks.size(); ++i)
            if (arrangement.tracks[i].id == id)
                return static_cast<int>(i);
        return -1;
    };
    std::vector<std::vector<int>> keyed(numTracks); // per track, per slot: the key track
    std::vector<int> visits(numTracks, 0);          // 1: on the way, 2: placed
    const std::function<void(std::size_t)> place = [&](std::size_t i) {
        visits[i] = 1;
        const auto& slots = arrangement.tracks[i].inserts.slots;
        keyed[i].assign(slots.size(), -1);
        for (std::size_t s = 0; s < slots.size(); ++s)
        {
            const int key = slots[s].sidechain != 0 ? trackOf(slots[s].sidechain) : -1;
            if (key < 0 || visits[static_cast<std::size_t>(key)] == 1)
                continue;
            if (visits[static_cast<std::size_t>(key)] == 0)
                place(static_cast<std::size_t>(key));
            keyed[i][s] = key;
        }
        visits[i] = 2;
        state.order.push_back(static_cast<int>(i));
    };
    for (std::size_t i = 0; i < numTracks; ++i)
        if (visits[i] == 0)
            place(i);

    int numKeys = 0;
    const auto keySlotOf = [&](int track) {
        auto& slot = state.tracks[static_cast<std::size_t>(track)].keySlot;
        if (slot < 0)
            slot = numKeys++;
        return slot;
    };
    // The keys of a chain whose audio arrives `reached` samples late: each effect waits
    // for its key, or its key for it. Returns how late the chain's audio leaves.
    const auto alignChain = [&](const EffectChain& chain, std::vector<MixState::Key>& keys,
                                const auto& keyOfSlot, int reached) {
        bool any = false;
        for (std::size_t s = 0; s < chain.slots.size(); ++s)
            any = any || keyOfSlot(s) >= 0;
        if (any)
            keys.resize(chain.slots.size());
        for (std::size_t s = 0; s < chain.slots.size(); ++s)
        {
            if (const int track = keyOfSlot(s); track >= 0)
            {
                auto& key = keys[s];
                const int late = state.tracks[static_cast<std::size_t>(track)].latency;
                key.source = keySlotOf(track);
                key.audioDelay = std::max(0, late - reached);
                reached += key.audioDelay;
                key.keyDelay = reached - late;
                key.audio.prepare(2, key.audioDelay);
                key.audio.setDelay(key.audioDelay);
                key.key.prepare(2, key.keyDelay);
                key.key.setDelay(key.keyDelay);
            }
            const auto& instance = chain.slots[s].instance;
            reached += instance != nullptr ? instance->getLatency() : 0;
        }
        return reached;
    };
    const auto keyedByTrack = [&](const EffectChain& chain) {
        return [&chain, &trackOf](std::size_t s) {
            return chain.slots[s].sidechain != 0 ? trackOf(chain.slots[s].sidechain) : -1;
        };
    };

    // Latencies: of each track's inserts, then what each bus is aligned to (its
    // slowest sender), then where everything meets (see the class description).
    for (const int index : state.order)
    {
        const auto i = static_cast<std::size_t>(index);
        state.tracks[i].latency =
            alignChain(arrangement.tracks[i].inserts, state.tracks[i].keys,
                       [&](std::size_t s) { return keyed[i][s]; }, 0);
    }

    for (std::size_t i = 0; i < arrangement.tracks.size(); ++i)
        for (const auto& send : arrangement.tracks[i].sends)
            if (const int bus = findBus(arrangement, send.bus, send.busIndex); bus >= 0)
                state.buses[static_cast<std::size_t>(bus)].inputLatency =
                    std::max(state.buses[static_cast<std::size_t>(bus)].inputLatency,
                             state.tracks[i].latency);

    int meeting = 0;
    for (const auto& track : state.tracks)
        meeting = std::max(meeting, track.latency);
    for (std::size_t i = 0; i < arrangement.buses.size(); ++i)
    {
        const auto& chain = arrangement.buses[i].inserts;
        auto& bus = state.buses[i];
        const int left = alignChain(chain, bus.keys, keyedByTrack(chain), bus.inputLatency);
        bus.chainLatency = left - bus.inputLatency;
        meeting = std::max(meeting, left);
    }
    state.mixLatency = meeting;
    state.latency = alignChain(arrangement.masterInserts, state.masterKeys,
                               keyedByTrack(arrangement.masterInserts), meeting);
    for (std::size_t i = 0; i < numTracks; ++i)
        state.tracks[i].keyGain.reset(arrangement.tracks[i].muted ? 0.0f : 1.0f);
    if (numKeys > 0)
        state.keyInputs.setSize(2 * numKeys, std::max(1, busBlockSize));


    for (std::size_t i = 0; i < arrangement.tracks.size(); ++i)
    {
        const auto& track = arrangement.tracks[i];
        auto& gains = state.tracks[i];
        gains.left.reset(track.leftGain);
        gains.right.reset(track.rightGain);
        gains.mix.reset(track.toMix ? 1.0f : 0.0f);
        gains.automationBlend.reset(track.automation.isActive() ? 1.0f : 0.0f);

        gains.outputDelay = meeting - gains.latency;
        gains.output.prepare(2, gains.outputDelay);
        gains.output.setDelay(gains.outputDelay);
        if (track.playsNotes)
        {
            gains.notes = std::make_unique<NotePlayback>();
            gains.live = std::make_unique<midi::LiveNotes>();
            gains.previews = std::make_unique<midi::LiveNotes>();
        }

        gains.sends.resize(track.sends.size());
        for (std::size_t k = 0; k < track.sends.size(); ++k)
        {
            auto& send = gains.sends[k];
            send.gain.reset(track.sends[k].gain);
            send.automationBlend.reset(track.sends[k].levelCurve != nullptr ? 1.0f : 0.0f);
            const int bus = findBus(arrangement, track.sends[k].bus, track.sends[k].busIndex);
            send.delay = bus >= 0 ? state.buses[static_cast<std::size_t>(bus)].inputLatency -
                                        gains.latency
                                  : 0;
            send.line.prepare(2, send.delay);
            send.line.setDelay(send.delay);
        }
    }

    for (std::size_t i = 0; i < arrangement.buses.size(); ++i)
    {
        const auto& bus = arrangement.buses[i];
        auto& gains = state.buses[i];
        gains.left.reset(bus.leftGain);
        gains.right.reset(bus.rightGain);
        gains.automationBlend.reset(bus.automation.isActive() ? 1.0f : 0.0f);
        gains.outputDelay = meeting - gains.inputLatency - gains.chainLatency;
        gains.output.prepare(2, gains.outputDelay);
        gains.output.setDelay(gains.outputDelay);
    }

    if (!arrangement.buses.empty())
        state.busInputs.setSize(2 * static_cast<int>(arrangement.buses.size()),
                                std::max(1, busBlockSize));

    state.master.reset(arrangement.masterGain);
    state.masterAutomationBlend.reset(arrangement.masterCurve != nullptr ? 1.0f : 0.0f);
    return state;
}

void MixState::continueFrom(MixState& previous, const Arrangement& previousArrangement,
                            const Arrangement& arrangement, int rampLength) noexcept
{
    jassert(tracks.size() == arrangement.tracks.size());
    jassert(previous.tracks.size() == previousArrangement.tracks.size());

    const auto& before = previousArrangement.tracks;

    for (std::size_t i = 0; i < arrangement.tracks.size(); ++i)
    {
        const auto& track = arrangement.tracks[i];
        const auto* previousTrack = findTrack(previousArrangement, track.id, i);
        if (previousTrack == nullptr)
            continue;

        const auto match = static_cast<std::size_t>(previousTrack - before.data());
        auto& old = previous.tracks[match];
        auto& gains = tracks[i];

        // Member by member: assigning the whole struct would copy (allocate) the
        // sends and the delay lines.
        gains.left = old.left;
        gains.right = old.right;
        gains.timeline = old.timeline;
        gains.input = old.input;
        gains.automationBlend = old.automationBlend;
        gains.mix = old.mix;
        gains.mix.setTarget(track.toMix ? 1.0f : 0.0f, rampLength);
        gains.left.setTarget(track.leftGain, rampLength);
        gains.right.setTarget(track.rightGain, rampLength);
        gains.output.adopt(old.output);
        gains.keyGain = old.keyGain;
        gains.keyGain.setTarget(track.muted ? 0.0f : 1.0f, rampLength);
        adoptKeys(gains.keys, track.inserts, old.keys, previousTrack->inserts);
        if (gains.notes != nullptr && old.notes != nullptr)
        {
            gains.notes->adopt(*old.notes, track);
            gains.live->adopt(*old.live);
            gains.previews->adopt(*old.previews);
        }

        for (std::size_t k = 0; k < track.sends.size(); ++k)
        {
            // A new way into a group fades in, as the way into the mix fades out.
            if (track.sends[k].id == ArrangementSend::outputSendId(track.id))
            {
                gains.sends[k].gain.reset(0.0f);
                gains.sends[k].gain.setTarget(track.sends[k].gain, rampLength);
            }
            for (std::size_t j = 0; j < previousTrack->sends.size(); ++j)
            {
                if (previousTrack->sends[j].id == track.sends[k].id &&
                    previousTrack->sends[j].bus == track.sends[k].bus)
                {
                    auto& send = gains.sends[k];
                    send.gain = old.sends[j].gain;
                    send.automationBlend = old.sends[j].automationBlend;
                    send.gain.setTarget(track.sends[k].gain, rampLength);
                    send.line.adopt(old.sends[j].line);
                }
            }
        }
    }

    for (std::size_t i = 0; i < arrangement.buses.size(); ++i)
    {
        const auto& bus = arrangement.buses[i];
        for (std::size_t j = 0; j < previousArrangement.buses.size(); ++j)
        {
            if (previousArrangement.buses[j].id == bus.id)
            {
                auto& gains = buses[i];
                gains.left = previous.buses[j].left;
                gains.right = previous.buses[j].right;
                gains.automationBlend = previous.buses[j].automationBlend;
                gains.left.setTarget(bus.leftGain, rampLength);
                gains.right.setTarget(bus.rightGain, rampLength);
                gains.output.adopt(previous.buses[j].output);
                adoptKeys(gains.keys, bus.inserts, previous.buses[j].keys,
                          previousArrangement.buses[j].inserts);
            }
        }
    }

    adoptKeys(masterKeys, arrangement.masterInserts, previous.masterKeys,
              previousArrangement.masterInserts);
    master = previous.master;
    master.setTarget(arrangement.masterGain, rampLength);
    masterAutomationBlend = previous.masterAutomationBlend;
}

void MixState::adoptKeys(std::vector<Key>& keys, const EffectChain& chain,
                         std::vector<Key>& previousKeys, const EffectChain& previousChain) noexcept
{
    for (std::size_t s = 0; s < keys.size() && s < chain.slots.size(); ++s)
        for (std::size_t p = 0; p < previousKeys.size() && p < previousChain.slots.size(); ++p)
            if (chain.slots[s].instance == previousChain.slots[p].instance)
            {
                keys[s].audio.adopt(previousKeys[p].audio);
                keys[s].key.adopt(previousKeys[p].key);
            }
}

bool MixState::movesAudioFrom(const MixState& previous, const Arrangement& previousArrangement,
                              const Arrangement& arrangement) const noexcept
{
    if (latency != previous.latency)
        return true;

    for (std::size_t i = 0; i < arrangement.tracks.size(); ++i)
    {
        const auto& track = arrangement.tracks[i];
        const auto* before = findTrack(previousArrangement, track.id, i);
        if (before == nullptr)
            continue;

        const auto& now = tracks[i];
        const auto& old = previous.tracks[static_cast<std::size_t>(before -
                                                                   previousArrangement.tracks.data())];
        if (now.latency != old.latency || now.outputDelay != old.outputDelay)
            return true;

        for (std::size_t k = 0; k < track.sends.size(); ++k)
            for (std::size_t j = 0; j < before->sends.size(); ++j)
                if (before->sends[j].id == track.sends[k].id &&
                    now.sends[k].delay != old.sends[j].delay)
                    return true;
    }

    for (std::size_t i = 0; i < arrangement.buses.size(); ++i)
    {
        const int match = findBus(previousArrangement, arrangement.buses[i].id, static_cast<int>(i));
        if (match < 0)
            continue;

        const auto& old = previous.buses[static_cast<std::size_t>(match)];
        if (buses[i].inputLatency != old.inputLatency || buses[i].outputDelay != old.outputDelay ||
            buses[i].chainLatency != old.chainLatency)
            return true;
    }

    return false;
}

bool MixState::isHearingInput() const noexcept
{
    return std::any_of(tracks.begin(), tracks.end(), [](const TrackGains& gains) {
        return gains.input.isRamping() || gains.input.getTarget() > 0.0f;
    });
}

void Mixer::prepare(double sampleRate, int maximumBlockSize)
{
    jassert(sampleRate > 0.0 && maximumBlockSize > 0);
    gainRampLength = std::max(1, static_cast<int>(std::lround(gainRampSeconds * sampleRate)));
    monitorRampLength =
        std::max(1, static_cast<int>(std::lround(monitorRampSeconds * sampleRate)));
    scratch.setSize(2, maximumBlockSize);
    inputScratch.setSize(2, maximumBlockSize);
    oldClips.setSize(2, maximumBlockSize);
    underScratch.setSize(2, maximumBlockSize);
    sendScratch.setSize(2, maximumBlockSize);
    keyScratch.setSize(2, maximumBlockSize);
    gainScratch.assign(static_cast<std::size_t>(maximumBlockSize), 0.0f);
    leftGains.assign(static_cast<std::size_t>(maximumBlockSize), 0.0f);
    rightGains.assign(static_cast<std::size_t>(maximumBlockSize), 0.0f);
    curveScratch.assign(static_cast<std::size_t>(maximumBlockSize), 0.0f);
    automationLanes.assign(static_cast<std::size_t>(fx::EffectScratch::maximumChangingParameters) *
                               static_cast<std::size_t>(maximumBlockSize),
                           0.0f);
    automationPointers.assign(1024, nullptr);
    effectScratch.prepare(maximumBlockSize);
    noteEvents.prepare();
}

void Mixer::render(const Arrangement& arrangement, MixState& state, juce::int64 timelineStart,
                   juce::AudioBuffer<float>& output, int outputStart, int numSamples,
                   const MixContext& context) noexcept
{
    jassert(numSamples <= scratch.getNumSamples());
    jassert(state.tracks.size() == arrangement.tracks.size());
    jassert(state.buses.size() == arrangement.buses.size());
    jassert(outputStart >= 0 && outputStart + numSamples <= output.getNumSamples());

    for (int channel = 0; channel < output.getNumChannels(); ++channel)
        output.clear(channel, outputStart, numSamples);

    if (output.getNumChannels() < 2 || numSamples <= 0)
        return;

    // The buses sum, and the keys are held, a limited stretch at once.
    int pieceLimit = arrangement.buses.empty() ? numSamples
                                               : std::max(1, state.busInputs.getNumSamples());
    if (state.keyInputs.getNumChannels() > 0)
        pieceLimit = std::min(pieceLimit, std::max(1, state.keyInputs.getNumSamples()));

    for (int done = 0; done < numSamples;)
    {
        const int piece = std::min(numSamples - done, pieceLimit);
        float* const mix[] = {output.getWritePointer(0, outputStart + done),
                              output.getWritePointer(1, outputStart + done)};

        auto pieceContext = context;
        pieceContext.fade = context.fade.from(done);
        pieceContext.inputOffset = context.inputOffset + done;
        pieceContext.crossfadeDone = std::min(context.crossfadeLength, context.crossfadeDone + done);
        pieceContext.stream = context.stream + done;
        const juce::int64 pieceStart = context.timelineRunning ? timelineStart + done : timelineStart;

        renderPiece(arrangement, state, pieceStart, mix, piece, pieceContext);
        done += piece;
    }
}

void Mixer::renderPiece(const Arrangement& arrangement, MixState& state, juce::int64 timelineStart,
                        float* const* mix, int numSamples, const MixContext& context) noexcept
{
    for (int channel = 0; channel < state.busInputs.getNumChannels(); ++channel)
        state.busInputs.clear(channel, 0, numSamples);

    for (int channel = 0; channel < state.keyInputs.getNumChannels(); ++channel)
        state.keyInputs.clear(channel, 0, numSamples);

    for (const int index : state.order)
    {
        const auto i = static_cast<std::size_t>(index);
        const auto& track = arrangement.tracks[i];
        const ArrangementTrack* before =
            context.previous != nullptr ? findTrack(*context.previous, track.id, i) : nullptr;

        auto& gains = state.tracks[i];
        if (!renderTrack(arrangement, track, gains, timelineStart, numSamples, context, before,
                         arrangement, state, false))
        {
            gains.mix.skip(numSamples);
            continue;
        }
        if (gains.mix.isRamping())
        {
            float* const channels[] = {scratch.getWritePointer(0), scratch.getWritePointer(1)};
            gains.mix.apply(channels, 2, numSamples);
        }
        else if (gains.mix.getTarget() <= 0.0f)
        {
            continue;
        }

        // A plain add, never a fused multiply-add, so that rounding is the same
        // whether a sample ends up in a vectorised part or not.
        juce::FloatVectorOperations::add(mix[0], scratch.getReadPointer(0), numSamples);
        juce::FloatVectorOperations::add(mix[1], scratch.getReadPointer(1), numSamples);
    }

    if (context.previous != nullptr && context.previousState != nullptr)
        renderVanishedTracks(arrangement, state, timelineStart, mix, numSamples, context);

    if (!arrangement.buses.empty())
        renderBuses(arrangement, state, timelineStart, mix, numSamples, context);

    applyAutomatedGain(arrangement.masterCurve.get(), state.master, state.masterAutomationBlend,
                       mix, 2, numSamples, context, timelineStart, state.mixLatency);

    if (!arrangement.masterInserts.isEmpty())
        processChain(arrangement.masterInserts, arrangement, mix, numSamples, timelineStart,
                     context, state.mixLatency, {}, &state.masterKeys, &state.keyInputs);
}

void Mixer::renderVanishedTracks(const Arrangement& arrangement, MixState& state,
                                 juce::int64 timelineStart, float* const* mix, int numSamples,
                                 const MixContext& context) noexcept
{
    const auto& previous = *context.previous;
    const int fading = std::min(numSamples, context.crossfadeLength - context.crossfadeDone);
    if (fading <= 0)
        return;

    for (std::size_t i = 0; i < previous.tracks.size(); ++i)
    {
        const auto& track = previous.tracks[i];
        if (findTrack(arrangement, track.id, i) != nullptr)
            continue;

        // A track that is gone fades out, effects and sends and all, as the new mix
        // fades in.
        auto& gains = context.previousState->tracks[i];
        if (!renderTrack(previous, track, gains, timelineStart, fading, context, nullptr,
                         arrangement, state, true)
            || gains.mix.getTarget() <= 0.0f)
            continue;

        juce::FloatVectorOperations::add(mix[0], scratch.getReadPointer(0), fading);
        juce::FloatVectorOperations::add(mix[1], scratch.getReadPointer(1), fading);
    }
}

bool Mixer::renderTrack(const Arrangement& arrangement, const ArrangementTrack& track,
                        MixState::TrackGains& gains, juce::int64 timelineStart, int numSamples,
                        const MixContext& context, const ArrangementTrack* before,
                        const Arrangement& busOwner, MixState& busState, bool vanishing) noexcept
{
    float* const channels[] = {scratch.getWritePointer(0), scratch.getWritePointer(1)};

    // Monitoring: offline renders never hear an input.
    const bool hasInput = context.inputs != nullptr && track.numInputChannels > 0;
    const bool monitors = hasInput && (track.monitoring == InputMonitoring::on ||
                                       (track.monitoring == InputMonitoring::automatic &&
                                        track.armed && context.autoMonitorsInput));
    gains.timeline.setTarget(monitors ? 0.0f : 1.0f, monitorRampLength);
    gains.input.setTarget(monitors ? 1.0f : 0.0f, monitorRampLength);

    const bool playsTimeline = context.timelineRunning &&
                               (gains.timeline.isRamping() || gains.timeline.getTarget() > 0.0f);
    const bool playsInput = hasInput && (gains.input.isRamping() || gains.input.getTarget() > 0.0f);

    const bool unheard = !track.automation.isActive() && !gains.automationBlend.isRamping() &&
                         !gains.left.isRamping() && !gains.right.isRamping() &&
                         juce::exactlyEqual(gains.left.getTarget(), 0.0f) &&
                         juce::exactlyEqual(gains.right.getTarget(), 0.0f);
    const bool hasEffects = !track.inserts.isEmpty();

    // Effects may still be ringing, and delayed audio must still come out: such a
    // track runs on even when nothing new goes in.
    bool runsOn = hasEffects || gains.outputDelay > 0;
    const bool isKey = gains.keySlot >= 0 && !vanishing;
    for (const auto& send : gains.sends)
        runsOn = runsOn || send.delay > 0;

    bool sendsBeforeFader = false;
    for (std::size_t k = 0; k < track.sends.size(); ++k)
        sendsBeforeFader = sendsBeforeFader ||
                           (track.sends[k].preFader && (gains.sends[k].gain.isRamping() ||
                                                        gains.sends[k].gain.getTarget() > 0.0f ||
                                                        track.sends[k].levelCurve != nullptr));

    // A silent track without effects reads nothing; its gains still move on, as if
    // it had played.
    if (!runsOn &&
        ((unheard && !sendsBeforeFader && !isKey) || (!playsTimeline && !playsInput)))
    {
        gains.keyGain.skip(numSamples);
        for (auto* ramp : {&gains.left, &gains.right, &gains.timeline, &gains.input})
            ramp->skip(numSamples);
        for (auto& send : gains.sends)
            send.gain.skip(numSamples);
        return false;
    }

    juce::FloatVectorOperations::clear(channels[0], numSamples);
    juce::FloatVectorOperations::clear(channels[1], numSamples);

    if (playsTimeline)
    {
        readClips(track, timelineStart, numSamples, scratch);
        if (context.previous != nullptr && !vanishing &&
            (before == nullptr || before->layoutHash != track.layoutHash))
            crossfadeClips(before, timelineStart, numSamples, context);
        context.fade.apply(channels[0], numSamples);
        context.fade.apply(channels[1], numSamples);
        gains.timeline.apply(channels, 2, numSamples);
    }
    else
    {
        gains.timeline.skip(numSamples);
    }

    if (playsInput)
    {
        readInput(track, context, numSamples);
        float* const input[] = {inputScratch.getWritePointer(0), inputScratch.getWritePointer(1)};
        gains.input.apply(input, 2, numSamples);

        // Copied, not added, where the clips are not heard: adding to silence would
        // turn a -0 input sample into +0.
        for (int channel = 0; channel < 2; ++channel)
        {
            if (playsTimeline)
                juce::FloatVectorOperations::add(channels[channel], input[channel], numSamples);
            else
                juce::FloatVectorOperations::copy(channels[channel], input[channel], numSamples);
        }
    }
    else
    {
        gains.input.skip(numSamples);
    }

    if (gains.notes != nullptr)
        gatherNotes(track, gains, timelineStart, numSamples, context, vanishing);

    if (hasEffects)
        processChain(track.inserts, arrangement, channels, numSamples, timelineStart, context, 0,
                     gains.notes != nullptr ? noteEvents.events() : midi::EventSpan{},
                     &gains.keys, vanishing ? nullptr : &busState.keyInputs);

    if (vanishing)
    {
        const auto fullLength = static_cast<float>(context.crossfadeLength);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < numSamples; ++i)
                channels[channel][i] -= channels[channel][i] *
                                        (static_cast<float>(context.crossfadeDone + i + 1) /
                                         fullLength);
    }

    // What keys other tracks' effects: after the inserts, before the fader.
    if (isKey && busState.keyInputs.getNumChannels() >= 2 * (gains.keySlot + 1))
    {
        float* const key[] = {busState.keyInputs.getWritePointer(2 * gains.keySlot),
                              busState.keyInputs.getWritePointer(2 * gains.keySlot + 1)};
        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::copy(key[channel], channels[channel], numSamples);
        gains.keyGain.apply(key, 2, numSamples);
    }
    else
    {
        gains.keyGain.skip(numSamples);
    }

    addSends(track, gains, true, numSamples, busOwner, busState, context, timelineStart);

    if (unheard)
    {
        gains.left.skip(numSamples);
        gains.right.skip(numSamples);
        for (std::size_t k = 0; k < track.sends.size(); ++k)
            if (!track.sends[k].preFader)
                gains.sends[k].gain.skip(numSamples);
        return false;
    }

    applyPannedGains(track.automation, gains.left, gains.right, gains.automationBlend, channels,
                     numSamples, context, timelineStart, gains.latency);

    addSends(track, gains, false, numSamples, busOwner, busState, context, timelineStart);

    if (track.meter != nullptr)
        track.meter->process(scratch, 0, numSamples);

    if (gains.outputDelay > 0)
        gains.output.process(channels, 2, numSamples);

    return true;
}

void Mixer::addSends(const ArrangementTrack& track, MixState::TrackGains& gains, bool preFader,
                     int numSamples, const Arrangement& busOwner, MixState& busState,
                     const MixContext& context, juce::int64 timelineStart) noexcept
{
    for (std::size_t k = 0; k < track.sends.size(); ++k)
    {
        const auto& send = track.sends[k];
        if (send.preFader != preFader)
            continue;

        auto& state = gains.sends[k];
        auto& ramp = state.gain;
        const int bus = findBus(busOwner, send.bus, send.busIndex);
        const bool silent = send.levelCurve == nullptr && !state.automationBlend.isRamping() &&
                            !ramp.isRamping() && juce::exactlyEqual(ramp.getTarget(), 0.0f);

        if (bus < 0 || silent || busState.busInputs.getNumChannels() < 2 * (bus + 1))
        {
            ramp.skip(numSamples);
            state.automationBlend.reset(0.0f);
            continue;
        }

        // Multiplied, then added: never a fused multiply-add (see render()).
        float* const sent[] = {sendScratch.getWritePointer(0), sendScratch.getWritePointer(1)};
        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::copy(sent[channel], scratch.getReadPointer(channel),
                                              numSamples);
        applyAutomatedGain(send.levelCurve.get(), ramp, state.automationBlend, sent, 2, numSamples,
                           context, timelineStart, gains.latency);
        if (state.delay > 0)
            state.line.process(sent, 2, numSamples);

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::add(busState.busInputs.getWritePointer(2 * bus + channel),
                                             sent[channel], numSamples);
    }
}

void Mixer::renderBuses(const Arrangement& arrangement, MixState& state, juce::int64 timelineStart,
                        float* const* mix, int numSamples, const MixContext& context) noexcept
{
    for (std::size_t i = 0; i < arrangement.buses.size(); ++i)
    {
        const auto& bus = arrangement.buses[i];
        auto& gains = state.buses[i];
        const auto channel = static_cast<int>(2 * i);
        float* const channels[] = {state.busInputs.getWritePointer(channel),
                                   state.busInputs.getWritePointer(channel + 1)};

        if (!bus.inserts.isEmpty())
            processChain(bus.inserts, arrangement, channels, numSamples, timelineStart, context,
                         gains.inputLatency, {}, &gains.keys, &state.keyInputs);

        applyPannedGains(bus.automation, gains.left, gains.right, gains.automationBlend, channels,
                         numSamples, context, timelineStart,
                         gains.inputLatency + gains.chainLatency);

        if (bus.meter != nullptr)
        {
            // Refers to the two channels; no allocation for so few channel pointers.
            const juce::AudioBuffer<float> busOutput(channels, 2, numSamples);
            bus.meter->process(busOutput, 0, numSamples);
        }

        if (gains.outputDelay > 0)
            gains.output.process(channels, 2, numSamples);

        juce::FloatVectorOperations::add(mix[0], channels[0], numSamples);
        juce::FloatVectorOperations::add(mix[1], channels[1], numSamples);
    }
}

void Mixer::crossfadeClips(const ArrangementTrack* before, juce::int64 timelineStart,
                           int numSamples, const MixContext& context) noexcept
{
    const int fading = std::min(numSamples, context.crossfadeLength - context.crossfadeDone);
    if (fading <= 0)
        return;

    oldClips.clear(0, 0, fading);
    oldClips.clear(1, 0, fading);
    if (before != nullptr)
        readClips(*before, timelineStart, fading, oldClips);

    const auto fullLength = static_cast<float>(context.crossfadeLength);
    for (int channel = 0; channel < 2; ++channel)
    {
        float* mixed = scratch.getWritePointer(channel);
        const float* old = oldClips.getReadPointer(channel);

        for (int i = 0; i < fading; ++i)
        {
            const float gain = static_cast<float>(context.crossfadeDone + i + 1) / fullLength;
            mixed[i] = old[i] + (mixed[i] - old[i]) * gain;
        }
    }
}

void Mixer::gatherNotes(const ArrangementTrack& track, MixState::TrackGains& gains,
                        juce::int64 timelineStart, int numSamples, const MixContext& context,
                        bool vanishing) noexcept
{
    noteEvents.clear();

    // Notes play while the timeline runs at full level or fades in; a fade-out
    // (stop, pause, a seek) ends them where it starts.
    if (context.timelineRunning && context.fade.step >= 0 && !vanishing)
        gains.notes->play(track, timelineStart, numSamples, noteEvents);
    else
        gains.notes->stop(0, noteEvents);

    // Live input while monitoring says so.
    const bool listens = !vanishing && (track.monitoring == InputMonitoring::on ||
                                        (track.monitoring == InputMonitoring::automatic &&
                                         track.armed));
    if (!listens || context.liveRestarts)
        gains.live->releaseAll(0, noteEvents);
    // Previews play until their track goes or is not heard (muted, another soloed).
    const bool previews = !vanishing && track.heard;
    if (!previews)
        gains.previews->releaseAll(0, noteEvents);

    for (const auto& live : context.live)
    {
        const int offset = live.event.offset - context.inputOffset;
        if (offset < 0 || offset >= numSamples)
            continue;

        auto event = live.event;
        event.offset = offset;
        if (live.device < 0)
        {
            if (previews && live.isPreviewFor(track.id))
                gains.previews->receive(event, noteEvents);
        }
        else if (listens && track.midiInput.accepts(live))
        {
            gains.live->receive(event, noteEvents);
        }
    }

    noteEvents.sort();
}

void Mixer::processChain(const EffectChain& chain, const Arrangement& arrangement,
                         float* const* channels, int numSamples, juce::int64 timelineStart,
                         const MixContext& context, int latency, midi::EventSpan events,
                         std::vector<MixState::Key>* keys,
                         const juce::AudioBuffer<float>* keyInputs) noexcept
{
    for (std::size_t index = 0; index < chain.slots.size(); ++index)
    {
        const auto& slot = chain.slots[index];
        if (slot.instance == nullptr)
            continue;

        // A keyed effect: its audio may wait for the key, or the key for it.
        const float* key[2] = {};
        bool hasKey = false;
        if (keys != nullptr && index < keys->size() && (*keys)[index].source >= 0)
        {
            auto& wait = (*keys)[index];
            if (wait.audioDelay > 0)
                wait.audio.process(channels, 2, numSamples);
            latency += wait.audioDelay;
            if (keyInputs != nullptr && keyInputs->getNumChannels() >= 2 * (wait.source + 1))
            {
                const float* const from[] = {keyInputs->getReadPointer(2 * wait.source),
                                             keyInputs->getReadPointer(2 * wait.source + 1)};
                float* const to[] = {keyScratch.getWritePointer(0), keyScratch.getWritePointer(1)};
                wait.key.process(from, to, 2, numSamples);
                key[0] = to[0];
                key[1] = to[1];
                hasKey = true;
            }
        }

        // Where the audio reaching this effect is on the timeline: behind what is read
        // by the latency of everything before it.
        fx::SlotContext slotContext;
        slotContext.time.tempo = arrangement.tempo;
        slotContext.time.numerator = arrangement.numerator;
        slotContext.time.denominator = arrangement.denominator;
        bool first = true;
        forEachPosition(context, timelineStart, latency, numSamples,
                        [&](int, int, juce::int64 position, bool running) {
                            if (first)
                            {
                                slotContext.time.position = position;
                                slotContext.time.playing = running;
                                first = false;
                            }
                        });

        int breakpointCount = 0;
        if (!slot.automation.empty())
        {
            breakpointCount = findBreakpoints(slot, context, timelineStart, latency, numSamples);
            const auto count = std::min(slot.automation.size(), automationPointers.size());
            int lanes = 0;
            for (std::size_t p = 0; p < count; ++p)
            {
                automationPointers[p] = nullptr;
                const auto* curve = slot.automation[p].get();
                if (curve == nullptr || lanes >= fx::EffectScratch::maximumChangingParameters)
                    continue;

                float* lane = automationLanes.data() + static_cast<std::size_t>(lanes++) *
                                                           static_cast<std::size_t>(scratch.getNumSamples());
                fillCurve(*curve, context, timelineStart, latency, numSamples, lane);
                automationPointers[p] = lane;
            }
            slotContext.automation = std::span<const float* const>(automationPointers.data(), count);
        }

        slotContext.breakpoints = std::span<const int>(slotBreakpoints.data(),
                                                       static_cast<std::size_t>(breakpointCount));

        // The notes go to the instruments (the one at the head of the chain, and one
        // being replaced while it fades out); effects ignore them.
        slotContext.events = events;
        slotContext.sidechain = hasKey ? key : nullptr;

        fx::SlotSettings settings;
        settings.parameters = slot.parameters;
        settings.enabled = slot.enabled;
        settings.revival = slot.revival;
        settings.samples = slot.samplePointers;
        slot.instance->process(channels, numSamples, settings, slotContext, effectScratch);

        latency += slot.instance->getLatency();
    }
}

template <typename Callback>
void Mixer::forEachPosition(const MixContext& context, juce::int64 timelineStart, int latency,
                            int numSamples, Callback&& callback) const noexcept
{
    if (context.history == nullptr)
    {
        callback(0, numSamples,
                 context.timelineRunning ? timelineStart - latency : timelineStart,
                 context.timelineRunning);
        return;
    }

    context.history->forEach(context.stream - latency, numSamples,
                             [&callback](int offset, int length,
                                         const TimelineHistory::Stretch& stretch) {
                                 callback(offset, length, stretch.position,
                                          stretch.kind == TimelineHistory::Kind::playing);
                             });
}

int Mixer::findBreakpoints(const ChainSlot& slot, const MixContext& context,
                           juce::int64 timelineStart, int latency, int numSamples) noexcept
{
    int count = 0;
    const auto add = [&](int offset) noexcept {
        if (offset <= 0 || offset >= numSamples)
            return;
        // Sorted and unique, by insertion (a handful at most).
        int i = count;
        while (i > 0 && slotBreakpoints[static_cast<std::size_t>(i - 1)] > offset)
            --i;
        if ((i > 0 && slotBreakpoints[static_cast<std::size_t>(i - 1)] == offset) ||
            count >= static_cast<int>(slotBreakpoints.size()))
            return;
        for (int j = count; j > i; --j)
            slotBreakpoints[static_cast<std::size_t>(j)] = slotBreakpoints[static_cast<std::size_t>(j - 1)];
        slotBreakpoints[static_cast<std::size_t>(i)] = offset;
        ++count;
    };

    forEachPosition(context, timelineStart, latency, numSamples,
                    [&](int offset, int length, juce::int64 position, bool running) {
                        add(offset); // where the timeline jumps
                        if (!running)
                            return;
                        for (const auto& curve : slot.automation)
                        {
                            if (curve == nullptr)
                                continue;
                            const auto& points = curve->getPoints();
                            auto point = std::lower_bound(points.begin(), points.end(), position,
                                                          [](const AutomationPoint& p, juce::int64 at) {
                                                              return p.position < at;
                                                          });
                            for (; point != points.end() && point->position < position + length; ++point)
                                add(offset + static_cast<int>(point->position - position));
                        }
                    });
    return count;
}

void Mixer::fillCurve(const AutomationCurve& curve, const MixContext& context,
                      juce::int64 timelineStart, int latency, int numSamples,
                      float* values) const noexcept
{
    forEachPosition(context, timelineStart, latency, numSamples,
                    [&](int offset, int length, juce::int64 position, bool running) {
                        if (running)
                            curve.fill(position, length, values + offset);
                        else
                            std::fill(values + offset, values + offset + length,
                                      curve.valueAt(position));
                    });
}

void Mixer::applyPannedGains(const GainAutomation& automation, dsp::GainRamp& left,
                             dsp::GainRamp& right, dsp::GainRamp& blend, float* const* channels,
                             int numSamples, const MixContext& context, juce::int64 timelineStart,
                             int latency) noexcept
{
    if (!automation.isActive())
    {
        blend.reset(0.0f);
        left.apply(channels, 1, numSamples);
        right.apply(channels + 1, 1, numSamples);
        return;
    }

    float* const leftGain = leftGains.data();
    float* const rightGain = rightGains.data();

    if (automation.volumeCurve != nullptr)
    {
        fillCurve(*automation.volumeCurve, context, timelineStart, latency, numSamples, leftGain);
        for (int i = 0; i < numSamples; ++i)
            leftGain[i] = dsp::faderGain(leftGain[i]);
    }
    else
    {
        std::fill(leftGain, leftGain + numSamples, automation.volume);
    }

    if (automation.panCurve != nullptr)
    {
        float* const pans = curveScratch.data();
        fillCurve(*automation.panCurve, context, timelineStart, latency, numSamples, pans);
        for (int i = 0; i < numSamples; ++i)
        {
            const auto gains = dsp::panGains(2.0 * static_cast<double>(pans[i]) - 1.0);
            rightGain[i] = leftGain[i] * gains.right;
            leftGain[i] *= gains.left;
        }
    }
    else
    {
        const auto gains = dsp::panGains(static_cast<double>(automation.pan));
        for (int i = 0; i < numSamples; ++i)
        {
            rightGain[i] = leftGain[i] * gains.right;
            leftGain[i] *= gains.left;
        }
    }

    // Automation that starts (or comes back) is reached from the fixed gains, which
    // go on moving meanwhile.
    blend.setTarget(1.0f, gainRampLength);
    const bool blending = blend.isRamping();
    if (blending)
    {
        float* const amount = gainScratch.data();
        float* const fixed = curveScratch.data();
        blend.fill(amount, numSamples);
        for (auto [ramp, gain] : {std::pair{&left, leftGain}, std::pair{&right, rightGain}})
        {
            ramp->fill(fixed, numSamples);
            for (int i = 0; i < numSamples; ++i)
                gain[i] = fixed[i] + (gain[i] - fixed[i]) * amount[i];
        }
    }

    for (int i = 0; i < numSamples; ++i)
    {
        channels[0][i] *= leftGain[i];
        channels[1][i] *= rightGain[i];
    }

    // When automation stops, the fixed gains ramp on from where it left them.
    if (!blending)
    {
        left.reset(leftGain[numSamples - 1]);
        right.reset(rightGain[numSamples - 1]);
    }
}

void Mixer::applyAutomatedGain(const AutomationCurve* curve, dsp::GainRamp& gain,
                               dsp::GainRamp& blend, float* const* channels, int numChannels,
                               int numSamples, const MixContext& context,
                               juce::int64 timelineStart, int latency) noexcept
{
    if (curve == nullptr)
    {
        blend.reset(0.0f);
        gain.apply(channels, numChannels, numSamples);
        return;
    }

    float* const gains = leftGains.data();
    fillCurve(*curve, context, timelineStart, latency, numSamples, gains);
    for (int i = 0; i < numSamples; ++i)
        gains[i] = dsp::faderGain(gains[i]);

    blend.setTarget(1.0f, gainRampLength);
    const bool blending = blend.isRamping();
    if (blending)
    {
        float* const amount = gainScratch.data();
        float* const fixed = curveScratch.data();
        blend.fill(amount, numSamples);
        gain.fill(fixed, numSamples);
        for (int i = 0; i < numSamples; ++i)
            gains[i] = fixed[i] + (gains[i] - fixed[i]) * amount[i];
    }

    for (int channel = 0; channel < numChannels; ++channel)
        for (int i = 0; i < numSamples; ++i)
            channels[channel][i] *= gains[i];

    if (!blending)
        gain.reset(gains[numSamples - 1]);
}

void Mixer::readInput(const ArrangementTrack& track, const MixContext& context,
                      int numSamples) noexcept
{
    const float* left = context.inputs->channel(track.inputChannel);
    const float* right =
        track.numInputChannels > 1 ? context.inputs->channel(track.inputChannel + 1) : left;

    float* const destination[] = {inputScratch.getWritePointer(0), inputScratch.getWritePointer(1)};
    const float* const sources[] = {left, right};

    for (int channel = 0; channel < 2; ++channel)
    {
        if (sources[channel] != nullptr)
            juce::FloatVectorOperations::copy(destination[channel],
                                              sources[channel] + context.inputOffset, numSamples);
        else
            juce::FloatVectorOperations::clear(destination[channel], numSamples);
    }
}

void Mixer::readClips(const ArrangementTrack& track, juce::int64 timelineStart, int numSamples,
                      juce::AudioBuffer<float>& destination) noexcept
{
    float* const channels[] = {destination.getWritePointer(0), destination.getWritePointer(1)};
    const juce::int64 timelineEnd = timelineStart + numSamples;

    // The first segment that ends after timelineStart: segments are sorted and
    // disjoint, so their ends are sorted too.
    const auto first = std::partition_point(
        track.segments.begin(), track.segments.end(),
        [timelineStart](const ClipSegment& segment) { return segment.end <= timelineStart; });

    for (auto segment = first; segment != track.segments.end() && segment->start < timelineEnd;
         ++segment)
    {
        readSegment(*segment, timelineStart, timelineEnd, channels[0], channels[1]);
    }

    // What crossfading clips let through from below.
    for (const auto& piece : track.underneath)
    {
        if (piece.end <= timelineStart || piece.start >= timelineEnd)
            continue;
        const juce::int64 from = std::max(piece.start, timelineStart);
        const auto offset = static_cast<int>(from - timelineStart);
        const auto length = static_cast<int>(std::min(piece.end, timelineEnd) - from);
        float* const added[] = {underScratch.getWritePointer(0), underScratch.getWritePointer(1)};
        readSegment(piece, from, from + length, added[0], added[1]);
        juce::FloatVectorOperations::add(channels[0] + offset, added[0], length);
        juce::FloatVectorOperations::add(channels[1] + offset, added[1], length);
    }
}

} // namespace daw::engine
