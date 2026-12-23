#include "daw/controller/ClipEditing.h"

#include <algorithm>

namespace daw::controller
{

Snapper::Snapper(const model::Grid& gridToSnapTo)
    : grid(gridToSnapTo)
{
}

model::Ticks Snapper::operator()(model::Ticks position) const noexcept
{
    return grid ? grid->snap(position) : position;
}

model::Ticks Snapper::lineAtOrBefore(model::Ticks position) const noexcept
{
    return grid ? grid->lineAtOrBefore(position) : position;
}

model::Ticks Snapper::lineAfter(model::Ticks position) const noexcept
{
    return grid ? grid->lineAfter(position) : position + 1;
}

model::Ticks movedPosition(model::Ticks originalPosition, model::Ticks pointerDelta,
                           const Snapper& snap) noexcept
{
    return std::max(model::Ticks{0}, snap(originalPosition + pointerDelta));
}

model::ClipBounds trimmedStart(const model::ClipBounds& original, model::Ticks newStart,
                               const Snapper& snap) noexcept
{
    if (!original.length)
        return original;

    const model::Ticks end = original.position + *original.length;
    const model::Ticks fileStart = original.position - original.offset;
    const model::Ticks earliest = std::max(model::Ticks{0}, fileStart);
    const model::Ticks latest = end - minimumTrimmedLength;

    if (latest < earliest)
        return original;

    const model::Ticks start = std::clamp(snap(newStart), earliest, latest);
    return {start, original.offset + (start - original.position), end - start};
}

model::ClipBounds trimmedEnd(const model::ClipBounds& original, model::Ticks newEnd,
                             std::optional<model::Ticks> fileLength, const Snapper& snap) noexcept
{
    if (!original.length)
        return original;

    const model::Ticks earliest = original.position + minimumTrimmedLength;
    model::Ticks end = std::max(snap(newEnd), earliest);

    if (fileLength)
        end = std::min(end, original.position + (*fileLength - original.offset));

    return {original.position, original.offset, std::max(model::Clip::minimumLength,
                                                          end - original.position)};
}

double stretchedEnd(const model::ClipBounds& original, double originalStretch, model::Ticks newEnd,
                    const Snapper& snap) noexcept
{
    if (!original.length || *original.length <= 0)
        return originalStretch;
    const auto end = std::max(snap(newEnd), original.position + minimumTrimmedLength);
    const auto factor = static_cast<double>(end - original.position) / static_cast<double>(*original.length);
    return std::clamp(originalStretch * factor, model::Clip::minimumStretch, model::Clip::maximumStretch);
}

std::optional<TempoFit> fitToTempo(double fileSeconds, double projectTempo,
                                   double quartersPerBar) noexcept
{
    if (!(fileSeconds > 0.0 && projectTempo > 0.0 && quartersPerBar > 0.0))
        return std::nullopt;

    std::optional<TempoFit> best;
    for (int bars = 1; bars <= 64; bars *= 2)
    {
        const double tempo = bars * quartersPerBar * 60.0 / fileSeconds;
        const double stretch = tempo / projectTempo;
        if (tempo < 70.0 || tempo > 180.0 || stretch < model::Clip::minimumStretch
            || stretch > model::Clip::maximumStretch)
            continue;
        if (!best || std::abs(std::log(stretch)) < std::abs(std::log(best->stretch)))
            best = TempoFit{bars, tempo, stretch};
    }
    return best;
}

} // namespace daw::controller
