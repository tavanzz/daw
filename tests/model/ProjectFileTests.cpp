#include "daw/model/FormatVersion.h"
#include "daw/model/ProjectFile.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <bit>
#include <cstdint>
#include <set>

using Catch::Matchers::ContainsSubstring;
using daw::model::AutomationTarget;
using daw::model::ClipBounds;
using daw::model::ControllerType;
using daw::model::FormatMigration;
using daw::model::GridDivision;
using daw::model::loadProject;
using daw::model::Project;
using daw::model::saveProject;
using daw::model::Ticks;
using daw::model::ticksPerSecond;
using daw::test::TemporaryDirectory;

namespace
{

Project makeSampleProject(const juce::File& audioFile)
{
    Project project;
    project.setTempo(128.0);
    project.setTimeSignature({6, 8});
    project.setLoopEnabled(true);
    project.setLoopRange(ticksPerSecond, ticksPerSecond * 3);
    project.setGridDivision(GridDivision::sixteenth);
    project.setMasterVolume(0.5);
    project.setMetronomeEnabled(true);
    project.setMetronomeVolume(0.25);
    project.setCountInEnabled(true);
    project.setCountInBars(2);
    project.setPunchEnabled(true);
    project.setRecordingBitsPerSample(32);

    auto track = project.addTrack("Track 1");
    track.setVolume(0.25);
    track.setPan(-0.5);
    track.setMuted(true);
    track.setInput({2, true});
    track.setMonitoring(daw::model::MonitoringMode::on);
    track.setArmed(true);
    track.addClip(audioFile, {ticksPerSecond / 2, 0, ticksPerSecond * 5});

    // Version 4: a bus with an effect and automation; an effect, a send and
    // automation on the track; an effect and automation on the master.
    auto bus = project.addBus("Reverb");
    bus.setVolume(0.5);
    bus.setPan(0.25);
    bus.getEffects().add("reverb", -1, {{"decay", 2.5}, {"mix", 100.0}});
    bus.getAutomation().getOrAddLane(AutomationTarget::volume()).addPoint({0, 0.5, 0.0});

    auto equaliser = track.getEffects().add("equaliser", -1, {{"bell1Gain", -3.5}});
    equaliser.setBypassed(true);
    equaliser.setExtraState(juce::MemoryBlock("state", 5));
    auto send = track.addSend(bus.getId());
    send.setLevel(0.75);
    send.setPreFader(true);
    auto gainLane = track.getAutomation().getOrAddLane(
        AutomationTarget::effectParameter(equaliser.getId(), "bell1Gain"));
    gainLane.addPoint({ticksPerSecond, 0.25, 0.5});
    gainLane.addPoint({ticksPerSecond * 2, 1.0, 0.0});
    track.getAutomation()
        .getOrAddLane(AutomationTarget::sendLevel(send.getId()))
        .addPoint({0, 0.75, -0.25});
    track.getAutomation().setMode(daw::model::AutomationMode::off);

    project.getMasterEffects().add("limiter", -1, {{"ceiling", -1.0}});
    project.getMasterAutomation()
        .getOrAddLane(AutomationTarget::volume())
        .addPoint({ticksPerSecond * 4, 0.0, 0.0});

    // Version 5: a MIDI track with an instrument playing a file, its MIDI input and
    // channel, automation of an instrument parameter, and a MIDI clip with notes and
    // controllers.
    auto keys = project.addTrack("Keys", daw::model::TrackKind::midi);
    keys.setMidiInput({"Keystation 49", 2});
    keys.setMidiChannel(3);
    keys.setMonitoring(daw::model::MonitoringMode::automatic);
    auto sampler = keys.setInstrument("sampler", {{"root", 60.0}});
    sampler.setFile("sample", audioFile.getSiblingFile("piano.wav"));
    keys.getAutomation()
        .getOrAddLane(AutomationTarget::effectParameter(sampler.getId(), "root"))
        .addPoint({0, 0.5, 0.0});
    keys.addMidiClip("Chords", {ticksPerSecond, ticksPerSecond / 4, ticksPerSecond * 2},
                     {{0, ticksPerSecond / 2, ticksPerSecond / 2, 64, 90},
                      {0, 0, ticksPerSecond / 2, 60, 100}},
                     {{ControllerType::pitchBend(), ticksPerSecond / 4, 10000},
                      {ControllerType::controlChange(1), 0, 64},
                      {ControllerType::channelPressure(), 0, 30}});

    // Version 6: a plugin effect with its state, a parameter set and automated.
    auto plugin = keys.getEffects().add(daw::model::pluginEffectType, -1, {{"7", 0.25}});
    plugin.setPlugin({"VST3", -1234567, "Pro-Q 3", "FabFilter", "3.21", "Fx|EQ",
                      "/Library/Audio/Plug-Ins/VST3/FabFilter Pro-Q 3.vst3", false});
    plugin.setExtraState(juce::MemoryBlock("plugin state", 12));
    keys.getAutomation()
        .getOrAddLane(AutomationTarget::effectParameter(plugin.getId(), "7"))
        .addPoint({ticksPerSecond, 1.0, 0.0});
    return project;
}

juce::String errorFor(const juce::String& json)
{
    return daw::model::fromJson(json, juce::File::getCurrentWorkingDirectory()).error;
}

} // namespace

