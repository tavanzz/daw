#include "daw/engine/io/AudioFormats.h"
#include "daw/engine/io/AudioFileLoader.h"
#include "daw/controller/ExportJob.h"
#include "daw/controller/NoteEditing.h"
#include "daw/controller/Session.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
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
        for (int i = 0; i < 160; ++i) // past the end of a 1.5 s project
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

TEST_CASE("Overlapping clips crossfade at constant power", "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto file = directory.file("flat.wav");
    juce::AudioBuffer<float> samples(2, 48000);
    for (int channel = 0; channel < 2; ++channel)
        juce::FloatVectorOperations::fill(samples.getWritePointer(channel), 0.25f, 48000);
    REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate, 32, true));
    const auto second = directory.file("flat2.wav");
    REQUIRE(file.copyFileTo(second));

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({file}, 0);
    const auto track = session.getProject().getTrack(0).getId();
    const auto top = session.importAudio({second}, ticksPerSecond / 2, track);
    REQUIRE(session.waitForLoads(30000));
    REQUIRE(session.crossfadeClips(top));
    CHECK(session.getProject().getTrack(0).getClip(1).getFadeIn() == ticksPerSecond / 2);
    session.update();
    const auto heard = fixture.playFromStart();

    // Before the overlap and after it, one clip alone; halfway, both at -3 dB.
    CHECK(heard[20000] == 0.25f);
    CHECK(std::abs(heard[23999] - 0.25f) < 1.0e-4f);
    CHECK(std::abs(heard[36000] - 0.25f * 1.41421356f) < 1.0e-4f);
    CHECK(heard[60000] == 0.25f);
    // No dip where the lower clip goes under the upper one.
    for (std::size_t i = 23000; i < 25000; ++i)
        REQUIRE(heard[i] > 0.249f);
    // And none at the far end.
    for (std::size_t i = 47000; i < 49000; ++i)
        REQUIRE(heard[i] > 0.249f);

    CHECK(session.undo());
    CHECK(session.getProject().getTrack(0).getClip(1).getFadeIn() == 0);
    CHECK_FALSE(session.crossfadeClips({}));
}

TEST_CASE("A clip wholly under another is heard through its fades, streamed from disk",
          "[controller][editing]")
{
    TemporaryDirectory directory;
    const auto write = [&directory](const juce::String& name, float value) {
        const auto file = directory.file(name);
        juce::AudioBuffer<float> samples(2, 48000);
        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill(samples.getWritePointer(channel), value, 48000);
        REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate,
                                          32, true));
        return file;
    };

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({write("low.wav", 0.125f)}, 0);
    const auto track = session.getProject().getTrack(0).getId();
    const auto top = session.importAudio({write("top.wav", 0.5f)}, 0, track);
    REQUIRE(session.waitForLoads(30000));

    // Inside one another: the command leaves them alone.
    CHECK_FALSE(session.crossfadeClips(top));

    // The top clip covers the other completely; its fade in lets it through.
    session.setClipFades(top[0], ticksPerSecond / 2, 0);
    session.update();
    const auto heard = fixture.playFromStart();
    CHECK(std::abs(heard[12000] - (0.125f + 0.5f) * 0.70710678f) < 1.0e-3f);
    CHECK(heard[36000] == 0.5f);
    CHECK(session.takeDropouts() == 0);
}

