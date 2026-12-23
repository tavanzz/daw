#include "daw/controller/ArrangementBuilder.h"
#include "daw/controller/AutomationEditing.h"
#include "daw/controller/ExportJob.h"
#include "daw/controller/MidiControl.h"
#include "daw/controller/Session.h"

#include "daw/engine/dsp/FaderLaw.h"

#include "support/TestAudioFiles.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <memory>

using Catch::Matchers::WithinAbs;
using daw::controller::ChainOwner;
using daw::controller::ExportJob;
using daw::controller::ExportSettings;
using daw::controller::Session;
using daw::model::AutomationPointData;
using daw::model::AutomationTarget;
using daw::model::ticksPerSecond;
using daw::test::TemporaryDirectory;

namespace
{

constexpr double sampleRate = 48000.0;
constexpr int waitMs = 30000;

struct Fixture
{
    Fixture() { engine.prepare(sampleRate, 512); }

    // The playhead moves once the engine has processed a block.
    void seek(daw::model::Ticks position)
    {
        session.seek(position);
        juce::AudioBuffer<float> block(2, 512);
        engine.process(block);
        session.update();
    }

    daw::engine::Engine engine;
    Session session{engine, {daw::engine::io::DiskStreamer::Mode::manual}};
};

juce::AudioBuffer<float> readFile(const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerFormat(new juce::WavAudioFormat(), true);
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr)
        return {};
    juce::AudioBuffer<float> audio(2, static_cast<int>(reader->lengthInSamples));
    reader->read(&audio, 0, audio.getNumSamples(), 0, true, true);
    return audio;
}

} // namespace

TEST_CASE("Automation points are edited through the session, each edit one undo step",
          "[controller][automation]")
{
    Fixture fixture;
    auto& session = fixture.session;
    const auto track = ChainOwner::track(session.addTrack("A"));
    const auto volume = AutomationTarget::volume();

    CHECK(session.addAutomationPoint(track, volume, {ticksPerSecond, 0.5, 0.0}) == 0);
    CHECK(session.addAutomationPoint(track, volume, {0, 0.25, 0.0}) == 0);
    CHECK(session.getUndoDescription() == "Add Automation Point");

    // A drag: many moves, one step.
    session.beginGesture("Move Automation Point");
    int index = 1;
    for (int step = 1; step <= 10; ++step)
        index = session.setAutomationPoint(track, volume, index,
                                           {ticksPerSecond + step * 1000, 0.5 + step * 0.01, 0.0});
    session.endGesture();
    const auto lane = session.getAutomation(track).getLane(0);
    CHECK(lane.getPoint(1).position == ticksPerSecond + 10000);
    CHECK_THAT(lane.getPoint(1).value, WithinAbs(0.6, 1e-6));
    CHECK(session.getUndoDescription() == "Move Automation Point");

    REQUIRE(session.undo());
    CHECK(session.getAutomation(track).getLane(0).getPoint(1).position == ticksPerSecond);
    REQUIRE(session.redo());

    session.removeAutomationPoint(track, volume, 0);
    CHECK(session.getAutomation(track).getLane(0).getNumPoints() == 1);
    session.clearAutomation(track, volume);
    CHECK(session.getAutomation(track).getNumLanes() == 0);
    REQUIRE(session.undo());
    CHECK(session.getAutomation(track).getLane(0).getNumPoints() == 1);

    // The mode is not an edit.
    const auto description = session.getUndoDescription();
    session.setAutomationMode(track, daw::model::AutomationMode::off);
    CHECK(session.getUndoDescription() == description);
    CHECK(session.getAutomation(track).getMode() == daw::model::AutomationMode::off);
}

TEST_CASE("Controls follow the automation at the playhead while it reads",
          "[controller][automation]")
{
    Fixture fixture;
    auto& session = fixture.session;
    const auto track = ChainOwner::track(session.addTrack("A"));
    const auto pan = AutomationTarget::pan();
    CHECK_FALSE(session.getAutomatedValue(track, pan).has_value());

    session.addAutomationPoint(track, pan, {0, 0.0, 0.0});
    session.addAutomationPoint(track, pan, {ticksPerSecond, 1.0, 0.0});
    fixture.seek(ticksPerSecond / 4);
    REQUIRE(session.getAutomatedValue(track, pan).has_value());
    CHECK_THAT(*session.getAutomatedValue(track, pan), WithinAbs(0.25, 1e-6));

    session.setAutomationMode(track, daw::model::AutomationMode::off);
    CHECK_FALSE(session.getAutomatedValue(track, pan).has_value());
}

