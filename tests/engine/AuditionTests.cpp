#include "daw/engine/Engine.h"

#include "support/RealtimeCheck.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <vector>

using daw::engine::AuditionClip;
using daw::engine::Engine;

namespace
{

std::unique_ptr<AuditionClip> constantClip(int length, float value, double rate = 48000.0)
{
    auto clip = std::make_unique<AuditionClip>();
    clip->audio.setSize(1, length);
    for (int i = 0; i < length; ++i)
        clip->audio.setSample(0, i, value);
    clip->sampleRate = rate;
    return clip;
}

// Renders and returns channel 0, requiring the audio thread not to touch the heap.
std::vector<float> render(Engine& engine, int total, int blockSize)
{
    std::vector<float> samples;
    juce::AudioBuffer<float> block(2, blockSize);
    std::size_t heap = 0;
    while (static_cast<int>(samples.size()) < total)
    {
        heap += daw::test::heapOperationsDuring([&] { engine.process(block); });
        samples.insert(samples.end(), block.getReadPointer(0),
                       block.getReadPointer(0) + blockSize);
    }
    CHECK(heap == 0);
    samples.resize(static_cast<std::size_t>(total));
    return samples;
}

} // namespace

TEST_CASE("An audition plays while stopped, the same for any block size", "[engine][audition]")
{
    std::vector<float> first;
    for (const int blockSize : {64, 480, 512})
    {
        Engine engine;
        engine.prepare(48000.0, 512);
        REQUIRE(engine.audition(constantClip(2000, 0.5f)));
        const auto samples = render(engine, 3072, blockSize);
        CHECK(samples[0] == 0.5f);
        CHECK(samples[1000] == 0.5f);
        // The last 5 ms ramp down, then silence.
        CHECK(samples[1999] < 0.01f);
        CHECK(samples[2000] == 0.0f);
        CHECK_FALSE(engine.isAuditioning());
        if (first.empty())
            first = samples;
        else
            CHECK(samples == first);
        engine.collectGarbage();
    }
}

TEST_CASE("Stopping or replacing an audition fades it out", "[engine][audition]")
{
    Engine engine;
    engine.prepare(48000.0, 256);
    REQUIRE(engine.audition(constantClip(48000, 0.5f)));
    static_cast<void>(render(engine, 512, 256));
    CHECK(engine.isAuditioning());

    REQUIRE(engine.audition(constantClip(48000, -0.25f)));
    const auto replaced = render(engine, 512, 256);
    CHECK(replaced[0] == 0.5f);
    for (std::size_t i = 1; i < 240; ++i)
        CHECK(std::abs(replaced[i] - replaced[i - 1]) < 0.01f);
    CHECK(replaced[240] == -0.25f);

    REQUIRE(engine.stopAudition());
    const auto stopped = render(engine, 512, 256);
    CHECK(stopped[239] > -0.01f);
    CHECK(stopped[240] == 0.0f);
    CHECK_FALSE(engine.isAuditioning());
}

TEST_CASE("A clip at another rate is dropped", "[engine][audition]")
{
    Engine engine;
    engine.prepare(48000.0, 256);
    REQUIRE(engine.audition(constantClip(1000, 0.5f, 44100.0)));
    for (const float sample : render(engine, 256, 256))
        CHECK(sample == 0.0f);
    CHECK_FALSE(engine.isAuditioning());
}
