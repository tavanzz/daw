#include "daw/controller/ProjectSafety.h"
#include "daw/controller/Session.h"
#include "daw/model/ProjectFile.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>

using daw::controller::ProjectRecovery;
using daw::controller::Session;
using daw::test::TemporaryDirectory;

namespace
{
struct Fixture
{
    daw::engine::Engine engine;
    Session session{engine, {daw::engine::io::DiskStreamer::Mode::manual}};
};

juce::Array<juce::File> backupsIn(const juce::File& folder)
{
    return folder.getChildFile("Backups").findChildFiles(juce::File::findFiles, false, "*.micin");
}
} // namespace

TEST_CASE("Saving over a project keeps the earlier save as a backup, ten at most",
          "[controller][safety]")
{
    TemporaryDirectory directory;
    const auto file = directory.file("Song.micin");
    Fixture fixture;
    auto& session = fixture.session;

    session.addTrack();
    REQUIRE(session.saveProject(file).wasOk());
    CHECK(backupsIn(file.getParentDirectory()).isEmpty()); // nothing to keep yet

    const auto first = file.loadFileAsString();
    session.addTrack();
    REQUIRE(session.saveProject(file).wasOk());
    auto backups = backupsIn(file.getParentDirectory());
    REQUIRE(backups.size() == 1);
    CHECK(daw::controller::isBackup(backups[0]));
    CHECK(backups[0].loadFileAsString() == first);

    const auto start = juce::Time(2030, 0, 1, 12, 0);
    for (int i = 0; i < 15; ++i)
        REQUIRE(daw::controller::keepBackup(file, start + juce::RelativeTime::seconds(i)));
    backups = backupsIn(file.getParentDirectory());
    CHECK(backups.size() == daw::controller::backupsToKeep);
    CHECK(file.getParentDirectory()
              .getChildFile("Backups/Song 2030-01-01 12-00-14.micin")
              .existsAsFile());
    CHECK_FALSE(file.getParentDirectory()
                    .getChildFile("Backups/Song 2030-01-01 12-00-04.micin")
                    .existsAsFile());
}

TEST_CASE("A backup opens as a new project and finds the project's audio", "[controller][safety]")
{
    TemporaryDirectory directory;
    const auto audio = directory.file("audio.wav");
    juce::AudioBuffer<float> samples(2, 480);
    samples.clear();
    REQUIRE(daw::test::writeAudioFile(audio, daw::test::AudioFileType::wav, samples, 48000.0, 24));
    const auto file = directory.file("Song.micin");

    Fixture fixture;
    auto& session = fixture.session;
    session.importAudio({audio}, 0);
    REQUIRE(session.waitForLoads(30000));
    REQUIRE(session.saveProject(file).wasOk());
    REQUIRE(session.saveProject(file).wasOk());
    const auto backup = backupsIn(file.getParentDirectory()).getFirst();

    REQUIRE(session.openProject(backup).wasOk());
    CHECK(session.getProjectFile() == juce::File());
    CHECK(session.hasUnsavedChanges());
    CHECK(session.getProject().getTrack(0).getClip(0).getAudioFile() == audio);
}

TEST_CASE("Unsaved changes get a recovery copy after a while, gone once saved",
          "[controller][safety]")
{
    TemporaryDirectory directory;
    const auto folder = directory.file("Recovery");
    const auto copies = [&folder] {
        return folder.findChildFiles(juce::File::findFiles, false, "*.recovery");
    };
    Fixture fixture;
    auto& session = fixture.session;
    ProjectRecovery recovery(folder);

    recovery.update(session, 0.0);
    recovery.update(session, 1000.0);
    CHECK(copies().isEmpty()); // nothing changed

    session.addTrack();
    recovery.update(session, 2000.0);
    recovery.update(session, 2000.0 + ProjectRecovery::intervalSeconds - 1.0);
    CHECK(copies().isEmpty());
    recovery.update(session, 2000.0 + ProjectRecovery::intervalSeconds);
    REQUIRE(copies().size() == 1);
    CHECK(recovery.findAbandoned().empty()); // its own is not offered

    REQUIRE(session.saveProject(directory.file("Song.micin")).wasOk());
    recovery.update(session, 3000.0);
    CHECK(copies().isEmpty());
}

TEST_CASE("An abandoned recovery copy opens as unsaved changes to its project",
          "[controller][safety]")
{
    TemporaryDirectory directory;
    const auto folder = directory.file("Recovery");
    const auto file = directory.file("Song.micin");
    Fixture fixture;
    auto& session = fixture.session;
    session.addTrack();
    REQUIRE(session.saveProject(file).wasOk());
    const auto saved = file.loadFileAsString();
    session.addTrack();

    ProjectRecovery recovery(folder);
    REQUIRE(recovery.writeNow(session));
    // What a crash leaves: the copy, held by nobody.
    const auto copy = folder.findChildFiles(juce::File::findFiles, false, "*.recovery").getFirst();
    REQUIRE(copy.copyFileTo(folder.getChildFile("crashed.recovery")));

    const auto abandoned = recovery.findAbandoned();
    REQUIRE(abandoned.size() == 1);
    CHECK(abandoned[0].projectFile == file);

    session.newProject();
    REQUIRE(session.openRecovered(abandoned[0].project, abandoned[0].projectFile).wasOk());
    CHECK(session.getProject().getNumTracks() == 2);
    CHECK(session.getProjectFile() == file);
    CHECK(session.hasUnsavedChanges());
    CHECK(file.loadFileAsString() == saved); // untouched until Save

    ProjectRecovery::remove(abandoned[0]);
    CHECK(recovery.findAbandoned().empty());
}
