#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace daw::engine::io
{
/** The formats a clip can stream: WAV, AIFF and FLAC, all exact in length and seeking. */
void registerStreamableFormats(juce::AudioFormatManager& formats);

/** Those and MP3, for sounds decoded whole and for converting. */
void registerAudioFormats(juce::AudioFormatManager& formats);

/** Whether a file is converted to WAV when imported as a clip: an MP3 states its length
    only roughly and seeking in it is not exact, so none is streamed. */
[[nodiscard]] bool needsConversion(const juce::File& file);

/** The samples of an MP3, counted frame by frame: without a VBR header its length is only
    guessed from its size, short or long. 0 if no frame is found. */
[[nodiscard]] juce::int64 countMp3Samples(const juce::File& file);

/** How many samples to read from reader, opened on file: its length, but for an MP3 the
    frames counted. Reading may fail within the last frames of one. */
[[nodiscard]] juce::int64 lengthToRead(const juce::File& file, const juce::AudioFormatReader& reader);

/** Writes the audio of source into target as a 32-bit float WAV (a decoded MP3 may pass
    full scale) at its own rate. On failure nothing is left at target. Not for the audio
    thread: reads and writes the whole file. */
[[nodiscard]] juce::Result convertToWav(const juce::File& source, const juce::File& target);
} // namespace daw::engine::io
