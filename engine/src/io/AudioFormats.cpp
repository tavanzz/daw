#include "daw/engine/io/AudioFormats.h"

#include <algorithm>
#include <cstring>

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

juce::int64 countMp3Samples(const juce::File& file)
{
    juce::FileInputStream input(file);
    if (input.failedToOpen())
        return 0;
    juce::BufferedInputStream stream(input, 65536);
    const juce::int64 size = input.getTotalLength();

    juce::uint8 header[10] = {};
    juce::int64 position = 0;
    if (stream.read(header, 10) == 10 && std::memcmp(header, "ID3", 3) == 0)
        position = 10 + ((header[6] & 0x7f) << 21) + ((header[7] & 0x7f) << 14)
                   + ((header[8] & 0x7f) << 7) + (header[9] & 0x7f);

    // Layer III only, by the MPEG version's tables (kbit/s; Hz).
    constexpr int bitrates1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    constexpr int bitrates2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    constexpr int rates[] = {44100, 48000, 32000};

    juce::int64 samples = 0;
    while (position + 4 <= size)
    {
        stream.setPosition(position);
        if (stream.read(header, 4) != 4)
            break;
        const int version = (header[1] >> 3) & 3; // 3: MPEG-1, 2: MPEG-2, 0: MPEG-2.5
        const int bitrate = header[2] >> 4;
        const int rate = (header[2] >> 2) & 3;
        if (header[0] != 0xff || (header[1] & 0xe0) != 0xe0 || version == 1
            || ((header[1] >> 1) & 3) != 1 || bitrate == 0 || bitrate == 15 || rate == 3)
        {
            ++position; // not a frame: look on
            continue;
        }
        const bool first = version == 3;
        const int hertz = rates[rate] / (first ? 1 : version == 2 ? 2 : 4);
        const int kilobits = first ? bitrates1[bitrate] : bitrates2[bitrate];
        position += (first ? 144 : 72) * kilobits * 1000 / hertz + ((header[2] >> 1) & 1);
        samples += first ? 1152 : 576;
    }
    return samples;
}

juce::int64 lengthToRead(const juce::File& file, const juce::AudioFormatReader& reader)
{
    if (needsConversion(file))
        if (const auto counted = countMp3Samples(file); counted > 0)
            return counted;
    return reader.lengthInSamples;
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
        const auto total = lengthToRead(source, *reader);
        for (juce::int64 done = 0; done < total; done += blockLength)
        {
            const auto length = static_cast<int>(std::min<juce::int64>(blockLength, total - done));
            block.clear();
            // An MP3's last frames may give nothing (a header frame holds no audio).
            if (!reader->read(&block, 0, length, done, true, true) && done + length < total)
                return failed;
            if (!writer->writeFromAudioSampleBuffer(block, 0, length))
                return failed;
        }
    }

    return temporary.overwriteTargetFileWithTemporary() ? juce::Result::ok() : failed;
}
} // namespace daw::engine::io
