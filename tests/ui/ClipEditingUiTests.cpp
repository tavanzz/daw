// The timeline's clip editing: fade handles, the gain tag and the split and clipboard
// commands, in every theme.

#include "daw/ui/desktop/EffectEditorWindow.h"
#include "daw/ui/desktop/MainComponent.h"
#include "daw/ui/desktop/ThemedLookAndFeel.h"
#include "daw/ui/desktop/TrackLanes.h"
#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>
#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>

using namespace daw;
using ui::desktop::MainComponent;
using ui::desktop::ThemeManager;
using ui::desktop::TrackLanes;

namespace
{
TrackLanes* findLanes(juce::Component& component)
{
    if (auto* lanes = dynamic_cast<TrackLanes*>(&component))
        return lanes;
    for (auto* child : component.getChildren())
        if (auto* lanes = findLanes(*child))
            return lanes;
    return nullptr;
}

juce::MouseEvent mouseAt(juce::Component& target, juce::Point<float> down, juce::Point<float> now,
                         bool dragged)
{
    const auto time = juce::Time::getCurrentTime();
    return {juce::Desktop::getInstance().getMainMouseSource(), now,
            juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::commandModifier * 0,
            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &target, &target, time, down, time, 1, dragged};
}

void drag(juce::Component& target, juce::Point<float> from, juce::Point<float> to)
{
    target.mouseDown(mouseAt(target, from, from, false));
    target.mouseDrag(mouseAt(target, from, to, true));
    target.mouseUp(mouseAt(target, from, to, true));
}

void writeSnapshot(juce::Component& component, const juce::String& name)
{
    const auto folder = juce::SystemStats::getEnvironmentVariable("DAW_UI_SNAPSHOTS", {});
    if (folder.isEmpty())
        return;
    const auto image = component.createComponentSnapshot(component.getLocalBounds(), true, 2.0f);
    const auto file = juce::File(folder).getChildFile(name + ".png");
    file.deleteFile();
    juce::FileOutputStream stream(file);
    juce::PNGImageFormat().writeImageToStream(image, stream);
}
} // namespace

TEST_CASE("Fades and gain are dragged on the clip, one undo step each, in every theme", "[ui]")
{
    test::TemporaryDirectory directory;
    const auto file = directory.file("noise.wav");
    juce::AudioBuffer<float> samples(2, 48000 * 4);
    juce::Random random(1);
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < samples.getNumSamples(); ++i)
            samples.setSample(channel, i, random.nextFloat() - 0.5f);
    REQUIRE(test::writeAudioFile(file, test::AudioFileType::wav, samples, 48000.0, 24, false));

    engine::Engine engine;
    engine.prepare(48000.0, 512);
    controller::Session session{engine, {engine::io::DiskStreamer::Mode::manual}};
    session.setSampleRate(48000.0);
    const auto clips = session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(30000));

    ThemeManager themes{{}};
    juce::AudioDeviceManager devices;
    juce::ApplicationCommandManager commands;
    MainComponent view(session, devices, commands, themes);
    commands.registerAllCommandsForTarget(&view);
    commands.setFirstCommandTarget(&view);
    view.setSize(1200, 700);

    auto* lanes = findLanes(view);
    REQUIRE(lanes != nullptr);
    auto& state = view.getArrangeViewForTesting().getStateForTesting();
    state.selection = {clips[0]};

    const auto clip = [&] { return session.getProject().getTrack(0).getClip(0); };
    const auto x = [&](model::Ticks ticks) { return static_cast<float>(state.viewport.ticksToX(ticks)); };
    const float handleY =
        ui::desktop::ThemedLookAndFeel::get(*lanes).clipHeaderHeight() + 5.0f;
    const auto end = *clip().getEnd();

    drag(*lanes, {x(0) + 4.0f, handleY}, {x(model::ticksPerSecond) + 4.0f, handleY});
    CHECK(clip().getFadeIn() > model::ticksPerSecond * 9 / 10);
    CHECK(clip().getFadeIn() < model::ticksPerSecond * 11 / 10);
    drag(*lanes, {x(end) - 4.0f, handleY}, {x(end - 2 * model::ticksPerSecond) - 4.0f, handleY});
    CHECK(clip().getFadeOut() > model::ticksPerSecond * 19 / 10);
    CHECK(clip().getPosition() == 0); // a handle never moves or trims the clip
    CHECK(*clip().getEnd() == end);

    // The tag sits at the bottom left: 24 pixels down are 6 dB less.
    const float tagY = static_cast<float>(ui::desktop::ArrangeState::laneHeight) - 10.0f;
    drag(*lanes, {x(0) + 30.0f, tagY}, {x(0) + 30.0f, tagY + 24.0f});
    CHECK(std::abs(juce::Decibels::gainToDecibels(clip().getGain()) + 6.0) < 0.01);

    for (const auto& theme : appearance::ThemeLibrary::builtIn().getThemes())
    {
        themes.setTheme(theme.id);
        lanes->contentChanged();
        writeSnapshot(view, "clip-fades-" + juce::String(theme.id));
    }

    CHECK(session.undo());
    CHECK(clip().getGain() == 1.0);
    CHECK(clip().getFadeOut() > 0);
    CHECK(session.undo());
    CHECK(session.undo());
    CHECK(clip().getFadeIn() == 0);
}