TEST_CASE("The file format is exactly the documented JSON", "[model][file]")
{
    // A golden file: if this changes, the format changed. Bump currentFormatVersion
    // and add a migration, then update this text.
    const auto expected = R"({
  "format": "daw-project",
  "formatVersion": 10,
  "project": {
    "tempo": 128.0,
    "timeSignature": {
      "numerator": 6,
      "denominator": 8
    },
    "loop": {
      "enabled": true,
      "start": 282240000,
      "end": 846720000
    },
    "snap": {
      "enabled": true,
      "grid": "1/16"
    },
    "master": {
      "volume": 0.5,
      "effects": [
        {
          "id": 7,
          "type": "limiter",
          "bypass": false,
          "parameters": {
            "ceiling": -1.0
          }
        }
      ],
      "automation": {
        "mode": "read",
        "lanes": [
          {
            "target": "volume",
            "points": [
              {
                "position": 1128960000,
                "value": 0.0,
                "curve": 0.0
              }
            ]
          }
        ]
      }
    },
    "metronome": {
      "enabled": true,
      "volume": 0.25
    },
    "countIn": {
      "enabled": true,
      "bars": 2
    },
    "punch": {
      "enabled": true
    },
    "recording": {
      "bitsPerSample": 32
    },
    "buses": [
      {
        "id": 3,
        "name": "Reverb",
        "volume": 0.5,
        "pan": 0.25,
        "mute": false,
        "effects": [
          {
            "id": 4,
            "type": "reverb",
            "bypass": false,
            "parameters": {
              "decay": 2.5,
              "mix": 100.0
            }
          }
        ],
        "automation": {
          "mode": "read",
          "lanes": [
            {
              "target": "volume",
              "points": [
                {
                  "position": 0,
                  "value": 0.5,
                  "curve": 0.0
                }
              ]
            }
          ]
        }
      }
    ],
    "tracks": [
      {
        "id": 1,
        "kind": "audio",
        "name": "Track 1",
        "volume": 0.25,
        "pan": -0.5,
        "mute": true,
        "solo": false,
        "input": {
          "channel": 3,
          "stereo": true
        },
        "monitoring": "on",
        "armed": true,
        "effects": [
          {
            "id": 5,
            "type": "equaliser",
            "bypass": true,
            "parameters": {
              "bell1Gain": -3.5
            },
            "data": "c3RhdGU="
          }
        ],
        "sends": [
          {
            "id": 6,
            "bus": 3,
            "level": 0.75,
            "preFader": true
          }
        ],
        "automation": {
          "mode": "off",
          "lanes": [
            {
              "target": "effect:5:bell1Gain",
              "points": [
                {
                  "position": 282240000,
                  "value": 0.25,
                  "curve": 0.5
                },
                {
                  "position": 564480000,
                  "value": 1.0,
                  "curve": 0.0
                }
              ]
            },
            {
              "target": "send:6",
              "points": [
                {
                  "position": 0,
                  "value": 0.75,
                  "curve": -0.25
                }
              ]
            }
          ]
        },
        "clips": [
          {
            "id": 2,
            "kind": "audio",
            "audioFile": "audio/drums.wav",
            "position": 141120000,
            "offset": 0,
            "length": 1411200000
          }
        ]
      },
      {
        "id": 8,
        "kind": "midi",
        "name": "Keys",
        "volume": 1.0,
        "pan": 0.0,
        "mute": false,
        "solo": false,
        "midiInput": {
          "device": "Keystation 49",
          "channel": 2
        },
        "midiChannel": 3,
        "instrument": {
          "id": 9,
          "type": "sampler",
          "bypass": false,
          "parameters": {
            "root": 60.0
          },
          "files": {
            "sample": "audio/piano.wav"
          }
        },
        "monitoring": "auto",
        "armed": false,
        "effects": [
          {
            "id": 11,
            "type": "plugin",
            "bypass": false,
            "parameters": {
              "7": 0.25
            },
            "plugin": {
              "format": "VST3",
              "uniqueId": -1234567,
              "name": "Pro-Q 3",
              "manufacturer": "FabFilter",
              "version": "3.21",
              "category": "Fx|EQ",
              "identifier": "/Library/Audio/Plug-Ins/VST3/FabFilter Pro-Q 3.vst3",
              "instrument": false
            },
            "data": "cGx1Z2luIHN0YXRl"
          }
        ],
        "sends": [],
        "automation": {
          "mode": "read",
          "lanes": [
            {
              "target": "effect:9:root",
              "points": [
                {
                  "position": 0,
                  "value": 0.5,
                  "curve": 0.0
                }
              ]
            },
            {
              "target": "effect:11:7",
              "points": [
                {
                  "position": 282240000,
                  "value": 1.0,
                  "curve": 0.0
                }
              ]
            }
          ]
        },
        "clips": [
          {
            "id": 10,
            "kind": "midi",
            "name": "Chords",
            "position": 282240000,
            "offset": 70560000,
            "length": 564480000,
            "notes": [
              {
                "id": 2,
                "start": 0,
                "length": 141120000,
                "key": 60,
                "velocity": 100
              },
              {
                "id": 1,
                "start": 141120000,
                "length": 141120000,
                "key": 64,
                "velocity": 90
              }
            ],
            "controllers": [
              {
                "type": "cc:1",
                "events": [
                  {
                    "position": 0,
                    "value": 64
                  }
                ]
              },
              {
                "type": "pitchBend",
                "events": [
                  {
                    "position": 70560000,
                    "value": 10000
                  }
                ]
              },
              {
                "type": "aftertouch",
                "events": [
                  {
                    "position": 0,
                    "value": 30
                  }
                ]
              }
            ]
          }
        ]
      }
    ]
  }
}
)";

    TemporaryDirectory directory;
    const auto file = directory.file("song.dawproject");
    REQUIRE(saveProject(makeSampleProject(directory.file("audio/drums.wav")), file).wasOk());

    juce::MemoryBlock bytes;
    REQUIRE(file.loadFileAsData(bytes));
    CHECK(bytes.toString().toStdString() == expected);
}

TEST_CASE("A saved project loads back identical", "[model][file]")
{
    TemporaryDirectory directory;
    Project project = makeSampleProject(directory.file("audio/drums.wav"));
    auto drums = project.addTrack("Drums");
    drums.setSoloed(true);
    drums.setVolume(0.7079457843841379); // -3 dB
    drums.addClip(directory.file("audio/kick.wav"), {0, 1234, 5678});
    drums.addClip(directory.file("audio/snare.aiff"), {Ticks{1} << 40, 0, std::nullopt});
    project.addTrack("Empty");
    project.addTrack(juce::CharPointer_UTF8("Voce \xc3\xa8 bella")).addClip(directory.file("v.wav"));
    project.setSnapEnabled(false);

    const auto file = directory.file(juce::String("song") + daw::model::projectFileExtension);
    REQUIRE(saveProject(project, file).wasOk());

    const auto loaded = loadProject(file);

    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == daw::model::currentFormatVersion);
    CHECK(loaded.project->isEquivalentTo(project));
    CHECK(daw::model::toJson(*loaded.project, directory.file("")) ==
          daw::model::toJson(project, directory.file("")));
    CHECK(loaded.project->getTrack(2).getId() == drums.getId());
    CHECK_FALSE(loaded.project->getTrack(2).getClip(1).getLength().has_value());
}

TEST_CASE("Audio inside the project folder is stored relative to it", "[model][file]")
{
    TemporaryDirectory directory;
    const auto inside = directory.file("audio/drums.wav");
    const auto outside = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("elsewhere")
                             .getChildFile("bass.wav");

    Project project;
    auto track = project.addTrack("Track 1");
    track.addClip(inside);
    track.addClip(outside);

    const auto json = daw::model::toJson(project, directory.file(""));

    CHECK_THAT(json.toStdString(), ContainsSubstring("\"audioFile\": \"audio/drums.wav\""));
    CHECK_THAT(json.toStdString(), ContainsSubstring(outside.getFullPathName().replace("\\", "\\\\").toStdString()));
}

TEST_CASE("A project folder can be moved with its audio", "[model][file]")
{
    TemporaryDirectory first;
    TemporaryDirectory second;
    const auto file = first.file("song.dawproject");
    REQUIRE(saveProject(makeSampleProject(first.file("audio/drums.wav")), file).wasOk());

    const auto movedFile = second.file("song.dawproject");
    REQUIRE(file.copyFileTo(movedFile));

    const auto loaded = loadProject(movedFile);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.project->getTrack(0).getClip(0).getAudioFile() == second.file("audio/drums.wav"));
}

TEST_CASE("Saving replaces an existing project file", "[model][file]")
{
    TemporaryDirectory directory;
    const auto file = directory.file("song.dawproject");
    REQUIRE(file.replaceWithText("old contents"));

    REQUIRE(saveProject(makeSampleProject(directory.file("a.wav")), file).wasOk());
    CHECK(loadProject(file).succeeded());
}

TEST_CASE("Saving into a missing folder fails with a message", "[model][file]")
{
    TemporaryDirectory directory;
    const auto result = saveProject(Project(), directory.file("missing/song.dawproject"));

    CHECK(result.failed());
    CHECK_THAT(result.getErrorMessage().toStdString(),
               ContainsSubstring("Could not save \"song.dawproject\""));
}

