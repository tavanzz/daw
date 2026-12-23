#include "daw/controller/NoteEditing.h"
#include "daw/controller/Session.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using daw::controller::Session;
using daw::model::Ticks;
using daw::model::ticksPerSecond;
using daw::test::TemporaryDirectory;

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 512;

juce::File writeRamp(const TemporaryDirectory& directory, double rate = sampleRate)
{
    const auto file = directory.file("ramp.wav");
    juce::AudioBuffer<float> samples(2, 48000);
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < samples.getNumSamples(); ++i)
            samples.setSample(channel, i, static_cast<float>(i % 997) / 1000.0f);
    REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, rate, 32, true));
    return file;
}

struct Fixture
{
    Fixture()
    {
        engine.prepare(sampleRate, blockSize);
    }

    std::vector<float> playFromStart()
    {
        juce::AudioBuffer<float> block(2, blockSize);
        const auto run = [&](int blocks) {
            for (int i = 0; i < blocks; ++i)
            {
                session.update();
                engine.process(block);
            }
        };
        session.stop();
        run(8); // the fade-out ends
        session.seek(0);
        run(8);
        session.play();
        std::vector<float> left;
        for (int i = 0; i < 100; ++i)
        {
            session.update();
            engine.process(block);
            left.insert(left.end(), block.getReadPointer(0), block.getReadPointer(0) + blockSize);
        }
        return left;
    }

    daw::engine::Engine engine;
    Session session{engine, {daw::engine::io::DiskStreamer::Mode::manual}};
};
} // namespace

TEST_CASE("A split clip sounds bit for bit as before, at any position", "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = writeRamp(directory);
    Fixture fixture;
    auto& session = fixture.session;
    const auto clips = session.importAudio({file}, ticksPerSecond / 10);
    REQUIRE(session.waitForLoads(30000));
    const auto whole = fixture.playFromStart();

    // On a sample and between two.
    const Ticks first = ticksPerSecond / 2;
    const Ticks second = ticksPerSecond * 3 / 4 + 3217;
    const auto rest = session.splitClips(clips, first);
    REQUIRE(rest.size() == 1);
    REQUIRE(session.splitClips(rest, second).size() == 1);
    CHECK(session.getProject().getTrack(0).getNumClips() == 3);
    session.update();
    CHECK(fixture.playFromStart() == whole);

    CHECK(session.undo());
    CHECK(session.undo());
    CHECK(session.getProject().getTrack(0).getNumClips() == 1);
}

TEST_CASE("Splitting outside a clip changes nothing and adds no undo step", "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = writeRamp(directory);
    Fixture fixture;
    auto& session = fixture.session;
    const auto clips = session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(30000));

    CHECK(session.splitClips(clips, 0).empty());
    CHECK(session.splitClips(clips, 5 * ticksPerSecond).empty());
    CHECK(session.undo()); // the import
    CHECK(session.getProject().getNumTracks() == 0);
}

TEST_CASE("Copied clips paste at a position, on their tracks or a chosen one",
          "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = writeRamp(directory);
    Fixture fixture;
    auto& session = fixture.session;
    const auto a = session.importAudio({file}, ticksPerSecond);
    const auto trackA = session.getProject().getTrack(0).getId();
    const auto b = session.importAudio({file}, 2 * ticksPerSecond);
    const auto other = session.addTrack();
    REQUIRE(session.waitForLoads(30000));

    session.copyClips({a[0], b[0]});
    const auto pasted = session.pasteClips(10 * ticksPerSecond, other);
    REQUIRE(pasted.size() == 2);
    // Two tracks: each back on its own, a second apart as they were.
    CHECK(session.getProject().getTrack(0).getClip(1).getPosition() == 10 * ticksPerSecond);
    CHECK(session.getProject().getTrack(1).getClip(1).getPosition() == 11 * ticksPerSecond);

    session.copyClips({a[0]});
    REQUIRE(session.pasteClips(0, other).size() == 1);
    CHECK(session.getProject().getTrack(2).getNumClips() == 1);

    // The track it came from gone: a new one.
    session.removeTrack(trackA);
    const int tracks = session.getProject().getNumTracks();
    REQUIRE(session.pasteClips(0, std::nullopt).size() == 1);
    CHECK(session.getProject().getNumTracks() == tracks + 1);
}