TEST_CASE("A clip with takes shows which plays, and T steps through them, in every theme", "[ui][takes]")
{
    engine::Engine engine;
    engine.prepare(48000.0, 512);
    controller::Session session{engine, {engine::io::DiskStreamer::Mode::manual}};
    session.setSampleRate(48000.0);
    const auto track = session.addMidiTrack("Keys");
    const auto bar = model::ticksPerSecond * 2;
    const auto clipId = session.addMidiClip(track, 0, bar);
    REQUIRE(clipId != 0);
    // Two takes a bar long, a note in each.
    session.setNotes(clipId, {{0, 0, bar / 8, 60, 100}, {0, bar + bar / 16 + bar / 100, bar / 8, 64, 100}}, "Draw");
    REQUIRE(session.findMidiClip(clipId)->getNotes().size() == 2);
    const auto clipNow = [&] { return session.getProject().getTrack(0).getClip(0); };
    clipNow().setTakes({{0, bar}, 0});

    ThemeManager themes{{}};
    juce::AudioDeviceManager devices;
    juce::ApplicationCommandManager commands;
    MainComponent view(session, devices, commands, themes);
    commands.registerAllCommandsForTarget(&view);
    commands.setFirstCommandTarget(&view);
    view.setSize(1200, 700);
    view.getArrangeViewForTesting().getStateForTesting().selection = {clipId};

    for (int index = 0; index < 3; ++index)
    {
        REQUIRE(commands.invokeDirectly(MainComponent::firstTheme + index, false));
        session.update();
        writeSnapshot(view, "takes-" + themes.getTheme().id);
    }

    REQUIRE(commands.invokeDirectly(MainComponent::nextTake, false));
    CHECK(clipNow().getTakes()->active == 1);
    CHECK(clipNow().getOffset() == bar);
    REQUIRE(commands.invokeDirectly(MainComponent::nextTake, false));
    CHECK(clipNow().getTakes()->active == 0); // round
    REQUIRE(commands.invokeDirectly(MainComponent::previousTake, false));
    CHECK(clipNow().getOffset() == bar);

    // The piano roll quantises the notes of the take that plays, not the hidden one's.
    view.editClip(clipId);
    const auto before = session.findMidiClip(clipId)->getNotes();
    REQUIRE(commands.invokeDirectly(MainComponent::quantiseNotes, false));
    const auto after = session.findMidiClip(clipId)->getNotes();
    CHECK(after[0] == before[0]);
    CHECK(after[1].start != before[1].start);
}