TEST_CASE("Files that are not readable projects are refused with a reason", "[model][file]")
{
    CHECK_THAT(errorFor("").toStdString(), ContainsSubstring("not valid JSON"));
    CHECK_THAT(errorFor("{ broken").toStdString(), ContainsSubstring("not valid JSON"));
    CHECK_THAT(errorFor("[1, 2]").toStdString(), ContainsSubstring("not a project file"));
    CHECK_THAT(errorFor(R"({"formatVersion": 1})").toStdString(),
               ContainsSubstring("not a project file"));
    CHECK_THAT(errorFor(R"({"format": "something-else", "formatVersion": 1})").toStdString(),
               ContainsSubstring("not a project file"));
    CHECK_THAT(errorFor(R"({"format": "daw-project"})").toStdString(),
               ContainsSubstring("no valid format version"));
    CHECK_THAT(errorFor(R"({"format": "daw-project", "formatVersion": 0})").toStdString(),
               ContainsSubstring("no valid format version"));
    CHECK_THAT(errorFor(R"({"format": "daw-project", "formatVersion": 1.5})").toStdString(),
               ContainsSubstring("no valid format version"));
    CHECK_THAT(errorFor(R"({"format": "daw-project", "formatVersion": 1})").toStdString(),
               ContainsSubstring("damaged (no project section)"));
    CHECK_THAT(
        errorFor(R"({"format": "daw-project", "formatVersion": 1, "project": {"tracks": 3}})")
            .toStdString(),
        ContainsSubstring("tracks is not a list"));
    CHECK_THAT(errorFor(R"({"format": "daw-project", "formatVersion": 1,
                            "project": {"tracks": [{"clips": [{"audioFile": 7}]}]}})")
                   .toStdString(),
               ContainsSubstring("a clip has no audio file"));
}

TEST_CASE("Projects from a newer version are refused, not half-read", "[model][file]")
{
    const auto newer = daw::model::currentFormatVersion + 1;
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": )" + juce::String(newer) +
            R"(, "project": {"tracks": []}})",
        juce::File());

    CHECK_FALSE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == newer);
    CHECK_THAT(loaded.error.toStdString(), ContainsSubstring("saved by a newer version"));
    CHECK_THAT(loaded.error.toStdString(), ContainsSubstring("Update the app"));
}

TEST_CASE("Opening a missing project file names it", "[model][file]")
{
    TemporaryDirectory directory;
    const auto loaded = loadProject(directory.file("gone.dawproject"));

    CHECK_FALSE(loaded.succeeded());
    CHECK_THAT(loaded.error.toStdString(),
               ContainsSubstring("Could not open \"gone.dawproject\": the file does not exist"));
}

TEST_CASE("Unknown fields are ignored", "[model][file]")
{
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 2, "futureThing": [1, 2],
            "project": {"loop": {"enabled": true, "shuffle": 3}, "colour": "red",
                        "tracks": [{"name": "A", "clips": [], "volume": 0.5, "hue": 7}]}})",
        juce::File());

    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.project->isLoopEnabled());
    CHECK(loaded.project->getTrack(0).getName() == "A");
    CHECK(loaded.project->getTrack(0).getVolume() == 0.5);
}

namespace
{
// A pretend history of the format: version 1 called the loop flag "repeat", version 2
// moved it into a "loop" object, version 3 added a track list where version 2 had a
// single track.
juce::var renameRepeatToLoop(juce::var json)
{
    auto* project = json["project"].getDynamicObject();
    auto loop = juce::var(new juce::DynamicObject());
    loop.getDynamicObject()->setProperty("enabled", project->getProperty("repeat"));
    project->setProperty("loop", loop);
    project->removeProperty("repeat");
    return json;
}

juce::var wrapSingleTrackInList(juce::var json)
{
    auto* project = json["project"].getDynamicObject();
    juce::Array<juce::var> tracks;
    tracks.add(project->getProperty("track"));
    project->setProperty("tracks", tracks);
    project->removeProperty("track");
    return json;
}
} // namespace

TEST_CASE("Older files are upgraded through every migration in order", "[model][file]")
{
    const std::array<FormatMigration, 2> history{renameRepeatToLoop, wrapSingleTrackInList};
    const auto versionOne = R"({"format": "daw-project", "formatVersion": 1,
                                "project": {"repeat": true, "track": {"name": "Old"}}})";

    const auto loaded = daw::model::detail::fromJson(versionOne, juce::File(), history);

    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == 1);
    CHECK(loaded.project->isLoopEnabled());
    REQUIRE(loaded.project->getNumTracks() == 1);
    CHECK(loaded.project->getTrack(0).getName() == "Old");

    // A version 2 file only goes through the second migration.
    const auto versionTwo = R"({"format": "daw-project", "formatVersion": 2,
                                "project": {"loop": {"enabled": false},
                                            "track": {"name": "Mid"}}})";
    const auto fromTwo = daw::model::detail::fromJson(versionTwo, juce::File(), history);
    REQUIRE(fromTwo.succeeded());
    CHECK(fromTwo.project->getTrack(0).getName() == "Mid");

    // And version 4 is newer than this pretend build understands.
    const auto versionFour = R"({"format": "daw-project", "formatVersion": 4, "project": {}})";
    CHECK_FALSE(daw::model::detail::fromJson(versionFour, juce::File(), history).succeeded());
}

TEST_CASE("A version 1 project opens after the migration to version 2", "[model][file]")
{
    // Written by Phase 1 (v0.1.0): the golden text of format version 1.
    const auto versionOne = R"({
  "format": "daw-project",
  "formatVersion": 1,
  "project": {
    "loopEnabled": true,
    "tracks": [
      {
        "name": "Track 1",
        "clips": [
          {
            "audioFile": "audio/drums.wav"
          }
        ]
      }
    ]
  }
}
)";

    TemporaryDirectory directory;
    const auto file = directory.file("phase1.dawproject");
    REQUIRE(file.replaceWithText(versionOne));

    const auto loaded = loadProject(file);
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == 1);

    const auto& project = *loaded.project;
    CHECK(project.isLoopEnabled());
    CHECK(project.getLoopStart() == 0); // an empty region: the whole project, as in Phase 1
    CHECK(project.getLoopEnd() == 0);
    CHECK(project.getTempoMap() == daw::model::TempoMap(120.0, {4, 4}));
    CHECK(project.isSnapEnabled());
    CHECK(project.getGridDivision() == GridDivision::automatic);
    CHECK(project.getMasterVolume() == 1.0);

    REQUIRE(project.getNumTracks() == 1);
    const auto track = project.getTrack(0);
    CHECK(track.getName() == "Track 1");
    CHECK(track.getVolume() == 1.0);
    CHECK(track.getPan() == 0.0);
    CHECK_FALSE(track.isMuted());
    CHECK_FALSE(track.isSoloed());
    CHECK(track.getId() > 0);

    REQUIRE(track.getNumClips() == 1);
    const auto clip = track.getClip(0);
    CHECK(clip.getAudioFile() == directory.file("audio/drums.wav"));
    CHECK(clip.getBounds() == ClipBounds{0, 0, std::nullopt}); // the whole file, from 0
    CHECK(clip.getId() > 0);
    CHECK(clip.getId() != track.getId());

    // Saving writes the current version, which loads back the same.
    REQUIRE(saveProject(project, file).wasOk());
    const auto reloaded = loadProject(file);
    REQUIRE(reloaded.succeeded());
    CHECK(reloaded.fileFormatVersion == daw::model::currentFormatVersion);
    CHECK(reloaded.project->isEquivalentTo(project));
}