TEST_CASE("Copied notes paste with new ids at the position given", "[controller][editing]")
{
    std::vector<daw::model::Note> notes(2);
    notes[0].id = 1;
    notes[0].start = 100;
    notes[1].id = 2;
    notes[1].start = 250;
    const auto copied = daw::controller::copiedNotes(notes, {});
    REQUIRE(copied.size() == 2);
    CHECK(copied[0].start == 0);
    CHECK(copied[1].start == 150);

    const auto pasted = daw::controller::pastedNotes(notes, copied, 1000);
    REQUIRE(pasted.notes.size() == 4);
    CHECK(pasted.selection == daw::controller::NoteIds{3, 4});
    CHECK(pasted.notes[3].start == 1150);
}

TEST_CASE("A clip's gain and fades are heard, and undone", "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = writeRamp(directory);
    Fixture fixture;
    auto& session = fixture.session;
    const auto clips = session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(30000));
    const auto whole = fixture.playFromStart();

    session.setClipGain(clips[0], 0.5);
    session.update();
    const auto half = fixture.playFromStart();
    // Past the transport's fade-in.
    for (std::size_t i = 4800; i < 40000; i += 101)
        REQUIRE(half[i] == whole[i] * 0.5f);

    session.setClipFades(clips[0], ticksPerSecond / 2, ticksPerSecond / 4);
    session.update();
    const auto faded = fixture.playFromStart();
    CHECK(faded[11999] == half[11999] * 0.5f);  // half way up the fade in
    CHECK(faded[30000] == half[30000]);         // between the fades
    CHECK(faded[42000] == half[42000] * 0.5f);  // half way down the fade out

    CHECK(session.undo());
    CHECK(session.undo());
    session.update();
    CHECK(fixture.playFromStart() == whole);
}

TEST_CASE("Splitting a faded clip keeps each end's fade and sounds the same", "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = writeRamp(directory);
    Fixture fixture;
    auto& session = fixture.session;
    const auto clips = session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(30000));
    session.setClipGain(clips[0], 0.25);
    session.setClipFades(clips[0], ticksPerSecond / 10, ticksPerSecond / 10);
    session.update();
    const auto whole = fixture.playFromStart();

    REQUIRE(session.splitClips(clips, ticksPerSecond / 2).size() == 1);
    session.update();
    CHECK(fixture.playFromStart() == whole);
}

TEST_CASE("Clip gain and fades are saved, and a version 6 project has neither",
          "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = writeRamp(directory);
    Fixture fixture;
    auto& session = fixture.session;
    const auto clips = session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(30000));
    session.setClipGain(clips[0], 2.0);
    session.setClipFades(clips[0], 1000, 2000);
    const auto saved = directory.file("Song.micin");
    REQUIRE(session.saveProject(saved).wasOk());

    REQUIRE(session.openProject(saved).wasOk());
    auto clip = session.getProject().getTrack(0).getClip(0);
    CHECK(clip.getGain() == 2.0);
    CHECK(clip.getFadeIn() == 1000);
    CHECK(clip.getFadeOut() == 2000);

    saved.replaceWithText(R"({"format": "daw-project", "formatVersion": 6, "project": {"tracks": [
        {"id": 1, "clips": [{"id": 2, "audioFile": "ramp.wav", "position": 0, "length": 100}]}]}})");
    REQUIRE(session.openProject(saved).wasOk());
    clip = session.getProject().getTrack(0).getClip(0);
    CHECK(clip.getGain() == 1.0);
    CHECK(clip.getFadeIn() == 0);
}