TEST_CASE("The value a lane shows is the value the engine plays", "[controller][automation]")
{
    daw::model::Project project;
    auto lane = project.addTrack("A").getAutomation().getOrAddLane(AutomationTarget::volume());
    lane.addPoint({0, 0.1, 0.0});
    lane.addPoint({ticksPerSecond, 0.9, 0.7});
    lane.addPoint({ticksPerSecond * 3, 0.2, -0.4});
    lane.addPoint({ticksPerSecond * 3, 0.6, 0.0});

    const auto curve = daw::controller::makeCurve(lane, sampleRate);
    REQUIRE(curve != nullptr);
    bool same = true;
    for (juce::int64 sample = 0; sample < 4 * 48000; sample += 37)
    {
        const auto ticks = daw::model::samplesToTicks(sample, sampleRate);
        same = same && static_cast<float>(*daw::controller::automationValueAt(lane, ticks)) ==
                           curve->valueAt(sample);
    }
    CHECK(same);
}

TEST_CASE("Finding points and segments, and bending segments by dragging",
          "[controller][automation]")
{
    daw::model::Project project;
    auto lane = project.addTrack("A").getAutomation().getOrAddLane(AutomationTarget::volume());
    lane.addPoint({1000, 0.2, 0.0});
    lane.addPoint({2000, 0.8, 0.0});
    lane.addPoint({3000, 0.4, 0.0});

    CHECK(daw::controller::findAutomationPoint(lane, 1990, 0.79, 50, 0.05) == 1);
    CHECK(daw::controller::findAutomationPoint(lane, 1900, 0.79, 50, 0.05) == -1);
    CHECK(daw::controller::findAutomationPoint(lane, 2000, 0.5, 50, 0.05) == -1);
    CHECK(daw::controller::automationSegmentAt(lane, 500) == -1);
    CHECK(daw::controller::automationSegmentAt(lane, 1500) == 0);
    CHECK(daw::controller::automationSegmentAt(lane, 2000) == 1);
    CHECK(daw::controller::automationSegmentAt(lane, 3000) == -1);

    // Rising segment dragged down: it sags (positive bend); falling dragged up: too.
    CHECK(daw::controller::bendForDrag(0.0, 0.2, 0.8, -0.1) > 0.0);
    CHECK(daw::controller::bendForDrag(0.0, 0.8, 0.4, 0.1) > 0.0);
    CHECK(daw::controller::bendForDrag(0.9, 0.2, 0.8, -1.0) == 1.0);
}

TEST_CASE("An export can include the effects' tails, and has nothing more without them",
          "[controller][export]")
{
    TemporaryDirectory directory;
    const auto file = directory.file("short.wav");
    juce::AudioBuffer<float> samples(2, 4800); // 0.1 s
    for (int channel = 0; channel < 2; ++channel)
        juce::FloatVectorOperations::fill(samples.getWritePointer(channel), 0.5f, 4800);
    REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate, 32, true));

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(waitMs));
    const auto track = session.getProject().getTrack(0).getId();

    const auto exportTo = [&](const juce::String& name, bool tail) {
        ExportSettings settings;
        settings.file = directory.file(name);
        settings.sampleRate = sampleRate;
        settings.bitsPerSample = 32;
        settings.includeTail = tail;
        ExportJob job(session, settings);
        return job.run();
    };

    // No effects: the tail adds nothing.
    CHECK(exportTo("plain.wav", true).samplesWritten == 4800);

    // A delay with feedback: echoes every 100 ms, each half as loud, down to -96 dBFS
    // after about 16 echoes.
    const auto delay = session.addEffect(ChainOwner::track(track), "delay");
    session.setEffectParameter(delay, "time", 100.0);
    session.setEffectParameter(delay, "feedback", 50.0);
    session.setEffectParameter(delay, "mix", 50.0);

    const auto withTail = exportTo("tail.wav", true);
    const auto withoutTail = exportTo("cut.wav", false);
    REQUIRE(withTail.result.wasOk());
    CHECK(withoutTail.samplesWritten == 4800);
    CHECK(withTail.samplesWritten > 48000);
    CHECK(withTail.samplesWritten < 3 * 48000);

    const auto tail = readFile(directory.file("tail.wav"));
    const auto cut = readFile(directory.file("cut.wav"));
    REQUIRE(tail.getNumSamples() == withTail.samplesWritten);
    bool samePart = true;
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < 4800; ++i)
            samePart = samePart && tail.getSample(channel, i) == cut.getSample(channel, i);
    CHECK(samePart);
    CHECK(tail.getMagnitude(0, 4800 * 2, 4800) > 0.05f);                   // the echoes
    CHECK(tail.getMagnitude(0, tail.getNumSamples() - 100, 100) < 1e-3f); // dying away
}