TEST_CASE("A version 2 project opens after the migration to version 3", "[model][file]")
{
    // Written by Phase 2 (v0.2.0): the golden text of format version 2.
    const auto versionTwo = R"({
  "format": "daw-project",
  "formatVersion": 2,
  "project": {
    "tempo": 128.0,
    "timeSignature": {
      "numerator": 6,
      "denominator": 8
    },
    "loop": {
      "enabled": true,
      "start": 282240000,
      "end": 846720000
    },
    "snap": {
      "enabled": true,
      "grid": "1/16"
    },
    "master": {
      "volume": 0.5
    },
    "tracks": [
      {
        "id": 1,
        "name": "Track 1",
        "volume": 0.25,
        "pan": -0.5,
        "mute": true,
        "solo": false,
        "clips": [
          {
            "id": 2,
            "audioFile": "audio/drums.wav",
            "position": 141120000,
            "offset": 0,
            "length": 1411200000
          }
        ]
      }
    ]
  }
}
)";

    TemporaryDirectory directory;
    const auto file = directory.file("phase2.dawproject");
    REQUIRE(file.replaceWithText(versionTwo));

    const auto loaded = loadProject(file);
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == 2);

    const auto& project = *loaded.project;
    CHECK(project.getTempoMap() == daw::model::TempoMap(128.0, {6, 8}));
    CHECK(project.isLoopEnabled());
    CHECK(project.getLoopEnd() == ticksPerSecond * 3);
    CHECK(project.getGridDivision() == GridDivision::sixteenth);
    CHECK(project.getMasterVolume() == 0.5);

    // Recording settings: those of a new project.
    CHECK_FALSE(project.isMetronomeEnabled());
    CHECK(project.getMetronomeVolume() == Project::defaultMetronomeVolume);
    CHECK_FALSE(project.isCountInEnabled());
    CHECK(project.getCountInBars() == 1);
    CHECK_FALSE(project.isPunchEnabled());
    CHECK(project.getRecordingBitsPerSample() == 24);

    REQUIRE(project.getNumTracks() == 1);
    const auto track = project.getTrack(0);
    CHECK(track.getId() == 1);
    CHECK(track.getVolume() == 0.25);
    CHECK(track.isMuted());
    CHECK(track.getInput() == daw::model::TrackInput{0, false});
    CHECK(track.getMonitoring() == daw::model::MonitoringMode::automatic);
    CHECK_FALSE(track.isArmed());

    REQUIRE(track.getNumClips() == 1);
    CHECK(track.getClip(0).getAudioFile() == directory.file("audio/drums.wav"));
    CHECK(track.getClip(0).getBounds() ==
          ClipBounds{ticksPerSecond / 2, 0, ticksPerSecond * 5});

    REQUIRE(saveProject(project, file).wasOk());
    const auto reloaded = loadProject(file);
    REQUIRE(reloaded.succeeded());
    CHECK(reloaded.fileFormatVersion == daw::model::currentFormatVersion);
    CHECK(reloaded.project->isEquivalentTo(project));
}

TEST_CASE("Missing, invalid and repeated ids are replaced by new ones", "[model][file]")
{
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 2, "project": {"tracks": [
              {"id": 5, "clips": [{"id": 5, "audioFile": "a.wav"}, {"audioFile": "b.wav"}]},
              {"id": -3, "clips": [{"id": 9, "audioFile": "c.wav"}]}]}})",
        juce::File());

    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    const auto& project = *loaded.project;

    CHECK(project.getTrack(0).getId() == 5);
    CHECK(project.getTrack(1).getClip(0).getId() == 9);

    std::set<daw::model::ObjectId> ids{project.getTrack(0).getId(), project.getTrack(1).getId(),
                                       project.getTrack(0).getClip(0).getId(),
                                       project.getTrack(0).getClip(1).getId(),
                                       project.getTrack(1).getClip(0).getId()};
    CHECK(ids.size() == 5);
    CHECK(ids.count(0) == 0);
}

TEST_CASE("Version 2 fields of the wrong type make the file damaged", "[model][file]")
{
    const auto errorForProject = [](const juce::String& projectJson) {
        return errorFor(R"({"format": "daw-project", "formatVersion": 2, "project": )" +
                        projectJson + "}")
            .toStdString();
    };

    CHECK_THAT(errorForProject(R"({"tempo": "fast"})"), ContainsSubstring("tempo"));
    CHECK_THAT(errorForProject(R"({"timeSignature": {"numerator": 4, "denominator": 3}})"),
               ContainsSubstring("time signature"));
    CHECK_THAT(errorForProject(R"({"timeSignature": 7})"), ContainsSubstring("time signature"));
    CHECK_THAT(errorForProject(R"({"loop": {"enabled": 1}})"), ContainsSubstring("loop"));
    CHECK_THAT(errorForProject(R"({"loop": {"start": 1.5}})"), ContainsSubstring("loop region"));
    CHECK_THAT(errorForProject(R"({"snap": {"enabled": "yes"}})"), ContainsSubstring("snap"));
    CHECK_THAT(errorForProject(R"({"master": {"volume": true}})"),
               ContainsSubstring("master volume"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"pan": "left"}]})"),
               ContainsSubstring("volume or pan"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"solo": 0}]})"), ContainsSubstring("mute or solo"));
    CHECK_THAT(
        errorForProject(R"({"tracks": [{"clips": [{"audioFile": "a.wav", "length": 2.5}]}]})"),
        ContainsSubstring("whole ticks"));

    // Inputs count from 1 in the file; 0 is none.
    const auto inputs = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 3, "project": {"tracks": [
              {"input": {"channel": 0}}, {"input": {"channel": 4, "stereo": true}}, {}]}})",
        juce::File());
    REQUIRE(inputs.succeeded());
    CHECK(inputs.project->getTrack(0).getInput().isNone());
    CHECK(inputs.project->getTrack(1).getInput() == daw::model::TrackInput{2, true});
    CHECK(inputs.project->getTrack(2).getInput() == daw::model::TrackInput{0, false});

    // An unknown grid name is not worth refusing a project for.
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 2, "project": {"snap": {"grid": "1/7"}}})",
        juce::File());
    REQUIRE(loaded.succeeded());
    CHECK(loaded.project->getGridDivision() == GridDivision::automatic);
}

TEST_CASE("Version 3 fields of the wrong type make the file damaged", "[model][file]")
{
    const auto errorForProject = [](const juce::String& projectJson) {
        return errorFor(R"({"format": "daw-project", "formatVersion": 3, "project": )" +
                        projectJson + "}")
            .toStdString();
    };

    CHECK_THAT(errorForProject(R"({"metronome": {"enabled": 1}})"), ContainsSubstring("metronome"));
    CHECK_THAT(errorForProject(R"({"metronome": {"volume": "loud"}})"),
               ContainsSubstring("metronome"));
    CHECK_THAT(errorForProject(R"({"countIn": {"bars": 1.5}})"), ContainsSubstring("count-in"));
    CHECK_THAT(errorForProject(R"({"punch": {"enabled": "no"}})"), ContainsSubstring("punch"));
    CHECK_THAT(errorForProject(R"({"recording": {"bitsPerSample": "24"}})"),
               ContainsSubstring("recording format"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"input": {"channel": "1"}}]})"),
               ContainsSubstring("input"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"input": {"channel": 65}}]})"),
               ContainsSubstring("input"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"input": {"stereo": 1}}]})"),
               ContainsSubstring("input"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"armed": "yes"}]})"), ContainsSubstring("arm"));

    // Values that are merely unknown fall back to the defaults.
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 3, "project": {
              "countIn": {"bars": 9}, "recording": {"bitsPerSample": 20},
              "tracks": [{"monitoring": "loud"}]}})",
        juce::File());
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.project->getCountInBars() == Project::maximumCountInBars);
    CHECK(loaded.project->getRecordingBitsPerSample() == 24);
    CHECK(loaded.project->getTrack(0).getMonitoring() == daw::model::MonitoringMode::automatic);
}