TEST_CASE("Groups, outputs and sidechains show in the mixer and editors in every theme", "[ui][groups]")
{
    engine::Engine engine;
    engine.prepare(48000.0, 512);
    controller::Session session{engine, {engine::io::DiskStreamer::Mode::manual}};
    session.setSampleRate(48000.0);
    const auto kick = session.addTrack();
    const auto bass = session.addTrack();
    const auto group = session.addGroup();
    session.addBus("Room");
    session.setTrackOutput(kick, group);
    const auto compressor = session.addEffect(controller::ChainOwner::track(bass), "compressor");
    session.setSidechain(compressor, kick);

    ThemeManager themes{{}};
    juce::AudioDeviceManager devices;
    juce::ApplicationCommandManager commands;
    MainComponent view(session, devices, commands, themes);
    commands.registerAllCommandsForTarget(&view);
    commands.setFirstCommandTarget(&view);
    view.setSize(1200, 800);
    ui::desktop::EffectEditorWindow editor(session, compressor);

    for (int index = 0; index < 3; ++index)
    {
        REQUIRE(commands.invokeDirectly(MainComponent::firstTheme + index, false));
        REQUIRE(commands.invokeDirectly(MainComponent::newGroup, false)); // shows the mixer
        session.undo();
        session.update();
        editor.refresh(0.1);
        writeSnapshot(view, "groups-" + themes.getTheme().id);
        writeSnapshot(*editor.getContentComponent(), "sidechain-" + themes.getTheme().id);
    }
}

TEST_CASE("Alt and a drag of a clip's end stretches it, one undo step, in every theme",
          "[ui][stretch]")
{
    test::TemporaryDirectory directory;
    const auto file = directory.file("tone.wav");
    juce::AudioBuffer<float> samples(2, 48000 * 4);
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < samples.getNumSamples(); ++i)
            samples.setSample(channel, i, 0.5f * std::sin(static_cast<float>(i) * 0.0576f));
    REQUIRE(test::writeAudioFile(file, test::AudioFileType::wav, samples, 48000.0, 24, false));

    engine::Engine engine;
    engine.prepare(48000.0, 512);
    controller::Session session{engine, {engine::io::DiskStreamer::Mode::manual}};
    session.setSampleRate(48000.0);
    session.setStretchFolder(directory.file("Stretched"));
    const auto clips = session.importAudio({file}, 0);
    REQUIRE(session.waitForLoads(30000));

    ThemeManager themes{{}};
    juce::AudioDeviceManager devices;
    juce::ApplicationCommandManager commands;
    MainComponent view(session, devices, commands, themes);
    commands.registerAllCommandsForTarget(&view);
    commands.setFirstCommandTarget(&view);
    view.setSize(1200, 700);

    auto* lanes = findLanes(view);
    REQUIRE(lanes != nullptr);
    auto& state = view.getArrangeViewForTesting().getStateForTesting();
    session.setSnapEnabled(false);

    const auto clip = [&] { return session.getProject().getTrack(0).getClip(0); };
    const auto x = [&](model::Ticks ticks) { return static_cast<float>(state.viewport.ticksToX(ticks)); };
    const float y = static_cast<float>(ui::desktop::ArrangeState::laneHeight) * 0.5f;
    const auto end = *clip().getEnd();

    const auto withAlt = [&](juce::Point<float> down, juce::Point<float> now, bool dragged) {
        const auto time = juce::Time::getCurrentTime();
        return juce::MouseEvent{juce::Desktop::getInstance().getMainMouseSource(), now,
                                juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier,
                                0.0f, 0.0f, 0.0f, 0.0f, 0.0f, lanes, lanes, time, down, time, 1, dragged};
    };
    const juce::Point<float> from{x(end) - 2.0f, y};
    const juce::Point<float> to{x(end * 3 / 2) - 2.0f, y};
    lanes->mouseDown(withAlt(from, from, false));
    lanes->mouseDrag(withAlt(from, to, true));
    CHECK(clip().getStretch() == 1.0); // applied on release
    lanes->mouseUp(withAlt(from, to, true));
    CHECK(std::abs(clip().getStretch() - 1.5) < 0.02);
    CHECK(clip().getPosition() == 0);
    CHECK(std::abs(static_cast<double>(*clip().getEnd()) / static_cast<double>(end) - 1.5) < 0.02);

    for (int i = 0; i < 2000 && session.getPlayedFile(clip()) == juce::File(); ++i)
        juce::Thread::sleep(5);
    session.update();
    REQUIRE(session.waitForLoads(30000));
    session.update();
    for (const auto& theme : appearance::ThemeLibrary::builtIn().getThemes())
    {
        themes.setTheme(theme.id);
        lanes->contentChanged();
        writeSnapshot(view, "clip-stretch-" + juce::String(theme.id));
    }

    CHECK(session.undo());
    CHECK(clip().getStretch() == 1.0);
    CHECK(*clip().getEnd() == end);
}
