#include "daw/engine/Arrangement.h"

#include <algorithm>
#include <bit>

namespace daw::engine
{

namespace
{

struct Interval
{
    juce::int64 start = 0;
    juce::int64 end = 0;
};

// Parts of [start, end) not covered by any interval of covered (sorted, disjoint).
std::vector<Interval> uncovered(juce::int64 start, juce::int64 end,
                                const std::vector<Interval>& covered)
{
    std::vector<Interval> parts;
    juce::int64 position = start;

    for (const auto& interval : covered)
    {
        if (interval.end <= position)
            continue;
        if (interval.start >= end)
            break;
        if (interval.start > position)
            parts.push_back({position, interval.start});
        position = std::max(position, interval.end);
        if (position >= end)
            break;
    }

    if (position < end)
        parts.push_back({position, end});

    return parts;
}

// Adds [start, end) to covered, keeping it sorted and disjoint.
void cover(std::vector<Interval>& covered, juce::int64 start, juce::int64 end)
{
    std::vector<Interval> merged;
    merged.reserve(covered.size() + 1);
    bool placed = false;

    for (const auto& interval : covered)
    {
        if (interval.end < start || placed)
        {
            merged.push_back(interval);
            continue;
        }

        if (interval.start > end)
        {
            merged.push_back({start, end});
            merged.push_back(interval);
            placed = true;
            continue;
        }

        start = std::min(start, interval.start);
        end = std::max(end, interval.end);
    }

    if (!placed)
        merged.push_back({start, end});

    covered = std::move(merged);
}

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) noexcept
{
    // FNV-1a over the 8 bytes of value.
    for (int byte = 0; byte < 8; ++byte)
    {
        hash ^= (value >> (8 * byte)) & 0xff;
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

} // namespace

float ControllerLane::valueAt(juce::int64 position) const noexcept
{
    const auto after = std::upper_bound(steps.begin(), steps.end(), position,
                                        [](juce::int64 p, const ControllerStep& step) {
                                            return p < step.position;
                                        });
    return after == steps.begin() ? midi::restValue(type, number) : std::prev(after)->value;
}

float ControllerLane::valueBefore(juce::int64 position) const noexcept
{
    return valueAt(position - 1);
}

int EffectChain::getLatency() const noexcept
{
    int latency = 0;
    for (const auto& slot : slots)
        latency += slot.instance != nullptr ? slot.instance->getLatency() : 0;
    return latency;
}

void Arrangement::updateLayoutHash() noexcept
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;

    for (auto& track : tracks)
    {
        std::uint64_t trackHash = 0xcbf29ce484222325ULL;
        for (const auto& segment : track.segments)
        {
            const auto source = reinterpret_cast<std::uintptr_t>(segment.source);
            trackHash = mix(trackHash, static_cast<std::uint64_t>(source));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.start));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.end));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.sourceStart));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.fadeInLength));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.fadeOutLength));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(segment.gain)));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.clipStart));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.clipFadeIn));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.clipEnd));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.clipFadeOut));
        }

        track.layoutHash = trackHash;
        hash = mix(hash, static_cast<std::uint64_t>(track.id));
        hash = mix(hash, trackHash);
    }

    layoutHash = hash;
}

bool Arrangement::hasEffects() const noexcept
{
    return !masterInserts.isEmpty() ||
           std::any_of(tracks.begin(), tracks.end(),
                       [](const ArrangementTrack& track) { return !track.inserts.isEmpty(); }) ||
           std::any_of(buses.begin(), buses.end(),
                       [](const ArrangementBus& bus) { return !bus.inserts.isEmpty(); });
}

bool isArrangementReady(const Arrangement& arrangement, juce::int64 position,
                        juce::int64 length) noexcept
{
    const juce::int64 end = position + length;

    for (const auto& track : arrangement.tracks)
    {
        const auto first = std::partition_point(
            track.segments.begin(), track.segments.end(),
            [position](const ClipSegment& segment) { return segment.end <= position; });

        for (auto segment = first; segment != track.segments.end() && segment->start < end;
             ++segment)
        {
            const auto from = std::max(segment->start, position);
            const auto to = std::min(segment->end, end);
            const auto sourceFrom = segment->sourceStart + (from - segment->start);
            if (segment->source != nullptr && !segment->source->isReady(sourceFrom, to - from))
                return false;
        }
    }

    return true;
}

std::vector<ClipSegment> flattenClips(std::span<const ClipPlacement> clips, int fadeLength)
{
    std::vector<ClipSegment> segments;
    std::vector<Interval> covered;

    // From the top down: each clip is heard where nothing above it is.
    for (auto clip = clips.rbegin(); clip != clips.rend(); ++clip)
    {
        if (clip->end <= clip->start)
            continue;

        for (const auto& part : uncovered(clip->start, clip->end, covered))
        {
            if (clip->source == nullptr)
                continue;

            segments.push_back({clip->source.get(), part.start, part.end,
                                clip->sourceStart + (part.start - clip->start), 0, 0, clip->gain,
                                clip->fadeIn > 0 ? clip->start : 0, clip->fadeIn,
                                clip->fadeOut > 0 ? clip->end : 0, clip->fadeOut});
        }

        cover(covered, clip->start, clip->end);
    }

    std::sort(segments.begin(), segments.end(),
              [](const ClipSegment& a, const ClipSegment& b) { return a.start < b.start; });

    // What goes straight on is one segment: a fade there would be heard as a dip.
    std::vector<ClipSegment> joined;
    for (const auto& segment : segments)
    {
        if (!joined.empty())
        {
            auto& last = joined.back();
            if (last.source == segment.source && last.end == segment.start
                && last.sourceStart + (last.end - last.start) == segment.sourceStart
                && last.gain == segment.gain && last.clipFadeOut == 0 && segment.clipFadeIn == 0)
            {
                last.end = segment.end;
                last.clipEnd = segment.clipEnd;
                last.clipFadeOut = segment.clipFadeOut;
                continue;
            }
        }
        joined.push_back(segment);
    }

    for (auto& segment : joined)
    {
        // Natural edges: the first and last sample of the file.
        const juce::int64 length = segment.end - segment.start;
        const bool cutStart = segment.sourceStart > 0;
        const bool cutEnd = segment.sourceStart + length < segment.source->getLength();
        const juce::int64 room = cutStart && cutEnd ? length / 2 : length;
        const auto fade = static_cast<int>(std::min<juce::int64>(fadeLength, room));
        // A fade of the clip's own that starts here does the edge's work.
        segment.fadeInLength = cutStart && !(segment.clipFadeIn > 0 && segment.clipStart == segment.start)
                                   ? fade
                                   : 0;
        segment.fadeOutLength = cutEnd && !(segment.clipFadeOut > 0 && segment.clipEnd == segment.end)
                                    ? fade
                                    : 0;
    }
    return joined;
}

} // namespace daw::engine