TEST_CASE("A version 3 project opens after the migration to version 4", "[model][file]")
{
    // Written by Phase 3 (v0.3.0): the golden text of format version 3.
    const auto versionThree = R"({
  "format": "daw-project",
  "formatVersion": 3,
  "project": {
    "tempo": 128.0,
    "timeSignature": {
      "numerator": 6,
      "denominator": 8
    },
    "loop": {
      "enabled": true,
      "start": 282240000,
      "end": 846720000
    },
    "snap": {
      "enabled": true,
      "grid": "1/16"
    },
    "master": {
      "volume": 0.5
    },
    "metronome": {
      "enabled": true,
      "volume": 0.25
    },
    "countIn": {
      "enabled": true,
      "bars": 2
    },
    "punch": {
      "enabled": true
    },
    "recording": {
      "bitsPerSample": 32
    },
    "tracks": [
      {
        "id": 1,
        "name": "Track 1",
        "volume": 0.25,
        "pan": -0.5,
        "mute": true,
        "solo": false,
        "input": {
          "channel": 3,
          "stereo": true
        },
        "monitoring": "on",
        "armed": true,
        "clips": [
          {
            "id": 2,
            "audioFile": "audio/drums.wav",
            "position": 141120000,
            "offset": 0,
            "length": 1411200000
          }
        ]
      }
    ]
  }
}
)";

    TemporaryDirectory directory;
    const auto file = directory.file("phase3.dawproject");
    REQUIRE(file.replaceWithText(versionThree));

    const auto loaded = loadProject(file);
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == 3);

    const auto& project = *loaded.project;
    CHECK(project.getMasterVolume() == 0.5);
    CHECK(project.isMetronomeEnabled());
    CHECK(project.getRecordingBitsPerSample() == 32);

    // No buses, no effects, no sends, no automation; automation reads.
    CHECK(project.getNumBuses() == 0);
    CHECK(project.getMasterEffects().getNumEffects() == 0);
    CHECK(project.getMasterAutomation().getNumLanes() == 0);
    REQUIRE(project.getNumTracks() == 1);
    const auto track = project.getTrack(0);
    CHECK(track.getId() == 1);
    CHECK(track.getVolume() == 0.25);
    CHECK(track.getInput() == daw::model::TrackInput{2, true});
    CHECK(track.getEffects().getNumEffects() == 0);
    CHECK(track.getNumSends() == 0);
    CHECK(track.getAutomation().getNumLanes() == 0);
    CHECK(track.getAutomation().getMode() == daw::model::AutomationMode::read);
    REQUIRE(track.getNumClips() == 1);
    CHECK(track.getClip(0).getId() == 2);

    REQUIRE(saveProject(project, file).wasOk());
    const auto reloaded = loadProject(file);
    REQUIRE(reloaded.succeeded());
    CHECK(reloaded.fileFormatVersion == daw::model::currentFormatVersion);
    CHECK(reloaded.project->isEquivalentTo(project));
}

TEST_CASE("Effect states load back exactly, at the precision effects use", "[model][file]")
{
    Project project;
    auto track = project.addTrack("Track");
    auto effect = track.getEffects().add("compressor", -1);
    const std::array<double, 8> values{0.1 + 0.2, -1234.56789012345678, 1.0e-300, 3.0e12,
                                       2.0 / 3.0, -0.0, 1.0e-7 / 3.0, 123456.789};
    for (std::size_t i = 0; i < values.size(); ++i)
        effect.setParameter("p" + juce::String(i), values[i]);
    juce::MemoryBlock extra;
    for (int i = 0; i < 1000; ++i)
        extra.append(&i, 1);
    effect.setExtraState(extra);

    TemporaryDirectory directory;
    const auto file = directory.file("states.dawproject");
    REQUIRE(saveProject(project, file).wasOk());
    const auto loaded = loadProject(file);
    REQUIRE(loaded.succeeded());

    const auto reloaded = loaded.project->getTrack(0).getEffects().getEffect(0);
    CHECK(reloaded.getType() == "compressor");
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        const auto value = reloaded.getParameter("p" + juce::String(i));
        REQUIRE(value.has_value());
        const double expected = static_cast<double>(static_cast<float>(values[i]));
        CHECK(std::bit_cast<std::uint64_t>(*value) == std::bit_cast<std::uint64_t>(expected));
    }
    CHECK(reloaded.getExtraState() == extra);
    CHECK(loaded.project->isEquivalentTo(project));
}

TEST_CASE("Sends and lanes that refer to what is not there are left out", "[model][file]")
{
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 4, "project": {
              "master": {"volume": 1.0, "automation": {"lanes": [
                  {"target": "pan", "points": [{"position": 0, "value": 0.5}]},
                  {"target": "volume", "points": [{"position": 0, "value": 0.5}]}]}},
              "buses": [{"id": 3, "name": "Real"}],
              "tracks": [{"id": 1,
                  "effects": [{"id": 4, "type": "equaliser"}],
                  "sends": [{"id": 5, "bus": 99}, {"id": 6, "bus": 3}, {"id": 7, "bus": 3}],
                  "automation": {"mode": "sideways", "lanes": [
                      {"target": "send:5", "points": [{"position": 0, "value": 1}]},
                      {"target": "send:6", "points": [{"position": 0, "value": 1}]},
                      {"target": "effect:4:bell1Gain", "points": []},
                      {"target": "effect:8:bell1Gain", "points": []},
                      {"target": "something:new", "points": []}]}}]}})",
        juce::File::getCurrentWorkingDirectory());

    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    const auto& project = *loaded.project;
    const auto track = project.getTrack(0);
    REQUIRE(track.getNumSends() == 1); // the one to bus 3; one per bus
    CHECK(track.getSend(0).getId() == 6);
    const auto automation = track.getAutomation();
    CHECK(automation.getMode() == daw::model::AutomationMode::read);
    REQUIRE(automation.getNumLanes() == 2);
    CHECK(automation.getLane(0).getTarget() == AutomationTarget::sendLevel(6));
    CHECK(automation.getLane(1).getTarget() == AutomationTarget::effectParameter(4, "bell1Gain"));
    REQUIRE(project.getMasterAutomation().getNumLanes() == 1); // the master has no pan
    CHECK(project.getMasterAutomation().getLane(0).getTarget() == AutomationTarget::volume());
}

TEST_CASE("Version 4 fields of the wrong type make the file damaged", "[model][file]")
{
    const auto errorForProject = [](const juce::String& project) {
        return errorFor(R"({"format": "daw-project", "formatVersion": 4, "project": )" + project + "}")
            .toStdString();
    };

    CHECK_THAT(errorForProject(R"({"buses": {}})"), ContainsSubstring("buses"));
    CHECK_THAT(errorForProject(R"({"buses": [{"volume": "loud"}]})"), ContainsSubstring("bus"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"effects": 1}]})"), ContainsSubstring("effects"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"effects": [{"bypass": true}]}]})"),
               ContainsSubstring("no type"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"effects": [{"type": "eq", "parameters": {"a": "b"}}]}]})"),
               ContainsSubstring("parameter"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"effects": [{"type": "eq", "data": "!!!"}]}]})"),
               ContainsSubstring("data"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"sends": [{"bus": "one"}]}]})"),
               ContainsSubstring("send"));
    CHECK_THAT(errorForProject(R"({"tracks": [{"automation": {"lanes": [{"target": "volume", "points": [{"position": 0.5}]}]}}]})"),
               ContainsSubstring("automation point"));
    CHECK_THAT(errorForProject(R"({"master": {"effects": [3]}})"), ContainsSubstring("master"));
}

