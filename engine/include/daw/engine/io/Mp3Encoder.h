#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace daw::engine::io
{
/** The bit rates MP3 exports offer, in kbit/s. */
inline constexpr int mp3Bitrates[] = {128, 192, 256, 320};

/** The "lame" program shipped next to the running program (cmake/Lame.cmake). It may not
    be there: a copy built or packaged without it. */
[[nodiscard]] juce::File defaultMp3Encoder();

struct Mp3Result
{
    juce::Result result = juce::Result::ok();
    bool cancelled = false;
};

/**
    Encodes a WAV file (44.1 or 48 kHz) as an MP3 of constant bit rate with the "lame"
    program, run apart from the app. target is replaced only once the whole MP3 is
    written. keepGoing is asked while it runs; false stops it (the result then fails
    with cancelled). Not for the audio or message thread: waits for the program.
*/
[[nodiscard]] Mp3Result encodeMp3(const juce::File& encoder, const juce::File& wav,
                                  const juce::File& target, int kilobitsPerSecond,
                                  const std::function<bool()>& keepGoing = {});
} // namespace daw::engine::io