TEST_CASE("A written pass replaces what it covered and leaves the rest", "[controller][automation][writing]")
{
    using daw::controller::WrittenSample;
    using daw::controller::writtenPass;
    constexpr auto second = ticksPerSecond;

    juce::ValueTree state("Lane");
    daw::model::AutomationLane lane(state);
    lane.addPoint({0, 0.2, 0.0});
    lane.addPoint({10 * second, 0.2, 0.0});

    const auto apply = [](const std::vector<AutomationPointData>& points) {
        juce::ValueTree tree("Lane");
        daw::model::AutomationLane result(tree);
        for (const auto& point : points)
            result.addPoint(point);
        return result;
    };
    const auto at = [](const daw::model::AutomationLane& curve, daw::model::Ticks position) {
        return *daw::controller::automationValueAt(curve, position);
    };

    // A straight move from 0.5 to 0.9 over a second, then still for two.
    std::vector<WrittenSample> samples;
    for (int i = 0; i <= 60; ++i)
        samples.push_back({2 * second + i * second / 60, 0.5 + 0.4 * i / 60.0});
    const auto points = writtenPass(lane, samples, 5 * second, 0.0);
    const auto written = apply(points);

    CHECK_THAT(at(written, second), WithinAbs(0.2, 1e-6));
    CHECK_THAT(at(written, 2 * second - 1), WithinAbs(0.2, 1e-6));
    CHECK_THAT(at(written, 2 * second + second / 2), WithinAbs(0.7, 0.006));
    CHECK_THAT(at(written, 4 * second), WithinAbs(0.9, 1e-6));
    CHECK_THAT(at(written, 5 * second + daw::controller::writeReturnTime), WithinAbs(0.2, 1e-6));
    CHECK_THAT(at(written, 8 * second), WithinAbs(0.2, 1e-6));
    CHECK(points.size() <= 8); // the straight move is two points, not sixty

    // Still hands between two moves stay flat.
    const std::vector<WrittenSample> steps{{second, 0.3}, {3 * second, 0.8}};
    const auto held = apply(writtenPass(lane, steps, 4 * second, 0.0));
    CHECK_THAT(at(held, 2 * second), WithinAbs(0.3, 1e-6));
    CHECK_THAT(at(held, 7 * second / 2), WithinAbs(0.8, 1e-6));

    // An empty lane was at the target's own value, before and after.
    juce::ValueTree emptyState("Lane");
    const auto fresh = apply(writtenPass(daw::model::AutomationLane(emptyState), samples, 4 * second, 0.6));
    CHECK_THAT(at(fresh, 0), WithinAbs(0.6, 1e-6));
    CHECK_THAT(at(fresh, 3 * second + second / 2), WithinAbs(0.9, 1e-6));
    CHECK_THAT(at(fresh, 9 * second), WithinAbs(0.6, 1e-6));
}