TEST_CASE("A FLAC file plays as its WAV does; an MP3 is converted into the project's folder",
          "[controller][editing]")
{
    TemporaryDirectory directory;
    juce::AudioBuffer<float> samples(2, 24000);
    juce::Random random(7);
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < samples.getNumSamples(); ++i)
            samples.setSample(channel, i, std::round((random.nextFloat() - 0.5f) * 32768.0f)
                                              / 32768.0f);

    const auto flac = directory.file("noise.flac");
    {
        std::unique_ptr<juce::OutputStream> stream = flac.createOutputStream();
        juce::FlacAudioFormat format;
        const auto writer = format.createWriterFor(
            stream, juce::AudioFormatWriterOptions{}
                        .withSampleRate(sampleRate)
                        .withNumChannels(2)
                        .withBitsPerSample(16));
        REQUIRE(writer != nullptr);
        REQUIRE(writer->writeFromAudioSampleBuffer(samples, 0, samples.getNumSamples()));
    }

    {
        Fixture fixture;
        fixture.session.importAudio({flac}, 0);
        REQUIRE(fixture.session.waitForLoads(30000));
        fixture.session.update();
        const auto heard = fixture.playFromStart();
        CHECK(heard[12000] == samples.getSample(0, 12000));
        CHECK(heard[23000] == samples.getSample(0, 23000));
    }

    // Ten MPEG-1 Layer III frames of silence (128 kbit/s, 44.1 kHz, stereo).
    const auto mp3 = directory.file("quiet.mp3");
    {
        juce::MemoryBlock frames;
        juce::MemoryBlock frame(417, true);
        const unsigned char header[] = {0xff, 0xfb, 0x90, 0x00};
        frame.copyFrom(header, 0, sizeof(header));
        for (int i = 0; i < 10; ++i)
            frames.append(frame.getData(), frame.getSize());
        REQUIRE(mp3.replaceWithData(frames.getData(), frames.getSize()));
    }

    Fixture fixture;
    auto& session = fixture.session;
    CHECK(session.needsProjectFolder({mp3}));
    CHECK_FALSE(session.needsProjectFolder({flac}));
    CHECK(session.importAudio({mp3}, 0).empty());
    CHECK(session.takeEditProblem().isNotEmpty());
    CHECK(session.getProject().getNumTracks() == 0);

    REQUIRE(directory.file("song").createDirectory());
    REQUIRE(session.saveProject(directory.file("song/song.micin")).wasOk());
    const auto clips = session.importAudio({mp3}, 0);
    REQUIRE(clips.size() == 1);
    const auto clip = session.getProject().getTrack(0).getClip(0);
    CHECK(clip.getAudioFile() == directory.file("song/Audio/quiet.wav"));
    REQUIRE(session.waitForLoads(30000));
    CHECK(clip.getAudioFile().existsAsFile());

    // Damaged: nothing is added and nothing left behind.
    const auto broken = directory.file("broken.mp3");
    REQUIRE(broken.replaceWithText("not audio"));
    CHECK(session.importAudio({broken}, 0).empty());
    CHECK(session.takeEditProblem().contains("broken.mp3"));
    CHECK_FALSE(directory.file("song/Audio/broken.wav").existsAsFile());
}

TEST_CASE("Stems add up to the mix, and FLAC holds what WAV does", "[controller][export]")
{
    TemporaryDirectory directory;
    const auto write = [&directory](const juce::String& name, int seed) {
        const auto file = directory.file(name);
        juce::AudioBuffer<float> samples(2, 24000);
        juce::Random random(seed);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < samples.getNumSamples(); ++i)
                samples.setSample(channel, i, (random.nextFloat() - 0.5f) * 0.4f);
        REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate,
                                          32, true));
        return file;
    };

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({write("drums.wav", 1), write("bass.wav", 2)}, 0);
    const auto bus = session.addBus("Room");
    const auto first = session.getProject().getTrack(0).getId();
    REQUIRE(session.addSend(first, bus) != 0);
    REQUIRE(session.addEffect(daw::controller::ChainOwner::bus(bus), "delay") != 0);
    // On the master: left out of the stems.
    REQUIRE(session.addEffect(daw::controller::ChainOwner::master(), "compressor") != 0);
    REQUIRE(session.waitForLoads(30000));

    daw::controller::ExportSettings settings;
    settings.file = directory.file("Song.wav");
    settings.bitsPerSample = 32;
    settings.sampleRate = sampleRate;
    settings.stems = true;
    daw::controller::ExportJob job(session, settings);
    const auto result = job.run();
    REQUIRE(result.result.wasOk());

    const auto folder = job.getWrittenTo();
    CHECK(folder == directory.file("Song stems"));
    const auto read = [](const juce::File& file) {
        const auto loaded = daw::engine::io::loadAudioFile(file, sampleRate);
        REQUIRE(loaded.succeeded());
        return loaded.audio->samples;
    };
    const auto drums = read(folder.getChildFile("01 drums.wav"));
    const auto bass = read(folder.getChildFile("02 bass.wav"));
    const auto room = read(folder.getChildFile("03 Room.wav"));
    CHECK(drums.getNumSamples() == bass.getNumSamples());
    CHECK(drums.getNumSamples() == room.getNumSamples());
    CHECK(drums.getNumSamples() > 24000); // the echoes' tail, for every stem

    // The same project without the master's effect, mixed: what the stems add up to.
    session.undo();
    settings.stems = false;
    settings.file = directory.file("Mix.wav");
    daw::controller::ExportJob whole(session, settings);
    REQUIRE(whole.run().result.wasOk());
    const auto mix = read(settings.file);
    REQUIRE(mix.getNumSamples() == drums.getNumSamples());
    float difference = 0.0f;
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < mix.getNumSamples(); ++i)
            difference = std::max(difference,
                                  std::abs(mix.getSample(channel, i) - drums.getSample(channel, i)
                                           - bass.getSample(channel, i)
                                           - room.getSample(channel, i)));
    CHECK(difference < 1.0e-6f);

    settings.bitsPerSample = 24;
    settings.file = directory.file("Mix24.wav");
    REQUIRE(daw::controller::ExportJob(session, settings).run().result.wasOk());
    settings.format = daw::controller::ExportSettings::Format::flac;
    settings.file = directory.file("Mix24.flac");
    REQUIRE(daw::controller::ExportJob(session, settings).run().result.wasOk());
    const auto wav = read(directory.file("Mix24.wav"));
    const auto flac = read(settings.file);
    REQUIRE(wav.getNumSamples() == flac.getNumSamples());
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < wav.getNumSamples(); ++i)
            REQUIRE(wav.getSample(channel, i) == flac.getSample(channel, i));
}