TEST_CASE("A version 4 project opens after the migration to version 5", "[model][file]")
{
    // Written by Phase 4 and 5 (v0.4.0, v0.5.0): the golden text of format version 4.
    const auto versionFour = R"({
  "format": "daw-project",
  "formatVersion": 4,
  "project": {
    "tempo": 128.0,
    "timeSignature": {
      "numerator": 6,
      "denominator": 8
    },
    "loop": {
      "enabled": true,
      "start": 282240000,
      "end": 846720000
    },
    "snap": {
      "enabled": true,
      "grid": "1/16"
    },
    "master": {
      "volume": 0.5,
      "effects": [
        {
          "id": 7,
          "type": "limiter",
          "bypass": false,
          "parameters": {
            "ceiling": -1.0
          }
        }
      ],
      "automation": {
        "mode": "read",
        "lanes": [
          {
            "target": "volume",
            "points": [
              {
                "position": 1128960000,
                "value": 0.0,
                "curve": 0.0
              }
            ]
          }
        ]
      }
    },
    "metronome": {
      "enabled": true,
      "volume": 0.25
    },
    "countIn": {
      "enabled": true,
      "bars": 2
    },
    "punch": {
      "enabled": true
    },
    "recording": {
      "bitsPerSample": 32
    },
    "buses": [
      {
        "id": 3,
        "name": "Reverb",
        "volume": 0.5,
        "pan": 0.25,
        "mute": false,
        "effects": [
          {
            "id": 4,
            "type": "reverb",
            "bypass": false,
            "parameters": {
              "decay": 2.5,
              "mix": 100.0
            }
          }
        ],
        "automation": {
          "mode": "read",
          "lanes": [
            {
              "target": "volume",
              "points": [
                {
                  "position": 0,
                  "value": 0.5,
                  "curve": 0.0
                }
              ]
            }
          ]
        }
      }
    ],
    "tracks": [
      {
        "id": 1,
        "name": "Track 1",
        "volume": 0.25,
        "pan": -0.5,
        "mute": true,
        "solo": false,
        "input": {
          "channel": 3,
          "stereo": true
        },
        "monitoring": "on",
        "armed": true,
        "effects": [
          {
            "id": 5,
            "type": "equaliser",
            "bypass": true,
            "parameters": {
              "bell1Gain": -3.5
            },
            "data": "c3RhdGU="
          }
        ],
        "sends": [
          {
            "id": 6,
            "bus": 3,
            "level": 0.75,
            "preFader": true
          }
        ],
        "automation": {
          "mode": "off",
          "lanes": [
            {
              "target": "effect:5:bell1Gain",
              "points": [
                {
                  "position": 282240000,
                  "value": 0.25,
                  "curve": 0.5
                },
                {
                  "position": 564480000,
                  "value": 1.0,
                  "curve": 0.0
                }
              ]
            },
            {
              "target": "send:6",
              "points": [
                {
                  "position": 0,
                  "value": 0.75,
                  "curve": -0.25
                }
              ]
            }
          ]
        },
        "clips": [
          {
            "id": 2,
            "audioFile": "audio/drums.wav",
            "position": 141120000,
            "offset": 0,
            "length": 1411200000
          }
        ]
      }
    ]
  }
}
)";

    TemporaryDirectory directory;
    const auto file = directory.file("phase4.dawproject");
    REQUIRE(file.replaceWithText(versionFour));

    const auto loaded = loadProject(file);
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == 4);

    // Everything is audio, and everything else is as it was.
    const auto& project = *loaded.project;
    REQUIRE(project.getNumTracks() == 1);
    const auto track = project.getTrack(0);
    CHECK(track.getKind() == daw::model::TrackKind::audio);
    CHECK_FALSE(track.getInstrument().has_value());
    REQUIRE(track.getNumClips() == 1);
    CHECK_FALSE(track.getClip(0).isMidi());
    CHECK(track.getClip(0).getAudioFile() == directory.file("audio/drums.wav"));
    CHECK(track.getInput() == daw::model::TrackInput{2, true});
    CHECK(track.getEffects().getNumEffects() == 1);
    CHECK(track.getAutomation().getNumLanes() == 2);
    CHECK(project.getNumBuses() == 1);
    CHECK(project.getGridDivision() == GridDivision::sixteenth);

    // Saved again, it is the version 5 golden text without the MIDI track.
    REQUIRE(saveProject(project, file).wasOk());
    const auto reloaded = loadProject(file);
    REQUIRE(reloaded.succeeded());
    CHECK(reloaded.fileFormatVersion == daw::model::currentFormatVersion);
    CHECK(reloaded.project->isEquivalentTo(project));

    Project expected = makeSampleProject(directory.file("audio/drums.wav"));
    expected.removeTrack(1);
    CHECK(daw::model::toJson(project, directory.file("")) ==
          daw::model::toJson(expected, directory.file("")));
}

TEST_CASE("Version 5 fields of the wrong type make the file damaged", "[model][file]")
{
    const auto errorForTracks = [](const juce::String& tracks) {
        return errorFor(R"({"format": "daw-project", "formatVersion": 5, "project": {"tracks": )" +
                        tracks + "}}")
            .toStdString();
    };

    CHECK_THAT(errorForTracks(R"([{"kind": "video"}])"), ContainsSubstring("neither audio nor MIDI"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "midiChannel": 17}])"),
               ContainsSubstring("MIDI input or channel"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "midiInput": {"channel": "all"}}])"),
               ContainsSubstring("MIDI input or channel"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "instrument": 3}])"),
               ContainsSubstring("instrument"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "instrument": {"type": "sampler", "files": {"sample": 1}}}])"),
               ContainsSubstring("file"));
    CHECK_THAT(errorForTracks(R"([{"kind": "audio", "clips": [{"kind": "midi", "length": 10}]}])"),
               ContainsSubstring("kind"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "clips": [{"kind": "midi", "length": 0}]}])"),
               ContainsSubstring("MIDI clip"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "clips": [{"kind": "midi", "length": 10, "notes": [{"key": 128}]}]}])"),
               ContainsSubstring("note"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "clips": [{"kind": "midi", "length": 10, "notes": [{"velocity": 0}]}]}])"),
               ContainsSubstring("note"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "clips": [{"kind": "midi", "length": 10, "controllers": [{"type": "cc:1", "events": [{"position": 0, "value": 128}]}]}]}])"),
               ContainsSubstring("controller event"));
    CHECK_THAT(errorForTracks(R"([{"kind": "midi", "clips": [{"kind": "midi", "length": 10, "controllers": [{"type": "pitchBend", "events": [{"position": -1, "value": 0}]}]}]}])"),
               ContainsSubstring("controller event"));

    // A newer kind of controller is left out, not refused.
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 5, "project": {"tracks": [{"kind": "midi", "clips": [{"kind": "midi", "length": 10, "controllers": [{"type": "polyPressure:60", "events": [{"position": 0, "value": 1}]}, {"type": "pitchBend", "events": [{"position": 5, "value": 16383}]}]}]}]}})",
        juce::File());
    REQUIRE(loaded.succeeded());
    const daw::model::MidiClip clip(loaded.project->getTrack(0).getClip(0).getState());
    REQUIRE(clip.getControllerEvents().size() == 1);
    CHECK(clip.getControllerEvents()[0].value == 16383);
}