TEST_CASE("Writing automation: touch returns to the curve, latch holds, each pass one undo step",
          "[controller][automation][writing]")
{
    using daw::controller::AutomationWrite;
    TemporaryDirectory directory;
    Fixture fixture;
    auto& session = fixture.session;
    const auto track = session.addTrack("A");
    const auto owner = ChainOwner::track(track);
    const auto volume = AutomationTarget::volume();
    {
        // The transport runs as long as there is something to play.
        const auto file = directory.file("long.wav");
        juce::AudioBuffer<float> samples(1, 48000 * 20);
        samples.clear();
        REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate, 16));
        session.importAudio({file}, 0, track);
        REQUIRE(session.waitForLoads(waitMs));
    }

    const auto play = [&fixture, &session](double seconds) {
        juce::AudioBuffer<float> block(2, 480);
        for (int i = 0; i < static_cast<int>(seconds * 100.0); ++i)
        {
            fixture.engine.process(block);
            session.update();
        }
    };
    const auto at = [&session, track, volume](double seconds) {
        const auto automation = session.getAutomation(ChainOwner::track(track));
        return *daw::controller::automationValueAt(
            automation.getLane(automation.indexOfLane(volume)),
            static_cast<daw::model::Ticks>(seconds * ticksPerSecond));
    };
    const auto own = daw::engine::dsp::faderPosition(1.0);

    // Off, or stopped, a move is an ordinary edit.
    session.setAutomationWrite(AutomationWrite::touch);
    session.setTrackVolume(track, 0.5);
    CHECK(session.getProject().getTrack(0).getVolume() == 0.5);
    session.setTrackVolume(track, 1.0);
    CHECK(session.getAutomation(owner).indexOfLane(volume) == -1);

    // Touch: a drag from 1 s to 2 s.
    session.play();
    play(1.0);
    session.beginGesture("Volume");
    session.setTrackVolume(track, 0.5);
    CHECK(session.isWriting(owner, volume));
    CHECK(session.canMoveControl(owner, volume));
    play(1.0);
    session.endGesture();
    CHECK_FALSE(session.isWriting(owner, volume));
    CHECK(session.getProject().getTrack(0).getVolume() == 1.0); // its own value stays
    const auto written = daw::engine::dsp::faderPosition(0.5);
    CHECK_THAT(at(0.5), WithinAbs(own, 1e-4));
    CHECK_THAT(at(1.5), WithinAbs(written, 1e-4));
    CHECK_THAT(at(2.5), WithinAbs(own, 1e-4));
    CHECK(session.getUndoDescription() == "Write Automation");

    // A move without a drag is let go half a second later.
    play(1.0);
    session.setTrackVolume(track, 0.25);
    play(0.3);
    CHECK(session.isWriting(owner, volume));
    play(0.4);
    CHECK_FALSE(session.isWriting(owner, volume));
    session.undo();
    CHECK_THAT(at(3.1), WithinAbs(own, 1e-4));
    CHECK_THAT(at(1.5), WithinAbs(written, 1e-4));

    // Latch holds until the transport stops, over what was there.
    session.stop();
    session.stop();
    play(0.1);
    session.setAutomationWrite(AutomationWrite::latch);
    session.play();
    play(0.5);
    session.beginGesture("Volume");
    session.setTrackVolume(track, 0.25);
    session.endGesture();
    play(2.0);
    CHECK(session.isWriting(owner, volume));
    session.stop();
    CHECK_FALSE(session.isWriting(owner, volume));
    CHECK_THAT(at(2.0), WithinAbs(daw::engine::dsp::faderPosition(0.25), 1e-4));
    CHECK_THAT(at(3.0), WithinAbs(own, 1e-4));

    // Stopped again, the control is the automation's.
    session.update();
    play(0.1);
    CHECK_FALSE(session.canMoveControl(owner, volume));
}