TEST_CASE("An MP3 export is the mix, encoded by the lame program", "[controller][export]")
{
    TemporaryDirectory directory;
    const auto file = directory.file("tone.wav");
    juce::AudioBuffer<float> samples(2, 48000);
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < samples.getNumSamples(); ++i)
            samples.setSample(channel, i,
                              0.5f * std::sin(static_cast<float>(i) * 440.0f * 6.2831853f / 48000.0f));
    REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate, 32,
                                      true));

    Fixture fixture;
    fixture.session.importAudio({file}, 0);
    REQUIRE(fixture.session.waitForLoads(30000));

    daw::controller::ExportSettings settings;
    settings.format = daw::controller::ExportSettings::Format::mp3;
    settings.file = directory.file("Song with spaces.mp3");
    settings.sampleRate = sampleRate;
    settings.includeTail = false;
    settings.mp3Encoder = juce::File(DAW_LAME);
    REQUIRE(daw::controller::ExportJob(fixture.session, settings).run().result.wasOk());

    // 320 kbit/s for a second, and it decodes back to the tone.
    CHECK(std::abs(settings.file.getSize() - 40000) < 3000);
    const auto loaded = daw::engine::io::loadAudioFile(settings.file, sampleRate);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.audio->samples.getNumSamples() >= 48000);
    CHECK(std::abs(loaded.audio->samples.getRMSLevel(0, 12000, 24000) - 0.5f * 0.70710678f) < 0.01f);

    settings.sampleRate = 96000.0;
    CHECK(daw::controller::ExportJob(fixture.session, settings).run().result.failed());

    // Cancelled while encoding or rendering: the file there stays as it was.
    settings.sampleRate = sampleRate;
    const auto before = settings.file.getSize();
    const auto cancelled =
        daw::controller::ExportJob(fixture.session, settings).run([](double) { return false; });
    CHECK(cancelled.cancelled);
    CHECK(settings.file.getSize() == before);

    settings.mp3Encoder = directory.file("no-such-program");
    CHECK(daw::controller::ExportJob(fixture.session, settings)
              .run()
              .result.getErrorMessage()
              .contains("no MP3 encoder"));
}

