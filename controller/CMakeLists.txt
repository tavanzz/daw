# Controller: maps the project (model) onto the engine. Loading, arrangement
# building, editing commands with undo, timeline view math and export, shared by
# every user interface. Never depends on any UI module (see CLAUDE.md, Architecture).

# The factory presets, made by tools/make_factory_content.py: installed into the user's
# presets folder, since projects must not refer to files inside the app.
juce_add_binary_data(daw_factory_content
    HEADER_NAME FactoryContent.h
    NAMESPACE daw::controller::factory
    SOURCES
        "factory/drums--Factory kit.micpreset"
        "factory/drums--pad1 Kick.wav"
        "factory/drums--pad10 Mid tom.wav"
        "factory/drums--pad11 Open hat.wav"
        "factory/drums--pad12 High mid tom.wav"
        "factory/drums--pad13 High tom.wav"
        "factory/drums--pad14 Crash.wav"
        "factory/drums--pad15 Top tom.wav"
        "factory/drums--pad16 Ride.wav"
        "factory/drums--pad2 Rim.wav"
        "factory/drums--pad3 Snare.wav"
        "factory/drums--pad4 Clap.wav"
        "factory/drums--pad5 Tight snare.wav"
        "factory/drums--pad6 Floor tom.wav"
        "factory/drums--pad7 Closed hat.wav"
        "factory/drums--pad8 Low tom.wav"
        "factory/drums--pad9 Pedal hat.wav"
        "factory/synth--Deep bass.micpreset"
        "factory/synth--Lead.micpreset"
        "factory/synth--Pluck.micpreset"
        "factory/synth--Warm pad.micpreset")

add_library(daw_controller STATIC
    src/ArrangementBuilder.cpp
    src/AutomationEditing.cpp
    src/ClipEditing.cpp
    src/CoopSession.cpp
    src/EffectInstances.cpp
    src/ExportJob.cpp
    src/FadeOutKeeper.cpp
    src/LatencyMeasurement.cpp
    src/MidiControl.cpp
    src/MidiFiles.cpp
    src/MidiTakes.cpp
    src/NoteEditing.cpp
    src/NotePreview.cpp
    src/PianoRollViewport.cpp
    src/Presets.cpp
    src/SampleLibrary.cpp
    src/PluginBrowser.cpp
    src/PluginCatalogue.cpp
    src/PluginInstances.cpp
    src/PluginLibrary.cpp
    src/PluginLoads.cpp
    src/PluginScanner.cpp
    src/ProjectSafety.cpp
    src/RecordingController.cpp
    src/RecordingJournal.cpp
    src/TakeLayout.cpp
    src/SampleCache.cpp
    src/StretchCache.cpp
    src/Session.cpp
    src/SharedTransport.cpp
    src/TempoBeatGrid.cpp
    src/TimelineViewport.cpp)
add_library(daw::controller ALIAS daw_controller)

target_include_directories(daw_controller PUBLIC include PRIVATE src)
target_compile_features(daw_controller PUBLIC cxx_std_20)
target_link_libraries(daw_controller PUBLIC daw::engine daw::model daw::coop daw::net daw::juce
                      PRIVATE daw_factory_content)
daw_enable_warnings(daw_controller)