TEST_CASE("A version 5 project opens after the migration to version 6", "[model][file]")
{
    // Written by Phase 6 (v0.6.0): the golden text of format version 5.
    const auto versionFive = R"({
  "format": "daw-project",
  "formatVersion": 5,
  "project": {
    "tempo": 128.0,
    "timeSignature": {
      "numerator": 6,
      "denominator": 8
    },
    "loop": {
      "enabled": true,
      "start": 282240000,
      "end": 846720000
    },
    "snap": {
      "enabled": true,
      "grid": "1/16"
    },
    "master": {
      "volume": 0.5,
      "effects": [
        {
          "id": 7,
          "type": "limiter",
          "bypass": false,
          "parameters": {
            "ceiling": -1.0
          }
        }
      ],
      "automation": {
        "mode": "read",
        "lanes": [
          {
            "target": "volume",
            "points": [
              {
                "position": 1128960000,
                "value": 0.0,
                "curve": 0.0
              }
            ]
          }
        ]
      }
    },
    "metronome": {
      "enabled": true,
      "volume": 0.25
    },
    "countIn": {
      "enabled": true,
      "bars": 2
    },
    "punch": {
      "enabled": true
    },
    "recording": {
      "bitsPerSample": 32
    },
    "buses": [
      {
        "id": 3,
        "name": "Reverb",
        "volume": 0.5,
        "pan": 0.25,
        "mute": false,
        "effects": [
          {
            "id": 4,
            "type": "reverb",
            "bypass": false,
            "parameters": {
              "decay": 2.5,
              "mix": 100.0
            }
          }
        ],
        "automation": {
          "mode": "read",
          "lanes": [
            {
              "target": "volume",
              "points": [
                {
                  "position": 0,
                  "value": 0.5,
                  "curve": 0.0
                }
              ]
            }
          ]
        }
      }
    ],
    "tracks": [
      {
        "id": 1,
        "kind": "audio",
        "name": "Track 1",
        "volume": 0.25,
        "pan": -0.5,
        "mute": true,
        "solo": false,
        "input": {
          "channel": 3,
          "stereo": true
        },
        "monitoring": "on",
        "armed": true,
        "effects": [
          {
            "id": 5,
            "type": "equaliser",
            "bypass": true,
            "parameters": {
              "bell1Gain": -3.5
            },
            "data": "c3RhdGU="
          }
        ],
        "sends": [
          {
            "id": 6,
            "bus": 3,
            "level": 0.75,
            "preFader": true
          }
        ],
        "automation": {
          "mode": "off",
          "lanes": [
            {
              "target": "effect:5:bell1Gain",
              "points": [
                {
                  "position": 282240000,
                  "value": 0.25,
                  "curve": 0.5
                },
                {
                  "position": 564480000,
                  "value": 1.0,
                  "curve": 0.0
                }
              ]
            },
            {
              "target": "send:6",
              "points": [
                {
                  "position": 0,
                  "value": 0.75,
                  "curve": -0.25
                }
              ]
            }
          ]
        },
        "clips": [
          {
            "id": 2,
            "kind": "audio",
            "audioFile": "audio/drums.wav",
            "position": 141120000,
            "offset": 0,
            "length": 1411200000
          }
        ]
      },
      {
        "id": 8,
        "kind": "midi",
        "name": "Keys",
        "volume": 1.0,
        "pan": 0.0,
        "mute": false,
        "solo": false,
        "midiInput": {
          "device": "Keystation 49",
          "channel": 2
        },
        "midiChannel": 3,
        "instrument": {
          "id": 9,
          "type": "sampler",
          "bypass": false,
          "parameters": {
            "root": 60.0
          },
          "files": {
            "sample": "audio/piano.wav"
          }
        },
        "monitoring": "auto",
        "armed": false,
        "effects": [],
        "sends": [],
        "automation": {
          "mode": "read",
          "lanes": [
            {
              "target": "effect:9:root",
              "points": [
                {
                  "position": 0,
                  "value": 0.5,
                  "curve": 0.0
                }
              ]
            }
          ]
        },
        "clips": [
          {
            "id": 10,
            "kind": "midi",
            "name": "Chords",
            "position": 282240000,
            "offset": 70560000,
            "length": 564480000,
            "notes": [
              {
                "id": 2,
                "start": 0,
                "length": 141120000,
                "key": 60,
                "velocity": 100
              },
              {
                "id": 1,
                "start": 141120000,
                "length": 141120000,
                "key": 64,
                "velocity": 90
              }
            ],
            "controllers": [
              {
                "type": "cc:1",
                "events": [
                  {
                    "position": 0,
                    "value": 64
                  }
                ]
              },
              {
                "type": "pitchBend",
                "events": [
                  {
                    "position": 70560000,
                    "value": 10000
                  }
                ]
              },
              {
                "type": "aftertouch",
                "events": [
                  {
                    "position": 0,
                    "value": 30
                  }
                ]
              }
            ]
          }
        ]
      }
    ]
  }
}
)";

    TemporaryDirectory directory;
    const auto file = directory.file("song.dawproject");
    REQUIRE(file.replaceWithText(versionFive, false, false, "\n"));
    const auto loaded = loadProject(file);
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    CHECK(loaded.fileFormatVersion == 5);

    // Saved again, it is the version 6 golden text without the plugin.
    auto project = *loaded.project;
    REQUIRE(saveProject(project, file).wasOk());
    const auto reloaded = loadProject(file);
    REQUIRE(reloaded.succeeded());
    CHECK(reloaded.fileFormatVersion == daw::model::currentFormatVersion);

    Project expected = makeSampleProject(directory.file("audio/drums.wav"));
    auto keys = expected.getTrack(1);
    keys.getEffects().remove(0); // the plugin, and its lane with it
    CHECK(daw::model::toJson(project, directory.file("")) ==
          daw::model::toJson(expected, directory.file("")));
}

TEST_CASE("Plugin effects load back exactly; damaged plugin fields make the file damaged",
          "[model][file]")
{
    Project project;
    auto track = project.addTrack("Synth", daw::model::TrackKind::midi);
    auto instrument = track.setInstrument(daw::model::pluginEffectType, {{"1", 0.5}});
    const daw::model::PluginReference serum{"VST3", 42, "Serum 2", "Xfer Records", "2.0.10",
                                            "Instrument|Synth", "C:\\Plugins\\Serum2.vst3", true};
    instrument.setPlugin(serum);
    juce::MemoryBlock state;
    for (int i = 0; i < 4096; ++i)
        state.append(&i, 1); // every byte value, many times over
    instrument.setExtraState(state);

    const auto loaded = daw::model::fromJson(daw::model::toJson(project, juce::File()), juce::File());
    CAPTURE(loaded.error);
    REQUIRE(loaded.succeeded());
    const auto read = loaded.project->getTrack(0).getInstrument();
    REQUIRE(read.has_value());
    CHECK(read->getType() == daw::model::pluginEffectType);
    CHECK(read->getPlugin() == serum);
    CHECK(read->getExtraState() == state);
    CHECK(read->getParameter("1") == 0.5);

    const auto errorForEffect = [](const juce::String& effect) {
        return errorFor(R"({"format": "daw-project", "formatVersion": 6, "project": {"tracks": [{"effects": [)" +
                        effect + "]}]}}")
            .toStdString();
    };
    CHECK_THAT(errorForEffect(R"({"type": "plugin"})"), ContainsSubstring("which plugin"));
    CHECK_THAT(errorForEffect(R"({"type": "plugin", "plugin": 3})"), ContainsSubstring("not an object"));
    CHECK_THAT(errorForEffect(R"({"type": "plugin", "plugin": {"format": "VST3", "name": "X"}})"),
               ContainsSubstring("format, id or name"));
    CHECK_THAT(errorForEffect(R"({"type": "plugin", "plugin": {"format": "VST3", "uniqueId": 1, "name": "X", "version": 2}})"),
               ContainsSubstring("not text"));
    CHECK_THAT(errorForEffect(R"({"type": "plugin", "plugin": {"format": "VST3", "uniqueId": 1, "name": "X", "instrument": "yes"}})"),
               ContainsSubstring("instrument"));
    CHECK(errorForEffect(R"({"type": "plugin", "plugin": {"format": "LV2", "uniqueId": 1, "name": "X"}})").empty());
}

