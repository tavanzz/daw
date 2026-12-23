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
        const auto addSegment = [&trackHash](const ClipSegment& segment) {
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
            trackHash = mix(trackHash, static_cast<std::uint64_t>((segment.equalPowerIn ? 1 : 0)
                                                                 | (segment.equalPowerOut ? 2 : 0)
                                                                 | (segment.underFadesIn ? 4 : 0)));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.underStart));
            trackHash = mix(trackHash, static_cast<std::uint64_t>(segment.underLength));
        };
        std::for_each(track.segments.begin(), track.segments.end(), addSegment);
        std::for_each(track.underneath.begin(), track.underneath.end(), addSegment);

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

        for (const auto& piece : track.underneath)
        {
            const auto from = std::max(piece.start, position);
            const auto to = std::min(piece.end, end);
            if (from < to && piece.source != nullptr
                && !piece.source->isReady(piece.sourceStart + (from - piece.start), to - from))
                return false;
        }
    }

    return true;
}

namespace
{
ClipSegment segmentOf(const ClipPlacement& clip, const Interval& part)
{
    return {clip.source.get(), part.start, part.end,
            clip.sourceStart + (part.start - clip.start), 0, 0, clip.gain,
            clip.fadeIn > 0 ? clip.start : 0, clip.fadeIn,
            clip.fadeOut > 0 ? clip.end : 0, clip.fadeOut};
}

// Whether one of clips[0 .. below) with audio lies under the fade region. A clip's fade
// there is a crossfade, the same for every piece of the clip.
bool crosses(std::span<const ClipPlacement> clips, std::size_t below, Interval region)
{
    return std::any_of(clips.begin(), clips.begin() + static_cast<std::ptrdiff_t>(below),
                       [region](const ClipPlacement& clip) {
                           return clip.source != nullptr && clip.start < region.end
                                  && clip.end > region.start;
                       });
}

ClipSegment segmentOf(std::span<const ClipPlacement> clips, std::size_t index,
                      const Interval& part, bool crossfading)
{
    const auto& clip = clips[index];
    auto segment = segmentOf(clip, part);
    if (crossfading)
    {
        segment.equalPowerIn = clip.fadeIn > 0
                               && crosses(clips, index, {clip.start, clip.start + clip.fadeIn});
        segment.equalPowerOut =
            clip.fadeOut > 0 && crosses(clips, index, {clip.end - clip.fadeOut, clip.end});
    }
    return segment;
}

// What is heard of clips[0 .. below) in region, where nothing above (covered) is: the
// pieces under one fade of a clip.
std::vector<ClipSegment> piecesBelow(std::span<const ClipPlacement> clips, std::size_t below,
                                     Interval region, std::vector<Interval> covered)
{
    std::vector<ClipSegment> pieces;
    for (std::size_t i = below; i-- > 0;)
    {
        const auto& clip = clips[i];
        const Interval overlap{std::max(region.start, clip.start), std::min(region.end, clip.end)};
        if (overlap.end <= overlap.start)
            continue;
        for (const auto& part : uncovered(overlap.start, overlap.end, covered))
            if (clip.source != nullptr)
                pieces.push_back(segmentOf(clips, i, part, true));
        cover(covered, overlap.start, overlap.end);
    }
    return pieces;
}

// Whether next plays the audio that first stops at.
bool goesOn(const ClipSegment& first, const ClipSegment& next) noexcept
{
    return first.source == next.source && first.end == next.start && first.gain == next.gain
           && first.sourceStart + (first.end - first.start) == next.sourceStart;
}
} // namespace

std::vector<ClipSegment> flattenClips(std::span<const ClipPlacement> clips, int fadeLength,
                                      std::vector<ClipSegment>* underneath)
{
    std::vector<ClipSegment> segments;
    std::vector<ClipSegment> under;
    std::vector<Interval> covered;

    // From the top down: each clip is heard where nothing above it is.
    for (auto index = clips.size(); index-- > 0;)
    {
        const auto& clip = clips[index];
        if (clip.end <= clip.start)
            continue;

        // Its own fades over clips below let them through, fading the other way.
        if (underneath != nullptr && clip.source != nullptr)
            for (const bool atStart : {true, false})
            {
                const auto length = atStart ? clip.fadeIn : clip.fadeOut;
                if (length <= 0)
                    continue;
                const Interval region = atStart ? Interval{clip.start, clip.start + length}
                                                : Interval{clip.end - length, clip.end};
                for (auto piece : piecesBelow(clips, index, region, covered))
                {
                    piece.underStart = atStart ? clip.start : clip.end;
                    piece.underLength = length;
                    piece.underFadesIn = !atStart;
                    under.push_back(piece);
                }
            }

        if (clip.source != nullptr)
            for (const auto& part : uncovered(clip.start, clip.end, covered))
                segments.push_back(segmentOf(clips, index, part, underneath != nullptr));

        cover(covered, clip.start, clip.end);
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
            if (goesOn(last, segment) && last.clipFadeOut == 0 && segment.clipFadeIn == 0)
            {
                last.end = segment.end;
                last.clipEnd = segment.clipEnd;
                last.clipFadeOut = segment.clipFadeOut;
                last.equalPowerOut = segment.equalPowerOut;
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
        // Where it goes on underneath a fade above, there is nothing to soften.
        for (const auto& piece : under)
        {
            if (goesOn(segment, piece))
                segment.fadeOutLength = 0;
            if (goesOn(piece, segment))
                segment.fadeInLength = 0;
        }
    }

    for (auto& piece : under)
    {
        const juce::int64 length = piece.end - piece.start;
        const auto fade = static_cast<int>(std::min<juce::int64>(fadeLength, length / 2));
        // At the far end of the fade above the piece is silent already.
        const bool startsSilent = piece.underFadesIn && piece.start == piece.underStart - piece.underLength;
        const bool endsSilent = !piece.underFadesIn && piece.end == piece.underStart + piece.underLength;
        const auto continued = [&](bool atStart) {
            return std::any_of(joined.begin(), joined.end(), [&](const ClipSegment& segment) {
                return atStart ? goesOn(segment, piece) : goesOn(piece, segment);
            });
        };
        if (piece.sourceStart > 0 && !startsSilent && !continued(true))
            piece.fadeInLength = fade;
        if (piece.sourceStart + length < piece.source->getLength() && !endsSilent && !continued(false))
            piece.fadeOutLength = fade;
    }
    if (underneath != nullptr)
        *underneath = std::move(under);
    return joined;
}

} // namespace daw::engine
