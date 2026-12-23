# Controller: maps the project (model) onto the engine. Loading, arrangement
# building, editing commands with undo, timeline view math and export, shared by
# every user interface. Never depends on any UI module (see CLAUDE.md, Architecture).

add_library(daw_controller STATIC
    src/ArrangementBuilder.cpp
    src/AutomationEditing.cpp
    src/ClipEditing.cpp
    src/CoopSession.cpp
    src/EffectInstances.cpp
    src/ExportJob.cpp
    src/FadeOutKeeper.cpp
    src/LatencyMeasurement.cpp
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
    src/SampleCache.cpp
    src/Session.cpp
    src/SharedTransport.cpp
    src/TempoBeatGrid.cpp
    src/TimelineViewport.cpp)
add_library(daw::controller ALIAS daw_controller)

target_include_directories(daw_controller PUBLIC include PRIVATE src)
target_compile_features(daw_controller PUBLIC cxx_std_20)
target_link_libraries(daw_controller PUBLIC daw::engine daw::model daw::coop daw::net daw::juce)
daw_enable_warnings(daw_controller)