TEST_CASE("Projects have the current extension or the one from before the rename", "[model]")
{
    using daw::model::isProjectFile;
    using daw::model::withProjectFileExtension;

    CHECK(isProjectFile(juce::File("/tmp/song.micin")));
    CHECK(isProjectFile(juce::File("/tmp/song.dawproject")));
    CHECK(isProjectFile(juce::File("/tmp/SONG.MICIN")));
    CHECK_FALSE(isProjectFile(juce::File("/tmp/song.wav")));
    CHECK_FALSE(isProjectFile(juce::File("/tmp/micin")));

    CHECK(withProjectFileExtension(juce::File("/tmp/song")) == juce::File("/tmp/song.micin"));
    CHECK(withProjectFileExtension(juce::File("/tmp/song.json")) == juce::File("/tmp/song.micin"));
    CHECK(withProjectFileExtension(juce::File("/tmp/song.dawproject")) == juce::File("/tmp/song.dawproject"));
    CHECK(withProjectFileExtension(juce::File("/tmp/song.micin")) == juce::File("/tmp/song.micin"));
    CHECK(juce::String(daw::model::projectFilePatterns).contains("*.dawproject"));
}

TEST_CASE("A clip's takes are saved; choosing one moves the offset and keeps trims and splits", "[model][file]")
{
    daw::model::Project project;
    auto track = project.addTrack("Loop", nullptr);
    auto clip = track.addClip(juce::File("/tmp/take.wav"), {1000, 200, 500});
    CHECK_FALSE(clip.getTakes());
    clip.setTakes({{100, 600, 1100}, 0});

    // Trimmed by 100 at its start, then split: each half follows its own take.
    const auto second = track.splitClip(0, 1300);
    REQUIRE(second);
    auto right = *second;
    REQUIRE(right.getTakes());
    CHECK(right.selectTake(2));
    CHECK(right.getOffset() == 500 + 1000);
    CHECK(clip.getOffset() == 200);
    CHECK_FALSE(right.selectTake(2));
    CHECK_FALSE(right.selectTake(3));

    // Extended left past where the first take begins in the file, then back to it: the
    // clip starts later, so that the take stays in time.
    auto extended = track.addClip(juce::File("/tmp/take.wav"), {1000, 450, 500});
    extended.setTakes({{100, 600}, 1});
    REQUIRE(extended.selectTake(0));
    CHECK(extended.getBounds() == daw::model::ClipBounds{1050, 0, 450});
    track.removeClip(track.getNumClips() - 1);

    const auto json = daw::model::toJson(project, juce::File("/tmp"));
    const auto loaded = daw::model::fromJson(json, juce::File("/tmp"));
    REQUIRE(loaded.project.has_value());
    CHECK(loaded.project->getTrack(0).getClip(1).getTakes() == right.getTakes());
    CHECK(daw::model::toJson(*loaded.project, juce::File("/tmp")) == json);

    const auto errorForClip = [](const juce::String& fields) {
        return errorFor(R"({"format": "daw-project", "formatVersion": 8, "project": {"tracks": [{"clips": [{"audioFile": "a.wav", )"
                        + fields + "}]}]}}")
            .toStdString();
    };
    CHECK_THAT(errorForClip(R"("takes": [1])"), ContainsSubstring("takes"));
    CHECK_THAT(errorForClip(R"("takes": [1, -2])"), ContainsSubstring("takes"));
    CHECK_THAT(errorForClip(R"("takes": [1, 2], "take": 2)"), ContainsSubstring("takes"));
    CHECK(errorForClip(R"("takes": [1, 2], "take": 1)").empty());
}

TEST_CASE("A version 7 project opens unchanged as version 8", "[model][file]")
{
    const auto loaded = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 7, "project": {"tracks": [{"clips": [{"audioFile": "a.wav", "offset": 5}]}]}})",
        juce::File("/tmp"));
    REQUIRE(loaded.project.has_value());
    CHECK(loaded.fileFormatVersion == 7);
    CHECK_FALSE(loaded.project->getTrack(0).getClip(0).getTakes());
    CHECK(loaded.project->getTrack(0).getClip(0).getOffset() == 5);
}

TEST_CASE("Groups, outputs and sidechains are saved, checked on load and cleared with their targets",
          "[model][file][groups]")
{
    daw::model::Project project;
    project.addTrack("Kick", nullptr);
    project.addTrack("Bass", nullptr);
    auto kick = project.getTrack(0);
    auto bass = project.getTrack(1);
    const auto aux = project.addBus("Reverb").getId();
    auto group = project.addGroup("Drums");
    CHECK(group.isGroup());
    CHECK_FALSE(project.getBus(0).isGroup());
    kick.setOutput(group.getId());
    auto compressor = bass.getEffects().add("compressor", 0, {});
    compressor.setSidechain(kick.getId());

    // Audibility: a soloed group is its tracks; a muted one silences them.
    group.setSoloed(true);
    CHECK(project.isTrackAudible(0));
    CHECK_FALSE(project.isTrackAudible(1));
    group.setMuted(true);
    CHECK_FALSE(project.isTrackAudible(0));
    group.setMuted(false);

    const auto json = daw::model::toJson(project, juce::File("/tmp"));
    const auto loaded = daw::model::fromJson(json, juce::File("/tmp"));
    REQUIRE(loaded.project.has_value());
    CHECK(loaded.project->getTrack(0).getOutput() == group.getId());
    CHECK(loaded.project->getBus(1).isGroup());
    CHECK(loaded.project->getBus(1).isSoloed());
    CHECK(loaded.project->getTrack(1).getEffects().getEffect(0).getSidechain() == kick.getId());
    CHECK(daw::model::toJson(*loaded.project, juce::File("/tmp")) == json);

    // Removing the key track clears the sidechain; removing the group, the output.
    project.removeTrack(0);
    CHECK(project.getTrack(0).getEffects().getEffect(0).getSidechain() == 0);
    project.getTrack(0).setOutput(group.getId());
    project.removeBus(1);
    CHECK(project.getTrack(0).getOutput() == 0);
    juce::ignoreUnused(aux);

    // What points at nothing, or at the wrong kind, is left out on load.
    const auto odd = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 9, "project": {"buses": [{"id": 7, "name": "Aux"}],
            "tracks": [{"output": 7, "sends": [], "effects": [{"type": "compressor", "sidechain": 99}]}]}})",
        juce::File("/tmp"));
    REQUIRE(odd.project.has_value());
    CHECK(odd.project->getTrack(0).getOutput() == 0);
    CHECK(odd.project->getTrack(0).getEffects().getEffect(0).getSidechain() == 0);
}

TEST_CASE("A clip's stretch is saved when it is not 1; version 9 projects have none",
          "[model][file]")
{
    const auto old = daw::model::fromJson(
        R"({"format": "daw-project", "formatVersion": 9, "project": {"tracks": [{"clips": [{"audioFile": "a.wav"}]}]}})",
        juce::File("/tmp"));
    REQUIRE(old.project.has_value());
    auto clip = old.project->getTrack(0).getClip(0);
    CHECK(clip.getStretch() == 1.0);
    CHECK_FALSE(daw::model::toJson(*old.project, juce::File("/tmp")).contains("stretch"));

    clip.setStretch(1.25);
    const auto json = daw::model::toJson(*old.project, juce::File("/tmp"));
    const auto loaded = daw::model::fromJson(json, juce::File("/tmp"));
    REQUIRE(loaded.project.has_value());
    CHECK(loaded.project->getTrack(0).getClip(0).getStretch() == 1.25);
    CHECK(daw::model::toJson(*loaded.project, juce::File("/tmp")) == json);

    // Out of range is brought within it.
    const auto far = daw::model::fromJson(json.replace("1.25", "9"), juce::File("/tmp"));
    REQUIRE(far.project.has_value());
    CHECK(far.project->getTrack(0).getClip(0).getStretch() == daw::model::Clip::maximumStretch);
}