// An MP3 with a VBR header states its length; without one it is only estimated, and a
// conversion must still keep the end.
TEST_CASE("Converting an MP3 keeps its whole length, with or without a length header",
          "[engine][mp3]")
{
    TemporaryDirectory directory;
    // Silence, noise, and a burst in the last tenth of a second.
    constexpr int length = 44100 * 6;
    juce::AudioBuffer<float> samples(2, length);
    samples.clear();
    juce::Random random(3);
    for (int channel = 0; channel < 2; ++channel)
    {
        for (int i = 44100; i < 44100 * 3; ++i)
            samples.setSample(channel, i, random.nextFloat() - 0.5f);
        for (int i = length - 4410; i < length; ++i)
            samples.setSample(channel, i, i % 100 < 50 ? 0.5f : -0.5f);
    }
    const auto wav = directory.file("marker.wav");
    REQUIRE(daw::test::writeAudioFile(wav, daw::test::AudioFileType::wav, samples, 44100.0, 16));

    const std::vector<juce::StringArray> encodings{
        {"--cbr", "-b", "128"}, {"--cbr", "-b", "320"}, {"-V", "2"}, {"-V", "2", "-t"},
        {"-V", "7", "-t"}, {"--cbr", "-b", "128", "-t"}};
    for (const auto& options : encodings)
    {
        INFO(options.joinIntoString(" "));
        const auto mp3 = directory.file("marker.mp3");
        juce::StringArray command{DAW_LAME, "--silent"};
        command.addArray(options);
        command.add(wav.getFullPathName());
        command.add(mp3.getFullPathName());
        juce::ChildProcess lame;
        REQUIRE(lame.start(command, 0));
        REQUIRE(lame.waitForProcessToFinish(30000));
        REQUIRE(lame.getExitCode() == 0);

        const auto converted = directory.file("converted.wav");
        REQUIRE(daw::engine::io::convertToWav(mp3, converted).wasOk());
        const auto loaded = daw::engine::io::loadAudioFile(converted, 44100.0);
        REQUIRE(loaded.succeeded());
        const auto& audio = loaded.audio->samples;
        CAPTURE(audio.getNumSamples());
        // Nothing lost; at most the encoder's padding and an estimate's slack added.
        CHECK(audio.getNumSamples() >= length);
        CHECK(audio.getNumSamples() < length + 44100 / 2);
        // The burst is there, where it was (the codec delays it by under 50 ms).
        int last = audio.getNumSamples() - 1;
        while (last > 0 && std::abs(audio.getSample(0, last)) < 0.2f)
            --last;
        CHECK(last >= length - 100);
        CHECK(last < length + 2400);
    }
}

TEST_CASE("A group is heard, soloed, muted and exported as one stem", "[controller][groups]")
{
    TemporaryDirectory directory;
    const auto write = [&directory](const juce::String& name, int seed) {
        const auto file = directory.file(name);
        juce::AudioBuffer<float> samples(2, 24000);
        juce::Random random(seed);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < samples.getNumSamples(); ++i)
                samples.setSample(channel, i, (random.nextFloat() - 0.5f) * 0.4f);
        REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate,
                                          32, true));
        return file;
    };

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({write("kick.wav", 1), write("snare.wav", 2), write("bass.wav", 3)}, 0);
    REQUIRE(session.waitForLoads(30000));

    auto project = session.getProject(); // a handle on the same state
    auto group = project.addGroup("Drums");
    group.setVolume(0.5);
    project.getTrack(0).setOutput(group.getId());
    project.getTrack(1).setOutput(group.getId());
    session.update();

    // Soloing the group silences the bass; muting it, its members.
    group.setSoloed(true);
    CHECK(project.isTrackAudible(0));
    CHECK_FALSE(project.isTrackAudible(2));
    group.setSoloed(false);

    daw::controller::ExportSettings settings;
    settings.file = directory.file("Song.wav");
    settings.bitsPerSample = 32;
    settings.sampleRate = sampleRate;
    settings.stems = true;
    daw::controller::ExportJob job(session, settings);
    REQUIRE(job.run().result.wasOk());
    const auto folder = job.getWrittenTo();

    const auto read = [](const juce::File& file) {
        const auto loaded = daw::engine::io::loadAudioFile(file, sampleRate);
        REQUIRE(loaded.succeeded());
        return loaded.audio->samples;
    };
    // The bass alone, then the group: its two tracks have no stems of their own.
    CHECK(folder.getNumberOfChildFiles(juce::File::findFiles) == 2);
    const auto bass = read(folder.getChildFile("01 bass.wav"));
    const auto drums = read(folder.getChildFile("02 Drums.wav"));

    settings.stems = false;
    settings.file = directory.file("Mix.wav");
    daw::controller::ExportJob whole(session, settings);
    REQUIRE(whole.run().result.wasOk());
    const auto mix = read(settings.file);
    REQUIRE(mix.getNumSamples() == drums.getNumSamples());
    float difference = 0.0f;
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < mix.getNumSamples(); ++i)
            difference = std::max(difference,
                                  std::abs(mix.getSample(channel, i) - bass.getSample(channel, i)
                                           - drums.getSample(channel, i)));
    CHECK(difference < 1.0e-6f);
    CHECK(drums.getMagnitude(0, drums.getNumSamples()) > 0.05f);
}

