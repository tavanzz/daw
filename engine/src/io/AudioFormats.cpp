#include "daw/engine/io/AudioFormats.h"

#include <algorithm>

namespace daw::engine::io
{
void registerStreamableFormats(juce::AudioFormatManager& formats)
{
    formats.registerFormat(new juce::WavAudioFormat(), true);
    formats.registerFormat(new juce::AiffAudioFormat(), false);
    formats.registerFormat(new juce::FlacAudioFormat(), false);
}

void registerAudioFormats(juce::AudioFormatManager& formats)
{
    registerStreamableFormats(formats);
    formats.registerFormat(new juce::MP3AudioFormat(), false);
}

bool needsConversion(const juce::File& file)
{
    return file.hasFileExtension("mp3");
}

juce::Result convertToWav(const juce::File& source, const juce::File& target)
{
    const auto quotedName = "\"" + source.getFileName() + "\"";

    juce::AudioFormatManager formats;
    registerAudioFormats(formats);
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(source));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0
        || reader->lengthInSamples <= 0)
        return juce::Result::fail(quotedName + " could not be read: it may be damaged.");

    if (!target.getParentDirectory().createDirectory())
        return juce::Result::fail("The folder for " + quotedName + " could not be made.");

    juce::TemporaryFile temporary(target);
    const auto failed = juce::Result::fail(quotedName + " could not be converted: check the "
                                                        "free space on the disk.");
    {
        std::unique_ptr<juce::OutputStream> stream = temporary.getFile().createOutputStream();
        if (stream == nullptr)
            return failed;

        juce::WavAudioFormat wav;
        const auto writer = wav.createWriterFor(
            stream, juce::AudioFormatWriterOptions{}
                        .withSampleRate(reader->sampleRate)
                        .withNumChannels(static_cast<int>(reader->numChannels))
                        .withBitsPerSample(32)
                        .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer == nullptr)
            return failed;

        constexpr int blockLength = 65536;
        juce::AudioBuffer<float> block(static_cast<int>(reader->numChannels), blockLength);
        for (juce::int64 done = 0; done < reader->lengthInSamples; done += blockLength)
        {
            const auto length = static_cast<int>(
                std::min<juce::int64>(blockLength, reader->lengthInSamples - done));
            if (!reader->read(&block, 0, length, done, true, true)
                || !writer->writeFromAudioSampleBuffer(block, 0, length))
                return failed;
        }
    }

    return temporary.overwriteTargetFileWithTemporary() ? juce::Result::ok() : failed;
}
} // namespace daw::engine::io