TEST_CASE("While written, the hand is heard; a loop wrap starts a new pass",
          "[controller][automation][writing]")
{
    using daw::controller::AutomationWrite;
    TemporaryDirectory directory;
    Fixture fixture;
    auto& session = fixture.session;
    const auto track = session.addTrack("A");
    const auto owner = ChainOwner::track(track);
    const auto file = directory.file("constant.wav");
    {
        juce::AudioBuffer<float> samples(2, 48000 * 4);
        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill(samples.getWritePointer(channel), 0.5f, samples.getNumSamples());
        REQUIRE(daw::test::writeAudioFile(file, daw::test::AudioFileType::wav, samples, sampleRate, 32, true));
    }
    session.importAudio({file}, 0, track);
    REQUIRE(session.waitForLoads(waitMs));

    // Automation that holds the track at 0 dB.
    const auto volume = AutomationTarget::volume();
    const double unity = daw::engine::dsp::faderPosition(1.0);
    session.addAutomationPoint(owner, volume, {0, unity, 0.0});
    session.setAutomationMode(owner, daw::model::AutomationMode::read);

    float heard = 0.0f;
    const auto play = [&fixture, &session, &heard](double seconds) {
        juce::AudioBuffer<float> block(2, 480);
        for (int i = 0; i < static_cast<int>(seconds * 100.0); ++i)
        {
            fixture.engine.process(block);
            session.update();
            heard = block.getSample(0, 479);
        }
    };

    session.setLoopRange(0, 2 * ticksPerSecond);
    session.setLoopEnabled(true);
    session.setAutomationWrite(AutomationWrite::latch);
    session.play();
    play(1.0);
    CHECK_THAT(heard, WithinAbs(0.5, 1e-4));
    session.setTrackVolume(track, 0.5);
    play(0.5);
    CHECK_THAT(heard, WithinAbs(0.25, 1e-4)); // the hand, not the curve
    play(1.0);                                // round the loop, still held
    CHECK(session.isWriting(owner, volume));
    CHECK_THAT(heard, WithinAbs(0.25, 1e-4));
    session.stop();

    const auto automation = session.getAutomation(owner);
    const auto lane = automation.getLane(automation.indexOfLane(volume));
    const double held = daw::engine::dsp::faderPosition(0.5);
    const auto at = [&lane](double seconds) {
        return *daw::controller::automationValueAt(
            lane, static_cast<daw::model::Ticks>(seconds * ticksPerSecond));
    };
    CHECK_THAT(at(0.25), WithinAbs(held, 1e-4)); // the second pass, from the loop start
    CHECK_THAT(at(0.75), WithinAbs(unity, 1e-4));
    CHECK_THAT(at(1.5), WithinAbs(held, 1e-4)); // the first, to the loop end

    // A built-in effect's parameter is written the same way.
    const auto compressor = session.addEffect(owner, "compressor");
    session.update();
    session.setLoopEnabled(false);
    session.setAutomationWrite(AutomationWrite::touch);
    session.seek(0);
    session.play();
    play(0.5);
    session.beginGesture("Threshold");
    session.setEffectParameter(compressor, "threshold", -30.0);
    play(0.5);
    session.endGesture();
    session.stop();
    const auto after = session.getAutomation(owner);
    CHECK(after.indexOfLane(AutomationTarget::effectParameter(compressor, "threshold")) >= 0);
    CHECK_FALSE(session.getEffect(compressor)->getParameter("threshold").has_value());
}

