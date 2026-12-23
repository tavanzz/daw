#include "daw/controller/PluginBrowser.h"
#include "daw/controller/Presets.h"
#include "daw/controller/Session.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>

using daw::controller::ChainOwner;
using daw::controller::Session;
using daw::engine::Engine;

namespace
{

struct Studio
{
    Studio()
    {
        engine.prepare(48000.0, 256);
        session.setSampleRate(48000.0);
    }

    double value(daw::model::ObjectId effect, const char* parameter)
    {
        return session.getEffect(effect)->getParameter(parameter).value_or(-1.0);
    }

    Engine engine;
    Session session{engine};
};

} // namespace

TEST_CASE("A preset of an instrument is saved, loaded in place and undone in one step",
          "[controller][presets]")
{
    daw::test::TemporaryDirectory directory;
    Studio studio;
    auto& session = studio.session;
    const auto keys = session.addMidiTrack("Keys", "synth");
    const auto synth = session.getProject().getTrack(0).getInstrument()->getId();
    session.setEffectParameter(synth, "cutoff", 500.0);

    const auto settings = session.getEffectSettings(synth);
    REQUIRE(settings);
    REQUIRE(daw::controller::savePreset(directory.file("Presets"), "Dark", *settings).wasOk());
    const auto files = daw::controller::listPresets(
        daw::controller::presetFolder(directory.file("Presets"), *settings));
    REQUIRE(files.size() == 1);
    daw::model::EffectSettings loaded;
    REQUIRE(daw::controller::loadPreset(files[0], loaded).wasOk());

    session.setEffectParameter(synth, "cutoff", 8000.0);
    session.setEffectParameter(synth, "resonance", 5.0);
    const auto resonance = settings->parameters;
    REQUIRE(session.applyPreset(synth, loaded).wasOk());
    CHECK(studio.value(synth, "cutoff") == 500.0);
    CHECK(studio.value(synth, "resonance") != 5.0);
    session.undo();
    CHECK(studio.value(synth, "cutoff") == 8000.0);
    CHECK(studio.value(synth, "resonance") == 5.0);
    session.redo();
    CHECK(studio.value(synth, "cutoff") == 500.0);

    // Not into something else.
    const auto effect = session.addEffect(ChainOwner::track(keys), "delay");
    CHECK(session.applyPreset(effect, loaded).failed());

    // From the browser onto empty space: a new MIDI track with it, one step.
    daw::controller::PluginCatalogue catalogue;
    const auto item = daw::controller::browserItemFor(catalogue, loaded);
    REQUIRE(item);
    const auto added = daw::controller::addFromBrowser(session, *item, {}, &loaded);
    REQUIRE(added != 0);
    CHECK(studio.value(added, "cutoff") == 500.0);
    CHECK(session.getProject().getNumTracks() == 2);
    session.undo();
    CHECK(session.getProject().getNumTracks() == 1);
}

TEST_CASE("A kit keeps its own copy of the samples; newer and broken presets are refused",
          "[controller][presets]")
{
    daw::test::TemporaryDirectory directory;
    const auto kick = directory.file("kick.wav");
    juce::AudioBuffer<float> sound(1, 480);
    sound.clear();
    REQUIRE(daw::test::writeAudioFile(kick, daw::test::AudioFileType::wav, sound, 48000.0, 16));

    Studio studio;
    auto& session = studio.session;
    session.addMidiTrack("Drums", "drums");
    const auto drums = session.getProject().getTrack(0).getInstrument()->getId();
    session.setInstrumentFile(drums, "pad1", kick);
    REQUIRE(daw::controller::savePreset(directory.file("Presets"), "My kit",
                                        *session.getEffectSettings(drums))
                .wasOk());

    REQUIRE(kick.deleteFile());
    const auto folder = directory.file("Presets").getChildFile("drums");
    daw::model::EffectSettings loaded;
    REQUIRE(daw::controller::loadPreset(folder.getChildFile("My kit.micpreset"), loaded).wasOk());
    REQUIRE(loaded.files.size() == 1);
    CHECK(loaded.files[0].second.existsAsFile());
    CHECK(loaded.files[0].second.isAChildOf(folder));
    CHECK_FALSE(folder.getChildFile("My kit.micpreset").loadFileAsString().contains(
        directory.file("").getFullPathName()));

    // Applying it elsewhere sets that pad and empties the others.
    session.setInstrumentFile(drums, "pad2", loaded.files[0].second);
    REQUIRE(session.applyPreset(drums, loaded).wasOk());
    CHECK(session.getEffect(drums)->getFile("pad1") == loaded.files[0].second);
    CHECK(session.getEffect(drums)->getFile("pad2") == juce::File());

    CHECK(daw::model::readPreset(R"({"presetVersion": 2, "effect": {}})", folder, loaded)
              .getErrorMessage()
              .contains("newer"));
    CHECK(daw::model::readPreset("nonsense", folder, loaded).failed());
    CHECK(daw::controller::savePreset(directory.file("Presets"), "  ", loaded).failed());
}

TEST_CASE("The factory presets install once, load, and their sounds are there",
          "[controller][presets]")
{
    daw::test::TemporaryDirectory directory;
    const auto root = directory.file("Presets");
    daw::controller::installFactoryPresets(root);

    daw::model::EffectSettings kit;
    REQUIRE(daw::controller::loadPreset(root.getChildFile("drums/Factory kit.micpreset"), kit).wasOk());
    REQUIRE(kit.files.size() == 16);
    for (const auto& [key, file] : kit.files)
        CHECK(file.existsAsFile());

    Studio studio;
    studio.session.addMidiTrack("Keys", "synth");
    const auto synth = studio.session.getProject().getTrack(0).getInstrument()->getId();
    const auto presets = daw::controller::listPresets(root.getChildFile("synth"));
    REQUIRE(presets.size() == 4);
    for (const auto& file : presets)
    {
        daw::model::EffectSettings settings;
        REQUIRE(daw::controller::loadPreset(file, settings).wasOk());
        // Every value is one the synth takes as written.
        REQUIRE(studio.session.applyPreset(synth, settings).wasOk());
        for (const auto& [id, value] : settings.parameters)
        {
            INFO(file.getFileName() << " " << id);
            CHECK(studio.value(synth, id.toRawUTF8()) == value);
        }
    }

    REQUIRE(presets[0].deleteFile());
    daw::controller::installFactoryPresets(root);
    CHECK_FALSE(presets[0].existsAsFile());
}