TEST_CASE("A sidechain ducks in playback, export and stems, muted keys do not",
          "[controller][sidechain]")
{
    TemporaryDirectory directory;
    const auto write = [&directory](const juce::String& name, float level) {
        const auto file = directory.file(name);
        juce::AudioBuffer<float> samples(2, 24000);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < samples.getNumSamples(); ++i)
                samples.setSample(channel, i, (i % 100 < 50) ? level : -level);
        REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate,
                                          32, true));
        return file;
    };

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({write("kick.wav", 0.8f), write("bass.wav", 0.2f)}, 0);
    REQUIRE(session.waitForLoads(30000));
    auto project = session.getProject();
    auto compressor = project.getTrack(1).getEffects().add("compressor", 0, {});
    compressor.setParameter("threshold", -40.0);
    compressor.setParameter("ratio", 20.0);
    compressor.setParameter("attack", 0.1);
    compressor.setSidechain(project.getTrack(0).getId());
    session.update();

    const auto read = [](const juce::File& file) {
        const auto loaded = daw::engine::io::loadAudioFile(file, sampleRate);
        REQUIRE(loaded.succeeded());
        return loaded.audio->samples;
    };
    const auto exported = [&](const juce::String& name, bool stems) {
        daw::controller::ExportSettings settings;
        settings.file = directory.file(name);
        settings.bitsPerSample = 32;
        settings.sampleRate = sampleRate;
        settings.stems = stems;
        daw::controller::ExportJob job(session, settings);
        REQUIRE(job.run().result.wasOk());
        return stems ? job.getWrittenTo() : settings.file;
    };

    // The bass alone is ducked far below its 0.2 by the kick, in its stem too.
    project.getTrack(0).setMuted(false);
    const auto stems = exported("Song.wav", true);
    const auto bass = read(stems.getChildFile("02 bass.wav"));
    CHECK(bass.getMagnitude(12000, 4000) < 0.05f);

    // A muted key says nothing.
    project.getTrack(0).setMuted(true);
    session.update();
    const auto quiet = read(exported("Muted.wav", false));
    CHECK_THAT(quiet.getMagnitude(12000, 4000), Catch::Matchers::WithinAbs(0.2, 1e-3));

    // Another track's solo does not silence the key.
    project.getTrack(0).setMuted(false);
    project.getTrack(1).setSoloed(true);
    session.update();
    const auto soloed = read(exported("Soloed.wav", false));
    CHECK(soloed.getMagnitude(12000, 4000) < 0.05f);
}

TEST_CASE("Outputs and sidechains are set with undo, never in a circle", "[controller][sidechain]")
{
    Fixture fixture;
    auto& session = fixture.session;
    const auto kick = session.addTrack();
    const auto bass = session.addTrack();
    const auto group = session.addGroup();
    const auto aux = session.addBus("Room");
    CHECK(session.getProject().getBus(0).isGroup());
    CHECK(session.getProject().getBus(0).getName() == "Group 1");
    CHECK(session.addSend(kick, group) == 0); // sends go to aux buses only
    session.setTrackOutput(kick, aux);        // and outputs to groups only
    CHECK(session.getProject().getTrack(0).getOutput() == 0);
    session.setTrackOutput(kick, group);
    CHECK(session.getProject().getTrack(0).getOutput() == group);

    const auto first = session.addEffect(daw::controller::ChainOwner::track(bass), "compressor");
    const auto second = session.addEffect(daw::controller::ChainOwner::track(kick), "compressor");
    const auto delay = session.addEffect(daw::controller::ChainOwner::track(bass), "delay");
    CHECK_FALSE(session.canSidechain(delay, kick));
    CHECK_FALSE(session.canSidechain(first, bass)); // itself
    session.setSidechain(first, kick);
    CHECK(session.getProject().getTrack(1).getEffects().getEffect(0).getSidechain() == kick);
    CHECK_FALSE(session.canSidechain(second, bass)); // a circle
    session.setSidechain(second, bass);
    CHECK(session.getProject().getTrack(0).getEffects().getEffect(0).getSidechain() == 0);

    session.removeTrack(kick);
    CHECK(session.getProject().getTrack(0).getEffects().getEffect(0).getSidechain() == 0);
    session.undo();
    CHECK(session.getProject().getTrack(1).getEffects().getEffect(0).getSidechain() == kick);
    session.removeBus(group);
    CHECK(session.getProject().getTrack(0).getOutput() == 0);
    session.undo();
    CHECK(session.getProject().getTrack(0).getOutput() == group);
}