TEST_CASE("MIDI controllers are learnt, pick controls up and make one undo step per move",
          "[controller][midi][learn]")
{
    using daw::controller::MidiControl;
    using daw::controller::MidiTarget;
    using daw::controller::TransportAction;
    Fixture fixture;
    auto& session = fixture.session;
    const auto first = session.addTrack("A");
    session.addTrack("B");
    MidiControl control(session);
    int changes = 0;
    control.onAssignmentsChanged = [&changes] { ++changes; };
    const auto send = [&control](int number, int value) {
        return control.handle({0, static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(value)});
    };

    // Learn: move a control, then the knob. A button the same way.
    control.setLearning(true);
    send(7, 10); // nothing chosen yet
    CHECK(control.getAssignments().empty());
    session.setTrackVolume(first, 1.0);
    control.update();
    REQUIRE(control.getChosen().has_value());
    CHECK(control.getChosen()->describe() == "Track 1 volume");
    send(7, 10);
    control.chooseTransport(TransportAction::play);
    send(20, 0);
    send(123, 0); // all notes off is never assigned
    control.setLearning(false);
    REQUIRE(control.getAssignments().size() == 2);
    CHECK(changes == 2);
    CHECK(control.getAssignedControllers().count() == 2);

    // Pickup: nothing moves until the knob passes the fader (at 0 dB).
    const auto volume = [&session] { return session.getProject().getTrack(0).getVolume(); };
    send(7, 20);
    send(7, 60);
    CHECK(volume() == 1.0);
    send(7, 120);
    CHECK(volume() > 1.0);
    send(7, 64);
    CHECK_THAT(volume(), WithinAbs(daw::engine::dsp::faderGain(64.0f / 127.0f), 1e-6));
    // The moves of one turn are one undo step.
    session.undo();
    CHECK(volume() == 1.0);
    // Undone under it: it has to catch the fader again.
    send(7, 50);
    CHECK(volume() == 1.0);

    // Buttons act when they go past the middle.
    CHECK(send(20, 127) == TransportAction::play);
    CHECK_FALSE(send(20, 127).has_value());
    CHECK_FALSE(send(20, 0).has_value());
    CHECK(send(20, 100) == TransportAction::play);

    // The position in the mixer, in whatever project.
    control.assign(0, 8, {MidiTarget::Kind::trackPan, 1, {}, {}});
    send(8, 64);
    send(8, 127);
    CHECK(session.getProject().getTrack(1).getPan() == 1.0);

    // A parameter: of the effect of that kind used last.
    const auto one = session.addEffect(ChainOwner::track(first), "compressor");
    const auto two = session.addEffect(ChainOwner::track(first), "compressor");
    session.update();
    control.assign(0, 9, {MidiTarget::Kind::parameter, 0, "compressor", "threshold"});
    const auto sweep = [&send] {
        send(9, 0);
        send(9, 127);
        send(9, 32);
    };
    sweep();
    CHECK(session.getEffect(one)->getParameter("threshold").has_value());
    CHECK_FALSE(session.getEffect(two)->getParameter("threshold").has_value());
    session.setFocusedEffect(two);
    sweep();
    CHECK(session.getEffect(two)->getParameter("threshold").has_value());

    // Kept as JSON; what it cannot read is left out.
    MidiControl other(session);
    other.readJson(juce::JSON::parse(juce::JSON::toString(control.toJson())));
    REQUIRE(other.getAssignments().size() == 4);
    CHECK(other.getAssignments()[3].target == control.getAssignments()[3].target);
    other.readJson(juce::JSON::parse(R"([{"target": "fly", "channel": 0, "controller": 1}, 3])"));
    CHECK(other.getAssignments().empty());

    control.remove(0);
    CHECK(control.getAssignments().size() == 3);
}

TEST_CASE("A knob turned while the control is held does not take it over", "[controller][midi][learn]")
{
    using daw::controller::MidiControl;
    using daw::controller::MidiTarget;
    Fixture fixture;
    auto& session = fixture.session;
    const auto first = session.addTrack("A");
    session.addAutomationPoint(ChainOwner::track(first), daw::model::AutomationTarget::volume(),
                               {0, 0.5, 0.0});
    session.setAutomationMode(ChainOwner::track(first), daw::model::AutomationMode::read);
    MidiControl control(session);
    control.assign(0, 7, {MidiTarget::Kind::trackVolume, 0, {}, {}});
    const auto send = [&control](int value) {
        [[maybe_unused]] const auto action = control.handle({0, 7, static_cast<std::uint8_t>(value)});
    };

    // Stopped with automation: held. Sweeping past the value does not catch it.
    send(0);
    send(127);
    session.setAutomationMode(ChainOwner::track(first), daw::model::AutomationMode::off);
    const double before = session.getProject().getTrack(0).getVolume();
    send(126);
    CHECK(session.getProject().getTrack(0).getVolume() == before);
}

TEST_CASE("A parameter assignment is listed by its names", "[controller][midi][learn]")
{
    using daw::controller::MidiControl;
    Fixture fixture;
    auto& session = fixture.session;
    const auto first = session.addTrack("A");
    const auto effect = session.addEffect(ChainOwner::track(first), "compressor");
    session.update();
    MidiControl control(session);
    control.setLearning(true);
    session.setEffectParameter(effect, "threshold", -20.0f);
    [[maybe_unused]] const auto action = control.handle({0, 9, 1});
    REQUIRE(control.getAssignments().size() == 1);
    CHECK(control.getAssignments()[0].target.describe() == "Compressor: Threshold");

    MidiControl other(session);
    other.readJson(control.toJson());
    REQUIRE(other.getAssignments().size() == 1);
    CHECK(other.getAssignments()[0].target.describe() == "Compressor: Threshold");
}
