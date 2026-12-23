#include "daw/engine/io/Stretch.h"

#include "daw/engine/io/AudioFormats.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <signalsmith-stretch/signalsmith-stretch.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace daw::engine::io
{

namespace
{
constexpr long seed = 1; // fixed: the same file must come out every time
constexpr int chunk = 65536;

// Channel pointers from a position on, as the stretcher takes them.
struct Channels
{
    juce::AudioBuffer<float>& buffer;
    const float* operator[](int channel) const { return buffer.getReadPointer(channel); }
};
struct Out
{
    juce::AudioBuffer<float>& buffer;
    float* operator[](int channel) { return buffer.getWritePointer(channel); }
};
} // namespace

juce::int64 stretchedLength(juce::int64 inputFrames, double stretch) noexcept
{
    return static_cast<juce::int64>(std::llround(static_cast<double>(inputFrames) * stretch));
}

juce::Result stretchFile(const juce::File& source, const juce::File& target, double stretch,
                         const std::function<bool(double)>& progress)
{
    const auto quotedName = "\"" + source.getFileName() + "\"";
    if (!(stretch >= minimumStretch && stretch <= maximumStretch))
        return juce::Result::fail(quotedName + " cannot be stretched that much.");

    juce::AudioFormatManager formats;
    registerStreamableFormats(formats);
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(source));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0
        || reader->numChannels < 1)
        return juce::Result::fail(quotedName + " could not be read: it may be damaged.");

    if (!target.getParentDirectory().createDirectory())
        return juce::Result::fail("The folder for " + quotedName + " could not be made.");

    const juce::ScopedNoDenormals noDenormals;
    // Of a file with more channels, the first two: the ones a track plays.
    const int channels = std::min(2, static_cast<int>(reader->numChannels));
    signalsmith::stretch::SignalsmithStretch<float> stretcher(seed);
    stretcher.presetDefault(channels, static_cast<float>(reader->sampleRate));

    const auto inputFrames = reader->lengthInSamples;
    const auto wanted = std::max<juce::int64>(1, stretchedLength(inputFrames, stretch));

    // A file shorter than the stretcher needs to start is followed by silence, and what
    // the silence becomes is cut off.
    const auto needed = static_cast<juce::int64>(
        2 * stretcher.outputSeekLength(static_cast<float>(1.0 / stretch)));
    const auto paddedIn = std::max(inputFrames, needed);
    const auto paddedOut = paddedIn == inputFrames ? wanted : stretchedLength(paddedIn, stretch);
    const auto rate = static_cast<float>(static_cast<double>(paddedIn) / static_cast<double>(paddedOut));

    juce::TemporaryFile temporary(target);
    const auto failed = juce::Result::fail(quotedName + " could not be stretched: check the free "
                                                        "space on the disk.");
    {
        std::unique_ptr<juce::OutputStream> stream = temporary.getFile().createOutputStream();
        if (stream == nullptr)
            return failed;
        juce::WavAudioFormat wav;
        const auto writer = wav.createWriterFor(
            stream, juce::AudioFormatWriterOptions{}
                        .withSampleRate(reader->sampleRate)
                        .withNumChannels(channels)
                        .withBitsPerSample(32)
                        .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer == nullptr)
            return failed;

        juce::AudioBuffer<float> input;
        juce::int64 position = 0;
        const auto readNext = [&](int length)
        {
            input.setSize(channels, length, false, false, true);
            input.clear();
            const auto available = static_cast<int>(std::clamp<juce::int64>(inputFrames - position, 0, length));
            const bool ok = available == 0 || reader->read(&input, 0, available, position, true, true);
            position += length;
            return ok;
        };
        juce::int64 written = 0;
        const auto write = [&](juce::AudioBuffer<float>& output, int length)
        {
            const auto keep = static_cast<int>(std::clamp<juce::int64>(wanted - written, 0, length));
            written += keep;
            return keep == 0 || writer->writeFromAudioSampleBuffer(output, 0, keep);
        };

        // The start: the stretcher reads ahead, so that its first output is the file's
        // first sample.
        const int seekLength = static_cast<int>(stretcher.outputSeekLength(rate));
        if (!readNext(seekLength))
            return failed;
        stretcher.outputSeek(Channels{input}, seekLength);

        const auto lastPart = static_cast<juce::int64>(static_cast<float>(seekLength) / rate);
        const auto body = paddedOut - lastPart; // what comes of the input still unread
        const auto bodyIn = paddedIn - seekLength;
        juce::AudioBuffer<float> output;
        juce::int64 doneOut = 0;
        juce::int64 doneIn = 0;
        while (doneOut < body)
        {
            const auto length = static_cast<int>(std::min<juce::int64>(chunk, body - doneOut));
            // Cumulative, so that rounding never adds up.
            const auto inputEnd = static_cast<juce::int64>(std::llround(
                static_cast<double>(bodyIn) * static_cast<double>(doneOut + length) / static_cast<double>(body)));
            const auto inputLength = static_cast<int>(inputEnd - doneIn);
            if (!readNext(inputLength))
                return failed;
            output.setSize(channels, length, false, false, true);
            stretcher.process(Channels{input}, inputLength, Out{output}, length);
            if (!write(output, length))
                return failed;
            doneOut += length;
            doneIn = inputEnd;
            if (progress && !progress(static_cast<double>(doneOut) / static_cast<double>(paddedOut)))
                return juce::Result::fail("Stretching " + quotedName + " was stopped.");
        }

        const auto tail = static_cast<int>(paddedOut - doneOut);
        output.setSize(channels, tail, false, false, true);
        output.clear();
        Out out{output};
        stretcher.flush(out, tail, rate);
        if (!write(output, tail) || written != wanted)
            return failed;
    }

    return temporary.overwriteTargetFileWithTemporary() ? juce::Result::ok() : failed;
}
} // namespace daw::engine::io
