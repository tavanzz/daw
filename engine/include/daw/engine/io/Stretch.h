#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <functional>

namespace daw::engine::io
{
/** How much slower (above 1) or faster (below 1) a file can be made to play. */
constexpr double minimumStretch = 0.5;
constexpr double maximumStretch = 2.0;

/** The frames a file of inputFrames has once stretched. */
[[nodiscard]] juce::int64 stretchedLength(juce::int64 inputFrames, double stretch) noexcept;

/** Writes source, made to last stretch times as long at the same pitch, into target: a
    32-bit float WAV at the source's rate, exactly stretchedLength() long, its first sample
    the source's first (Signalsmith Stretch, seeded, so the same input gives the same
    file). Of more than two channels, the first two are kept. progress is told 0..1 and returning false stops it.
    On failure nothing is left at target. Not for the audio thread: reads and writes the
    whole file, in pieces. */
[[nodiscard]] juce::Result stretchFile(const juce::File& source, const juce::File& target,
                                       double stretch,
                                       const std::function<bool(double)>& progress = {});
} // namespace daw::engine::io
