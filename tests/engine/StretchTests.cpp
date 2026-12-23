#include "daw/engine/io/Stretch.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>

using daw::test::AudioFileType;
using daw::test::TemporaryDirectory;
namespace io = daw::engine::io;

namespace
{
constexpr double rate = 48000.0;
constexpr double frequency = 440.0;

// Silence, then a tone from a tenth of a second on.
juce::File writeBurst(const TemporaryDirectory& directory, int frames, int onset)
{
    juce::AudioBuffer<float> audio(2, frames);
    audio.clear();
    for (int c = 0; c < 2; ++c)
        for (int i = onset; i < frames; ++i)
            audio.setSample(c, i,
                            0.5f * static_cast<float>(std::sin(juce::MathConstants<double>::twoPi
                                                               * frequency * (i - onset) / rate)));
    const auto file = directory.file("burst.wav");
    REQUIRE(daw::test::writeAudioFile(file, AudioFileType::wav, audio, rate, 32, true));
    return file;
}

juce::AudioBuffer<float> read(const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    REQUIRE(reader != nullptr);
    CHECK(reader->sampleRate == rate);
    juce::AudioBuffer<float> audio(static_cast<int>(reader->numChannels),
                                   static_cast<int>(reader->lengthInSamples));
    REQUIRE(reader->read(&audio, 0, audio.getNumSamples(), 0, true, true));
    return audio;
}

// Frequency from the upward zero crossings of a stretch of samples.
double measuredFrequency(const juce::AudioBuffer<float>& audio, int from, int to)
{
    int first = -1;
    int last = -1;
    int crossings = 0;
    for (int i = from + 1; i < to; ++i)
        if (audio.getSample(0, i - 1) < 0.0f && audio.getSample(0, i) >= 0.0f)
        {
            if (first < 0)
                first = i;
            else
                ++crossings;
            last = i;
        }
    return crossings * rate / static_cast<double>(last - first);
}
} // namespace

TEST_CASE("A stretched file lasts exactly as long as asked at the same pitch", "[engine][stretch]")
{
    const double stretch = GENERATE(0.5, 0.8, 1.25, 2.0);
    TemporaryDirectory directory;
    const int frames = 150000;
    const int onset = 48000;
    const auto source = writeBurst(directory, frames, onset);
    const auto target = directory.file("out.wav");
    double last = 0.0;
    REQUIRE(io::stretchFile(source, target, stretch, [&last](double p) {
                last = p;
                return true;
            }).wasOk());

    const auto audio = read(target);
    REQUIRE(audio.getNumSamples() == static_cast<int>(std::llround(frames * stretch)));
    CHECK(last > 0.5);

    const int start = static_cast<int>(onset * stretch);
    const int end = audio.getNumSamples();
    CHECK(std::abs(measuredFrequency(audio, start + 6000, end - 6000) - frequency) < 1.0);
    CHECK(std::abs(audio.getRMSLevel(0, start + 6000, end - start - 12000) - 0.3536f) < 0.04f);
    // The sound begins where it should: quiet before, there after (within the analysis window).
    CHECK(audio.getRMSLevel(0, 0, start - 4000) < 0.01f);
    CHECK(audio.getRMSLevel(0, start + 1500, 3000) > 0.2f);

    // The same file again, sample for sample.
    const auto again = directory.file("again.wav");
    REQUIRE(io::stretchFile(source, again, stretch).wasOk());
    const auto second = read(again);
    bool identical = second.getNumSamples() == audio.getNumSamples();
    for (int c = 0; identical && c < 2; ++c)
        for (int i = 0; identical && i < audio.getNumSamples(); ++i)
            identical = juce::exactlyEqual(audio.getSample(c, i), second.getSample(c, i));
    CHECK(identical);
}

TEST_CASE("Stretching handles very short files, refusals and stopping", "[engine][stretch]")
{
    TemporaryDirectory directory;
    const auto source = writeBurst(directory, 100, 0);
    const auto target = directory.file("out.wav");
    REQUIRE(io::stretchFile(source, target, 1.5).wasOk());
    CHECK(read(target).getNumSamples() == 150);

    CHECK(io::stretchFile(source, directory.file("no.wav"), 4.0).failed());
    CHECK(io::stretchFile(directory.file("missing.wav"), directory.file("no.wav"), 1.5).failed());
    const auto longer = writeBurst(directory, 200000, 0);
    CHECK(io::stretchFile(longer, directory.file("no.wav"), 1.5, [](double) { return false; }).failed());
    CHECK_FALSE(directory.file("no.wav").exists());
}
