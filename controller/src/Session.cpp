#include "daw/controller/Session.h"

#include "daw/engine/dsp/FaderLaw.h"

#include "daw/controller/TakeLayout.h"

#include "daw/engine/io/AudioFileLoader.h"

#include "daw/engine/io/AudioFormats.h"
#include "daw/controller/ProjectSafety.h"

#include "daw/controller/ArrangementBuilder.h"
#include "daw/controller/AutomationEditing.h"
#include "daw/controller/MidiFiles.h"
#include "daw/controller/MidiTakes.h"
#include "daw/controller/TempoBeatGrid.h"
#include "daw/controller/TimelineViewport.h"
#include "daw/engine/io/WavRepair.h"
#include "daw/model/ProjectFile.h"

#include <algorithm>
#include <limits>
#include <set>
#include <utility>

namespace daw::controller
{

Session::Session(engine::Engine& engineToDrive, SessionOptions sessionOptions)
    : engine(engineToDrive)
    , options(sessionOptions)
    , sources(fallbackSampleRate, 2,
              engine::io::StreamingOptions{options.streaming, &engine.getRenderClock(),
                                           options.streamingMemory, true})
{
    effectInstances.setFactory(options.effects);
    if (options.plugins != nullptr && options.catalogue != nullptr)
    {
        pluginInstances = std::make_unique<PluginInstances>(*options.plugins, *options.catalogue);
        effectInstances.setPlugins(pluginInstances.get());
    }
    if (engine.getSampleRate() > 0.0)
    {
        sources.setSampleRate(engine.getSampleRate());
        instrumentSamples.setSampleRate(engine.getSampleRate());
    }

    // The read-ahead follows the engine's playhead (atomics: safe from its thread).
    sources.followPlayhead([&playing = engine, &cue = seekCue] {
        engine::io::DiskStreamer::Playhead playhead;
        playhead.cue = cue.load();
        playhead.position = playing.getPlayheadPosition();
        playhead.playing = playing.getTransportState() == engine::TransportState::playing;
        playhead.looping = playing.isLooping();
        playhead.loopStart = playing.getLoopStart();
        playhead.loopEnd = playing.getLoopEnd();
        return playhead;
    });

    sources.onSourceChanged = [this](const juce::File& file) { sourceChanged(file); };
    project.getState().addListener(this);
    effectInstances.prepare(sources.getSampleRate(), effectBlockSize);
}

Session::~Session()
{
    project.getState().removeListener(this);
    sources.onSourceChanged = nullptr;
}

void Session::update()
{
    sendPreviewOffs();
    updateWriting();

    if (collaboration != nullptr)
    {
        // Undo is the participant's own (the collaboration's): this history stays empty.
        undoManager.clearUndoHistory();
        addWaitingEdits();
        if (recording.isActive() || waitingRecording)
        {
            std::vector<model::EditScope> armed;
            for (int t = 0; t < project.getNumTracks(); ++t)
                if (project.getTrack(t).isArmed())
                    armed.push_back(model::EditScope::track(project.getTrack(t).getId()));
            collaboration->holdLocks(armed);
        }
        syncPluginStates();
    }

    if (pluginInstances != nullptr)
    {
        if (pluginInstances->update())
            arrangementOutOfDate = true;
        takePluginChanges();
        takePluginLoads();
    }

    if (const auto outcome = recording.update())
        addRecording(*outcome);

    if (auto result = latencyMeasurement.update())
        latencyResult = std::move(result);

    sources.collectFinishedLoads();
    if (stretches->takeFinished() > 0)
    {
        if (const auto problem = stretches->takeProblem(); problem.isNotEmpty())
            editProblem = problem;
        arrangementOutOfDate = true; // which also loads the new copies
        ++revision;
    }
    {
        std::unique_ptr<engine::AuditionClip> clip;
        {
            const std::lock_guard lock(auditionLoad->lock);
            clip = std::move(auditionLoad->ready);
        }
        if (clip != nullptr)
            engine.audition(std::move(clip));
    }

    if (instrumentSamples.collectFinished())
    {
        arrangementOutOfDate = true;
        ++revision;
    }

    // Also when something removed has faded out long enough to go.
    if (arrangementOutOfDate ||
        fadeOutKeeper.isDue(juce::Time::getMillisecondCounterHiRes() / 1000.0))
        rebuildArrangement();

    streamingTick();
    engine.collectGarbage();
}

void Session::streamingTick()
{
    auto& streamer = sources.getStreamer();
    if (options.streaming == engine::io::DiskStreamer::Mode::manual)
        streamer.service();

    // A new arrangement waiting for its audio goes to the engine once that is loaded,
    // once playback stops, or when it has waited long enough.
    if (pendingArrangement != nullptr)
    {
        const bool playing = engine.getTransportState() == engine::TransportState::playing;
        const auto waited = juce::Time::getMillisecondCounter() - pendingSince;
        if (!playing ||
            engine::isArrangementReady(*pendingArrangement, engine.getPlayheadPosition(),
                                       static_cast<juce::int64>(engine::Engine::readyAheadSeconds *
                                                                pendingArrangement->sampleRate)) ||
            waited >= static_cast<juce::uint32>(maximumArrangementWait * 1000.0))
            handOver(std::move(pendingArrangement));
    }
}

bool Session::waitForLoads(int timeoutMilliseconds)
{
    const bool idle = sources.waitForLoads(timeoutMilliseconds) &&
                      instrumentSamples.waitForLoads(timeoutMilliseconds);
    update();
    return idle;
}

std::uint64_t Session::takeDropouts()
{
    const auto total = sources.getStreamer().getDropouts();
    const auto newOnes = total >= dropoutsSeen ? total - dropoutsSeen : total;
    dropoutsSeen = total;
    return newOnes;
}

void Session::setSampleRate(double sampleRate)
{
    if (!(sampleRate > 0.0) || juce::exactlyEqual(sampleRate, sources.getSampleRate()))
        return;

    sources.setSampleRate(sampleRate);
    instrumentSamples.setSampleRate(sampleRate);
    effectInstances.prepare(sampleRate, effectBlockSize);
    freshEffects = true;
    fadeOutKeeper.clear();
    dropoutsSeen = 0;
    pendingArrangement.reset();
    arrangementOutOfDate = true;
}

// Project files ----------------------------------------------------------------------

void Session::newProject()
{
    leaveProject();
    replaceProject(model::Project());
    projectFile = juce::File();
}

juce::Result Session::openProject(const juce::File& file, bool withPlugins)
{
    // A backup is read as if it were in the project's own folder, and opens as a new,
    // unsaved project: Save asks where.
    const bool backup = isBackup(file);
    auto loaded = backup ? model::fromJson(file.loadFileAsString(),
                                           file.getParentDirectory().getParentDirectory())
                         : model::loadProject(file);
    if (!loaded.succeeded())
        return juce::Result::fail(backup ? "Could not open \"" + file.getFileName() + "\": " + loaded.error
                                         : loaded.error);
    if (pluginInstances != nullptr)
        pluginInstances->holdBackAll(!withPlugins);

    leaveProject();
    replaceProject(std::move(*loaded.project));
    if (backup)
    {
        projectFile = juce::File();
        unsavedChanges = true;
        return juce::Result::ok();
    }
    projectFile = file;
    offerJournalRecordings();
    return juce::Result::ok();
}

juce::Result Session::openRecovered(const juce::String& text, const juce::File& originalFile,
                                    bool withPlugins)
{
    auto loaded = model::fromJson(text, originalFile.getParentDirectory());
    if (!loaded.succeeded())
        return juce::Result::fail("Could not recover the project: " + loaded.error);
    if (pluginInstances != nullptr)
        pluginInstances->holdBackAll(!withPlugins);

    leaveProject();
    replaceProject(std::move(*loaded.project));
    projectFile = originalFile;
    unsavedChanges = true;
    if (projectFile != juce::File())
        offerJournalRecordings();
    return juce::Result::ok();
}

void Session::offerJournalRecordings()
{
    // Recordings in the journal whose files exist and that no clip uses.
    std::set<juce::String> used;
    for (int t = 0; t < project.getNumTracks(); ++t)
        for (int c = 0; c < project.getTrack(t).getNumClips(); ++c)
            used.insert(project.getTrack(t).getClip(c).getAudioFile().getFullPathName());

    for (const auto& entry : RecordingJournal::read(projectFile.getParentDirectory()))
        if (entry.file.existsAsFile() && !used.contains(entry.file.getFullPathName()))
            recoverable.push_back(entry);

    journal = recoverable;
    writeJournal();
}

void Session::leaveProject()
{
    passes.clear();
    // Leaving on purpose (the UI asked about unsaved changes first): its unsaved
    // recordings are not to be offered again.
    if (projectFile != juce::File())
        RecordingJournal::write(projectFile.getParentDirectory(), {});

    journal.clear();
    recoverable.clear();
}

void Session::writeJournal()
{
    if (projectFile != juce::File())
        RecordingJournal::write(projectFile.getParentDirectory(), journal);
}

juce::Result Session::recoverRecordings()
{
    juce::StringArray failed;
    bool started = false;

    for (const auto& entry : std::exchange(recoverable, {}))
    {
        const auto repaired = engine::io::repairWav(entry.file);
        if (repaired.result.failed() || repaired.numFrames <= 0)
        {
            failed.add(entry.file.getFileName());
            continue;
        }

        const auto fileEnd =
            entry.firstPosition + model::samplesToTicks(repaired.numFrames, repaired.sampleRate);
        const auto start = std::max({entry.keepStart, entry.firstPosition, model::Ticks{0}});
        // A looped recording runs on past the loop: its end is the file's.
        const auto end = entry.takeLength > 0 ? fileEnd : std::min(entry.keepEnd.value_or(fileEnd), fileEnd);
        if (end <= start)
            continue;

        if (!started)
            if (!startEdit("Recover Recordings", {model::EditScope::project()}))
                return juce::Result::fail(takeEditProblem());
        started = true;

        auto track = findTrack(entry.trackId);
        if (!track)
            track = project.addTrack(entry.file.getFileNameWithoutExtension(), &undoManager);

        sources.reload(entry.file);
        const auto layout = layoutTakes(start - entry.firstPosition, end - start, entry.takeLength);
        track->addClip(entry.file, {start, layout.offset, layout.length}, &undoManager)
            .setTakes(layout.takes, &undoManager);
    }

    if (failed.isEmpty())
        return juce::Result::ok();

    return juce::Result::fail("These recordings could not be recovered: " +
                              failed.joinIntoString(", ") + ".");
}

void Session::discardRecoverableRecordings()
{
    for (const auto& entry : std::exchange(recoverable, {}))
    {
        entry.file.deleteFile();
        std::erase(journal, entry);
    }

    writeJournal();
}

juce::Result Session::saveProject(const juce::File& file)
{
    const auto target = model::withProjectFileExtension(file);
    finishWriting();
    storePluginStates();

    // Saved somewhere else, the project takes its recordings along.
    if (projectFile != juce::File() &&
        target.getParentDirectory() != projectFile.getParentDirectory())
        copyRecordingsTo(target.getParentDirectory());

    if (collaboration == nullptr && !keepBackup(target))
        juce::Logger::writeToLog("Could not keep a backup of " + target.getFileName() + ".");

    const auto result = model::saveProject(project, target);

    if (result.wasOk())
    {
        // Everything recorded is in the saved file now (or was undone on purpose),
        // except a recording still in progress: it stays recoverable.
        if (projectFile != juce::File())
            RecordingJournal::write(projectFile.getParentDirectory(), {});
        const auto takes = recording.getLiveTakes();
        std::erase_if(journal, [&takes](const JournalEntry& entry) {
            return std::none_of(takes.begin(), takes.end(),
                                [&entry](const auto& take) { return take.file == entry.file; });
        });
        recoverable.clear();
        projectFile = target;
        unsavedChanges = false;
        writeJournal();
    }

    return result;
}

void Session::copyRecordingsTo(const juce::File& newProjectDirectory)
{
    const auto oldFolder = projectFile.getParentDirectory().getChildFile(recordingsFolderName);
    const auto newFolder = newProjectDirectory.getChildFile(recordingsFolderName);
    std::map<juce::String, juce::File> copies; // by original path: each file copied once

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int c = 0; c < track.getNumClips(); ++c)
        {
            auto clip = track.getClip(c);
            const auto original = clip.getAudioFile();
            if (!original.isAChildOf(oldFolder) || !original.existsAsFile())
                continue;

            auto& copy = copies[original.getFullPathName()];
            if (copy == juce::File())
            {
                auto destination = newFolder.getChildFile(original.getRelativePathFrom(oldFolder));
                if (destination.exists() && !destination.hasIdenticalContentTo(original))
                    destination = destination.getNonexistentSibling();

                if (!destination.getParentDirectory().createDirectory() ||
                    (!destination.exists() && !original.copyFileTo(destination)))
                    continue; // left where it is: saved as an absolute path
                copy = destination;
            }

            clip.setAudioFile(copy);
            sources.request(copy);
        }
    }
}

void Session::replaceProject(model::Project newProject)
{
    jassert(!recording.isActive()); // the UI stops a recording before replacing the project

    project.getState().removeListener(this);
    project = std::move(newProject);
    project.getState().addListener(this);

    undoManager.clearUndoHistory();
    inGesture = false;
    unsavedChanges = false;
    clipboard.clear(); // its files belong to the project that goes
    sources.clear();
    instrumentSamples.clear();
    meters.clear();
    effectInstances.clear();
    fadeOutKeeper.clear();
    freshEffects = true;

    engine.resetTransport();
    engine.setLooping(project.isLoopEnabled());

    requestAllSources();
    instrumentSamples.requestAll(project);
    arrangementOutOfDate = true;
    ++revision;
}

// Reading ----------------------------------------------------------------------------

const engine::io::PooledSource* Session::findSource(const juce::File& file) const
{
    return sources.find(file);
}

std::optional<model::Ticks> Session::getFileLength(const juce::File& file) const
{
    const auto* source = sources.find(file);
    if (source == nullptr || source->audio == nullptr)
        return std::nullopt;

    return model::samplesToTicks(source->audio->getLength(), sources.getSampleRate());
}

std::shared_ptr<engine::dsp::PeakLevelMeter> Session::getTrackMeter(model::ObjectId trackId)
{
    auto& meter = meters[trackId];
    if (meter == nullptr)
        meter = std::make_shared<engine::dsp::PeakLevelMeter>();
    return meter;
}

void Session::takeInputPeaks()
{
    for (int channel = 0; channel < engine::AudioInputs::maxChannels; ++channel)
        inputPeaks[static_cast<std::size_t>(channel)] = engine.takeInputPeak(channel);
}

float Session::getInputPeak(int channel) const noexcept
{
    if (channel < 0 || channel >= engine::AudioInputs::maxChannels)
        return 0.0f;

    return inputPeaks[static_cast<std::size_t>(channel)];
}

std::array<float, 2> Session::getTrackInputPeaks(model::ObjectId trackId) const
{
    const auto track = findTrack(trackId);
    if (!track || track->getInput().isNone())
        return {0.0f, 0.0f};

    const auto input = track->getInput();
    const float left = getInputPeak(input.channel);
    return {left, input.stereo ? getInputPeak(input.channel + 1) : left};
}

Snapper Session::makeSnapper(double ticksPerPixel, bool bypass) const
{
    if (bypass || !project.isSnapEnabled())
        return {};

    const auto tempoMap = project.getTempoMap();
    auto division = project.getGridDivision();
    if (division == model::GridDivision::automatic)
        division = model::Grid::automaticDivision(tempoMap, ticksPerPixel,
                                                  TimelineViewport::minimumGridSpacingPixels);

    return Snapper(model::Grid(tempoMap, division));
}

// Edits ------------------------------------------------------------------------------

void Session::beginGesture(const juce::String& name)
{
    undoManager.beginNewTransaction(name);
    inGesture = true;
    if (collaboration != nullptr)
        collaboration->beginGesture();
}

void Session::endGesture()
{
    inGesture = false;
    if (collaboration != nullptr)
        collaboration->endGesture();

    // Touch: a drag let go ends its passes.
    std::vector<Pass> done;
    for (auto it = passes.begin(); it != passes.end();)
    {
        if (it->dragged && automationWrite == AutomationWrite::touch)
        {
            done.push_back(std::move(*it));
            it = passes.erase(it);
        }
        else
        {
            it->dragged = false;
            ++it;
        }
    }
    for (const auto& pass : done)
        writePass(pass);
}

bool Session::startEdit(const juce::String& name, const std::vector<model::EditScope>& scopes)
{
    if (collaboration == nullptr)
    {
        if (!inGesture && !continuingStep)
            undoManager.beginNewTransaction(name);
        return true;
    }

    juce::String why;
    if (!collaboration->mayEdit(scopes, why))
    {
        editProblem = why;
        return false;
    }
    collaboration->beginTransaction(name, true, inGesture || continuingStep);
    return true;
}

bool Session::startSharedSetting(const juce::String& name, const model::EditScope& scope)
{
    if (collaboration == nullptr)
        return true;

    juce::String why;
    if (!collaboration->mayEdit({scope}, why))
    {
        editProblem = why;
        return false;
    }
    collaboration->beginTransaction(name, false, false);
    return true;
}

model::EditScope Session::scopeOf(const ChainOwner& owner)
{
    switch (owner.kind)
    {
    case ChainOwner::Kind::track:
        return model::EditScope::track(owner.id);
    case ChainOwner::Kind::bus:
        return model::EditScope::bus(owner.id);
    case ChainOwner::Kind::master:
        break;
    }
    return model::EditScope::master();
}

std::vector<model::EditScope> Session::scopesOfClips(const std::vector<model::ObjectId>& clipIds) const
{
    std::vector<model::EditScope> scopes;
    for (const auto clipId : clipIds)
        if (const auto location = project.findClip(clipId))
        {
            const auto scope = model::EditScope::track(project.getTrack(location->trackIndex).getId());
            if (std::find(scopes.begin(), scopes.end(), scope) == scopes.end())
                scopes.push_back(scope);
        }
    return scopes;
}

std::vector<model::EditScope> Session::scopesOfEffect(model::ObjectId effectId) const
{
    if (const auto location = findEffect(effectId))
        return {scopeOf(location->owner)};
    return {};
}

void Session::setCollaboration(Collaboration* collaborationToUse)
{
    collaboration = collaborationToUse;
    waitingImports.clear();
    waitingSamples.clear();
    waitingRecording.reset();
    pluginStatesChanged.clear();
    undoManager.clearUndoHistory();
    ++revision;
}

void Session::fileArrived(const juce::File& file)
{
    sources.reload(file);
    instrumentSamples.reload(file);
    arrangementOutOfDate = true;
    ++revision;
}

juce::File Session::copyIntoOwnFolder(const juce::File& file)
{
    const auto folder = collaboration->getOwnFilesFolder();
    if (file.isAChildOf(folder))
        return file;
    if (!folder.createDirectory())
        return {};
    const auto copy = folder.getNonexistentChildFile(file.getFileNameWithoutExtension(),
                                                     file.getFileExtension(), false);
    return file.copyFileTo(copy) ? copy : juce::File();
}

void Session::importLater(const juce::Array<juce::File>& files, model::Ticks position,
                          std::optional<model::ObjectId> ontoTrack)
{
    WaitingImport import;
    import.position = position;
    import.ontoTrack = ontoTrack;
    for (const auto& file : files)
    {
        const bool converting = engine::io::needsConversion(file);
        const auto copy = converting ? clipFileFor(file, collaboration->getOwnFilesFolder())
                                     : copyIntoOwnFolder(file);
        if (copy == juce::File())
        {
            if (!converting)
                editProblem = "\"" + file.getFileName() + "\" could not be copied into the session's folder.";
            continue;
        }
        collaboration->addOwnFile(copy);
        sources.request(copy); // its length is needed for the clip
        import.files.add(copy);
    }
    if (!import.files.isEmpty())
        waitingImports.push_back(std::move(import));
}

void Session::loadSampleLater(model::ObjectId effectId, const juce::String& key, const juce::File& file)
{
    const auto copy = copyIntoOwnFolder(file);
    if (copy == juce::File())
    {
        editProblem = "\"" + file.getFileName() + "\" could not be copied into the session's folder.";
        return;
    }
    collaboration->addOwnFile(copy);
    waitingSamples.push_back({effectId, key, copy});
}

void Session::addWaitingEdits()
{
    const juce::ScopedValueSetter<bool> ready(importingReadyFiles, true);

    for (auto import = waitingImports.begin(); import != waitingImports.end();)
    {
        bool allReady = true;
        bool failed = false;
        for (const auto& file : import->files)
        {
            const auto* source = sources.find(file);
            failed = failed || (source != nullptr && source->status == engine::io::PooledSource::Status::failed);
            allReady = allReady && collaboration->isFileReady(file) && getFileLength(file).has_value();
        }
        if (failed)
        {
            editProblem = "An imported file could not be read as audio.";
            import = waitingImports.erase(import);
            continue;
        }
        if (!allReady)
        {
            ++import;
            continue;
        }
        [[maybe_unused]] const auto clips = importAudio(import->files, import->position, import->ontoTrack);
        import = waitingImports.erase(import);
    }

    for (auto sample = waitingSamples.begin(); sample != waitingSamples.end();)
    {
        if (!collaboration->isFileReady(sample->file))
        {
            ++sample;
            continue;
        }
        setInstrumentFile(sample->effectId, sample->key, sample->file);
        sample = waitingSamples.erase(sample);
    }

    if (waitingRecording)
    {
        const bool allReady = std::all_of(waitingRecording->takes.begin(), waitingRecording->takes.end(),
                                          [this](const auto& take)
                                          { return !take.file.existsAsFile() || collaboration->isFileReady(take.file); });
        if (allReady)
        {
            const auto outcome = std::move(*waitingRecording);
            waitingRecording.reset();
            addRecording(outcome);
        }
    }
}

void Session::syncPluginStates()
{
    if (pluginInstances == nullptr)
        return;

    const auto now = juce::Time::getMillisecondCounter();
    for (auto changed = pluginStatesChanged.begin(); changed != pluginStatesChanged.end();)
    {
        const auto scopes = scopesOfEffect(changed->first);
        auto* plugin = pluginInstances->findPlugin(changed->first);
        // Only whoever holds its track sends a plugin's state; others keep the sender's.
        if (scopes.empty() || plugin == nullptr || !collaboration->holds(scopes.front()))
        {
            changed = pluginStatesChanged.erase(changed);
            continue;
        }
        collaboration->holdLocks(scopes); // the state goes before the lock may
        if (now - changed->second < 1000)
        {
            ++changed;
            continue;
        }
        if (auto effect = getEffect(changed->first))
        {
            collaboration->beginTransaction("Plugin State", false, false);
            const juce::ScopedValueSetter<bool> writing(writingFromPlugin, true);
            effect->setExtraState(plugin->getExtraState());
        }
        changed = pluginStatesChanged.erase(changed);
    }
}

model::ObjectId Session::addTrack(const juce::String& name)
{
    if (!startEdit("Add Track", {model::EditScope::project()}))
        return 0;
    const auto trackName =
        name.isNotEmpty() ? name : "Track " + juce::String(project.getNumTracks() + 1);
    return project.addTrack(trackName, &undoManager).getId();
}

model::ObjectId Session::addMidiTrack(const juce::String& name, const juce::String& instrumentType)
{
    if (!startEdit("Add MIDI Track", {model::EditScope::project()}))
        return 0;
    const auto trackName =
        name.isNotEmpty() ? name : "MIDI " + juce::String(project.getNumTracks() + 1);
    auto track = project.addTrack(trackName, model::TrackKind::midi, &undoManager);
    if (isInstrumentType(instrumentType))
        track.setInstrument(instrumentType, {}, &undoManager);
    return track.getId();
}

void Session::setTrackMidiInput(model::ObjectId trackId, const model::MidiInput& input)
{
    if (auto track = findTrack(trackId); track && track->isMidi() && track->getMidiInput() != input)
    {
        if (!startEdit("MIDI Input", {})) // personal: each participant's own
            return;
        track->setMidiInput(input, &undoManager);
    }
}

void Session::setTrackMidiChannel(model::ObjectId trackId, int channel)
{
    if (auto track = findTrack(trackId); track && track->isMidi() && track->getMidiChannel() != channel)
    {
        if (!startEdit("MIDI Channel", {model::EditScope::track(trackId)}))
            return;
        track->setMidiChannel(channel, &undoManager);
    }
}

bool Session::isInstrumentType(const juce::String& type) const
{
    if (type.isEmpty())
        return false;
    const auto probe = EffectInstances::makeInstance(type, sources.getSampleRate(), effectBlockSize,
                                                     false, effectInstances.getFactory());
    return probe != nullptr && probe->getDescription().isInstrument;
}

model::ObjectId Session::setInstrument(model::ObjectId trackId, const juce::String& type)
{
    auto track = findTrack(trackId);
    if (!track || !track->isMidi() || !isInstrumentType(type))
        return 0;

    const auto probe = EffectInstances::makeInstance(type, sources.getSampleRate(), effectBlockSize,
                                                     false, effectInstances.getFactory());
    const auto old = track->getInstrument();
    const auto oldInstance = old ? effectInstances.find(old->getId()) : nullptr;
    if (refusesLatencyChange(std::max(probe->getLatency(),
                                      oldInstance != nullptr ? oldInstance->getLatency() : 0)))
        return 0;

    if (!startEdit("Instrument: " + probe->getDescription().name, {model::EditScope::track(trackId)}))
        return 0;
    if (old)
        keepPluginState(*old);
    return track->setInstrument(type, {}, &undoManager).getId();
}

void Session::removeInstrument(model::ObjectId trackId)
{
    if (auto track = findTrack(trackId); track && track->getInstrument())
    {
        const auto instance = effectInstances.find(track->getInstrument()->getId());
        if (refusesLatencyChange(instance != nullptr ? instance->getLatency() : 0))
            return;
        if (!startEdit("Remove Instrument", {model::EditScope::track(trackId)}))
            return;
        keepPluginState(*track->getInstrument());
        track->removeInstrument(&undoManager);
    }
}

void Session::removeTrack(model::ObjectId trackId)
{
    if (const int index = project.indexOfTrack(trackId); index >= 0)
    {
        std::vector<model::EditScope> scopes{model::EditScope::project(),
                                             model::EditScope::track(trackId)};
        // Effects it keys lose their key: their owners are edited too.
        const auto keyed = [trackId](const model::EffectList& effects) {
            for (int e = 0; e < effects.getNumEffects(); ++e)
                if (effects.getEffect(e).getSidechain() == trackId)
                    return true;
            return false;
        };
        for (int t = 0; t < project.getNumTracks(); ++t)
            if (t != index && keyed(project.getTrack(t).getEffects()))
                scopes.push_back(model::EditScope::track(project.getTrack(t).getId()));
        for (int b = 0; b < project.getNumBuses(); ++b)
            if (keyed(project.getBus(b).getEffects()))
                scopes.push_back(model::EditScope::bus(project.getBus(b).getId()));
        if (keyed(project.getMasterEffects()))
            scopes.push_back(model::EditScope::master());
        if (!startEdit("Delete Track", scopes))
            return;
        const auto track = project.getTrack(index);
        keepPluginStates(track.getEffects());
        if (const auto instrument = track.getInstrument())
            keepPluginState(*instrument);
        project.removeTrack(index, &undoManager);
    }
}

void Session::renameTrack(model::ObjectId trackId, const juce::String& name)
{
    if (auto track = findTrack(trackId))
    {
        if (!startEdit("Rename Track", {model::EditScope::track(trackId)}))
            return;
        track->setName(name, &undoManager);
    }
}

void Session::setTrackVolume(model::ObjectId trackId, double gain)
{
    if (auto track = findTrack(trackId))
    {
        if (writeControl(ChainOwner::track(trackId), model::AutomationTarget::volume(),
                         engine::dsp::faderPosition(gain), inGesture))
            return;
        if (!startEdit("Volume", {model::EditScope::track(trackId)}))
            return;
        track->setVolume(gain, &undoManager);
    }
}

void Session::setTrackPan(model::ObjectId trackId, double pan)
{
    if (auto track = findTrack(trackId))
    {
        if (writeControl(ChainOwner::track(trackId), model::AutomationTarget::pan(), (pan + 1.0) / 2.0, inGesture))
            return;
        if (!startEdit("Pan", {model::EditScope::track(trackId)}))
            return;
        track->setPan(pan, &undoManager);
    }
}

void Session::setTrackMuted(model::ObjectId trackId, bool muted)
{
    if (auto track = findTrack(trackId))
    {
        if (!startEdit(muted ? "Mute" : "Unmute", {model::EditScope::track(trackId)}))
            return;
        track->setMuted(muted, &undoManager);
    }
}

void Session::setTrackSoloed(model::ObjectId trackId, bool soloed)
{
    if (auto track = findTrack(trackId))
    {
        if (!startEdit(soloed ? "Solo" : "Unsolo", {})) // personal
            return;
        track->setSoloed(soloed, &undoManager);
    }
}

void Session::setTrackInput(model::ObjectId trackId, model::TrackInput input)
{
    if (auto track = findTrack(trackId); track && track->getInput() != input.normalised())
    {
        if (!startEdit("Track Input", {})) // personal
            return;
        track->setInput(input, &undoManager);
    }
}

void Session::setTrackMonitoring(model::ObjectId trackId, model::MonitoringMode mode)
{
    if (auto track = findTrack(trackId); track && track->getMonitoring() != mode)
    {
        if (!startEdit("Input Monitoring", {})) // personal
            return;
        track->setMonitoring(mode, &undoManager);
    }
}

void Session::setMasterVolume(double gain)
{
    if (writeControl(ChainOwner::master(), model::AutomationTarget::volume(),
                     engine::dsp::faderPosition(gain), inGesture))
        return;
    if (!startEdit("Master Volume", {model::EditScope::master()}))
        return;
    project.setMasterVolume(gain, &undoManager);
}

bool Session::needsProjectFolder(const juce::Array<juce::File>& files) const
{
    return collaboration == nullptr && projectFile == juce::File()
           && std::any_of(files.begin(), files.end(),
                          [](const juce::File& file) { return engine::io::needsConversion(file); });
}

juce::File Session::clipFileFor(const juce::File& file, const juce::File& folder)
{
    if (!engine::io::needsConversion(file))
        return file;
    const auto target =
        folder.getNonexistentChildFile(file.getFileNameWithoutExtension(), ".wav", false);
    if (const auto result = engine::io::convertToWav(file, target); result.failed())
    {
        editProblem = result.getErrorMessage();
        return {};
    }
    return target;
}

std::vector<model::ObjectId> Session::importAudio(const juce::Array<juce::File>& files,
                                                  model::Ticks position,
                                                  std::optional<model::ObjectId> ontoTrack)
{
    std::vector<model::ObjectId> clipIds;

    // Converted before the edit starts, so a failure leaves nothing behind.
    juce::Array<juce::File> clipFiles;
    if (collaboration != nullptr && !importingReadyFiles)
        clipFiles = files; // importLater() converts into the copy's folder
    else
    {
        if (needsProjectFolder(files))
        {
            editProblem = "Save the project first: an MP3 is converted into its folder.";
            return clipIds;
        }
        const auto folder = projectFile.getParentDirectory().getChildFile(recordingsFolderName);
        for (const auto& file : files)
            if (const auto clipFile = clipFileFor(file, folder); clipFile != juce::File())
                clipFiles.add(clipFile);
    }
    if (clipFiles.isEmpty())
        return clipIds;

    const bool onExistingTrack = clipFiles.size() == 1 && ontoTrack &&
                                 project.indexOfTrack(*ontoTrack) >= 0 &&
                                 !project.getTrack(project.indexOfTrack(*ontoTrack)).isMidi();
    if (collaboration != nullptr && !importingReadyFiles)
    {
        // The clipFiles go into this participant's folder of the copy first, and in once hashed.
        importLater(clipFiles, position, onExistingTrack ? ontoTrack : std::nullopt);
        return clipIds;
    }
    if (!startEdit(clipFiles.size() == 1 ? "Import Audio File" : "Import Audio Files",
                   {onExistingTrack ? model::EditScope::track(*ontoTrack) : model::EditScope::project()}))
        return clipIds;

    for (const auto& file : clipFiles)
    {
        sources.request(file);

        auto track = onExistingTrack
                         ? project.getTrack(project.indexOfTrack(*ontoTrack))
                         : project.addTrack(file.getFileNameWithoutExtension(), &undoManager);

        model::ClipBounds bounds{std::max(model::Ticks{0}, position), 0, getFileLength(file)};
        clipIds.push_back(track.addClip(file, bounds, &undoManager).getId());
    }

    return clipIds;
}

Session::MidiImport Session::importMidi(const juce::File& file, model::Ticks position)
{
    MidiImport import;
    MidiFileContent content;
    import.result = readMidiFile(file, project.getTempoMap(), content);
    if (import.result.failed())
        return import;
    if (content.parts.empty())
    {
        import.result = juce::Result::fail("\"" + file.getFileName() + "\" has no notes.");
        return import;
    }

    if (!startEdit("Import MIDI File", {model::EditScope::project()}))
    {
        import.result = juce::Result::fail(takeEditProblem());
        return import;
    }

    // An empty project takes the file's tempo and metre; the positions follow them.
    if (project.getNumTracks() == 0 && (content.hasTempo || content.hasTimeSignature))
    {
        if (content.hasTempo)
            project.setTempo(content.tempo, &undoManager);
        if (content.hasTimeSignature)
            project.setTimeSignature(content.timeSignature, &undoManager);
        [[maybe_unused]] const auto again = readMidiFile(file, project.getTempoMap(), content);
    }

    const auto tempoMap = project.getTempoMap();
    position = std::max(model::Ticks{0}, position);
    for (auto& part : content.parts)
    {
        auto track = project.addTrack(part.name, model::TrackKind::midi, &undoManager);
        track.setMidiChannel(part.channel, &undoManager);
        const juce::String instrument = part.channel == 10 ? "drums" : defaultInstrument;
        if (isInstrumentType(instrument))
            track.setInstrument(instrument, {}, &undoManager);

        // To the bar line after its end.
        const auto end = position + std::max(model::Ticks{1}, part.end);
        const auto barEnd = tempoMap.barStart(tempoMap.barAt(end - 1) + 1);
        track.addMidiClip(part.name, {position, 0, barEnd - position}, std::move(part.notes),
                          std::move(part.controllers), &undoManager);
        import.trackIds.push_back(track.getId());
    }
    import.leftOut = content.leftOut;
    return import;
}

juce::Result Session::exportMidi(const juce::File& file, int type) const
{
    const auto bytes = writeMidiFile(project, type);
    if (!file.replaceWithData(bytes.getData(), bytes.getSize()))
        return juce::Result::fail("\"" + file.getFileName() + "\" could not be written.");
    return juce::Result::ok();
}

void Session::moveClip(model::ObjectId clipId, model::ObjectId toTrackId, model::Ticks position)
{
    const int trackIndex = project.indexOfTrack(toTrackId);
    const auto location = project.findClip(clipId);
    if (trackIndex < 0 || !location)
        return;

    const auto track = project.getTrack(location->trackIndex);
    if (track.getKind() != project.getTrack(trackIndex).getKind())
        return; // audio clips go on audio tracks, MIDI clips on MIDI tracks

    const bool onTop = location->clipIndex == track.getNumClips() - 1;
    if (location->trackIndex == trackIndex && onTop &&
        track.getClip(location->clipIndex).getPosition() == position)
        return; // nothing would change

    if (!startEdit("Move Clip", {model::EditScope::track(track.getId()), model::EditScope::track(toTrackId)}))
        return;
    project.moveClip(clipId, trackIndex, position, &undoManager);
}

void Session::setClipBounds(model::ObjectId clipId, const model::ClipBounds& bounds)
{
    if (const auto location = project.findClip(clipId))
    {
        if (!startEdit("Trim Clip", {model::EditScope::track(project.getTrack(location->trackIndex).getId())}))
            return;
        project.getTrack(location->trackIndex)
            .getClip(location->clipIndex)
            .setBounds(bounds, &undoManager);
    }
}

void Session::deleteClips(const std::vector<model::ObjectId>& clipIds)
{
    if (collaboration != nullptr)
    {
        juce::String why;
        if (!collaboration->mayEdit(scopesOfClips(clipIds), why))
        {
            editProblem = why;
            return;
        }
    }
    bool started = false;
    for (const auto clipId : clipIds)
    {
        if (!project.findClip(clipId))
            continue;

        if (!started)
            [[maybe_unused]] const bool allowed =
                startEdit(clipIds.size() == 1 ? "Delete Clip" : "Delete Clips", scopesOfClips(clipIds));
        started = true;
        project.removeClip(clipId, &undoManager);
    }
}

void Session::setClipGain(model::ObjectId clipId, double gain)
{
    const auto location = project.findClip(clipId);
    if (!location)
        return;
    auto track = project.getTrack(location->trackIndex);
    auto clip = track.getClip(location->clipIndex);
    if (clip.isMidi() || clip.getGain() == std::clamp(gain, 0.0, model::Clip::maximumGain)
        || !startEdit("Clip Gain", {model::EditScope::track(track.getId())}))
        return;
    clip.setGain(gain, &undoManager);
}

void Session::setClipFades(model::ObjectId clipId, model::Ticks fadeIn, model::Ticks fadeOut)
{
    const auto location = project.findClip(clipId);
    if (!location)
        return;
    auto track = project.getTrack(location->trackIndex);
    auto clip = track.getClip(location->clipIndex);
    fadeIn = std::max(model::Ticks{0}, fadeIn);
    fadeOut = std::max(model::Ticks{0}, fadeOut);
    if (clip.isMidi() || (fadeIn == clip.getFadeIn() && fadeOut == clip.getFadeOut())
        || !startEdit("Clip Fades", {model::EditScope::track(track.getId())}))
        return;
    if (fadeIn != clip.getFadeIn())
        clip.setFadeIn(fadeIn, &undoManager);
    if (fadeOut != clip.getFadeOut())
        clip.setFadeOut(fadeOut, &undoManager);
}

bool Session::crossfadeClips(const std::vector<model::ObjectId>& clipIds)
{
    struct Change
    {
        model::ObjectId clipId = 0;
        model::Ticks fadeIn = 0;
        model::Ticks fadeOut = 0;
    };
    std::vector<Change> changes;
    std::vector<model::ObjectId> changed;
    const auto selected = [&clipIds](model::ObjectId id) {
        return std::find(clipIds.begin(), clipIds.end(), id) != clipIds.end();
    };

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int above = 1; above < track.getNumClips(); ++above)
        {
            const auto top = track.getClip(above);
            const auto topEnd = top.getEnd();
            if (top.isMidi() || !topEnd)
                continue;
            Change change{top.getId(), top.getFadeIn(), top.getFadeOut()};
            bool overlapping = false;
            for (int below = 0; below < above; ++below)
            {
                const auto low = track.getClip(below);
                const auto lowEnd = low.getEnd();
                if (low.isMidi() || !lowEnd || (!selected(top.getId()) && !selected(low.getId())))
                    continue;
                // Only clips that overlap in part: one inside the other keeps its fades.
                const auto topStart = top.getPosition();
                const auto lowStart = low.getPosition();
                if (lowStart < topStart && topStart < *lowEnd && *lowEnd < *topEnd)
                {
                    change.fadeIn = *lowEnd - topStart;
                    overlapping = true;
                }
                if (topStart < lowStart && lowStart < *topEnd && *topEnd < *lowEnd)
                {
                    change.fadeOut = *topEnd - lowStart;
                    overlapping = true;
                }
            }
            if (overlapping)
            {
                changes.push_back(change);
                changed.push_back(change.clipId);
            }
        }
    }

    if (changes.empty() || !startEdit("Crossfade", scopesOfClips(changed)))
        return false;
    for (const auto& change : changes)
    {
        const auto location = project.findClip(change.clipId);
        auto clip = project.getTrack(location->trackIndex).getClip(location->clipIndex);
        const auto length = clip.getLength().value_or(0);
        const auto fadeIn = std::min(change.fadeIn, length);
        clip.setFadeIn(fadeIn, &undoManager);
        clip.setFadeOut(std::min(change.fadeOut, length - fadeIn), &undoManager);
    }
    return true;
}

std::vector<model::ObjectId> Session::splitClips(const std::vector<model::ObjectId>& clipIds,
                                                 model::Ticks position)
{
    std::vector<model::ObjectId> rest;
    std::vector<model::ObjectId> inside;
    for (const auto clipId : clipIds)
        if (const auto location = project.findClip(clipId))
        {
            const auto clip = project.getTrack(location->trackIndex).getClip(location->clipIndex);
            const auto end = clip.getEnd();
            if (end && position > clip.getPosition() && position < *end)
                inside.push_back(clipId);
        }
    if (inside.empty()
        || !startEdit(inside.size() == 1 ? "Split Clip" : "Split Clips", scopesOfClips(inside)))
        return rest;

    for (const auto clipId : inside)
    {
        const auto location = project.findClip(clipId);
        if (auto second = project.getTrack(location->trackIndex)
                              .splitClip(location->clipIndex, position, &undoManager))
            rest.push_back(second->getId());
    }
    return rest;
}

bool Session::setClipStretch(model::ObjectId clipId, double stretch)
{
    const auto location = project.findClip(clipId);
    if (!location || !std::isfinite(stretch))
        return false;
    auto track = project.getTrack(location->trackIndex);
    auto clip = track.getClip(location->clipIndex);
    stretch = std::clamp(stretch, model::Clip::minimumStretch, model::Clip::maximumStretch);
    const double before = clip.getStretch();
    // A clip whose length is not known yet is one still loading from an old project.
    if (clip.isMidi() || !clip.getLength() || std::abs(stretch - before) < 1e-9
        || !startEdit("Stretch Clip", {model::EditScope::track(track.getId())}))
        return false;

    const auto scaled = [factor = stretch / before](model::Ticks ticks) {
        return static_cast<model::Ticks>(std::llround(static_cast<double>(ticks) * factor));
    };
    auto bounds = clip.getBounds();
    bounds.offset = scaled(bounds.offset);
    bounds.length = scaled(*bounds.length);
    const auto fadeIn = clip.getFadeIn();
    const auto fadeOut = clip.getFadeOut();
    auto takes = clip.getTakes();

    clip.setStretch(stretch, &undoManager);
    clip.setBounds(bounds, &undoManager);
    if (fadeIn > 0)
        clip.setFadeIn(scaled(fadeIn), &undoManager);
    if (fadeOut > 0)
        clip.setFadeOut(scaled(fadeOut), &undoManager);
    if (takes)
    {
        for (auto& start : takes->starts)
            start = scaled(start);
        clip.setTakes(*takes, &undoManager);
    }
    return true;
}

std::optional<TempoFit> Session::findTempoFit(model::ObjectId clipId) const
{
    const auto location = project.findClip(clipId);
    if (!location)
        return std::nullopt;
    const auto clip = project.getTrack(location->trackIndex).getClip(location->clipIndex);
    if (clip.isMidi())
        return std::nullopt;

    // The file's own length, from its header: the pool may hold only a stretched copy.
    juce::AudioFormatManager formats;
    engine::io::registerStreamableFormats(formats);
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(clip.getAudioFile()));
    if (reader == nullptr || reader->sampleRate <= 0.0)
        return std::nullopt;

    const auto tempoMap = project.getTempoMap();
    const auto signature = tempoMap.getTimeSignature();
    return fitToTempo(static_cast<double>(reader->lengthInSamples) / reader->sampleRate,
                      tempoMap.getTempo(), 4.0 * signature.numerator / signature.denominator);
}

bool Session::fitClipToTempo(model::ObjectId clipId)
{
    const auto fit = findTempoFit(clipId);
    return fit && setClipStretch(clipId, fit->stretch);
}

std::optional<model::Ticks> Session::getClipFileLength(const model::Clip& clip) const
{
    return getFileLength(getPlayedFile(clip));
}

bool Session::setClipTake(model::ObjectId clipId, int take)
{
    const auto location = project.findClip(clipId);
    if (!location)
        return false;
    auto track = project.getTrack(location->trackIndex);
    auto clip = track.getClip(location->clipIndex);
    const auto takes = clip.getTakes();
    if (!takes || take < 0 || take >= static_cast<int>(takes->starts.size()) || take == takes->active)
        return false;
    if (!startEdit("Choose Take", {model::EditScope::track(track.getId())}))
        return false;
    return clip.selectTake(take, &undoManager);
}

void Session::copyClips(const std::vector<model::ObjectId>& clipIds)
{
    std::vector<CopiedClip> copied;
    auto first = std::numeric_limits<model::Ticks>::max();
    // In timeline stacking order, so overlapping clips paste as they lie.
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int c = 0; c < track.getNumClips(); ++c)
        {
            const auto clip = track.getClip(c);
            if (std::find(clipIds.begin(), clipIds.end(), clip.getId()) == clipIds.end())
                continue;
            copied.push_back({clip.getState().createCopy(), clip.getPosition(), track.getId(),
                              clip.isMidi()});
            first = std::min(first, clip.getPosition());
        }
    }
    if (copied.empty())
        return;
    for (auto& clip : copied)
        clip.offsetFromFirst -= first;
    clipboard = std::move(copied);
}

std::vector<model::ObjectId> Session::pasteClips(model::Ticks position,
                                                 std::optional<model::ObjectId> targetTrack)
{
    std::vector<model::ObjectId> pasted;
    if (clipboard.empty())
        return pasted;

    const bool oneTrack = std::all_of(clipboard.begin(), clipboard.end(), [this](const CopiedClip& c) {
        return c.trackId == clipboard.front().trackId;
    });
    const auto fits = [this](model::ObjectId trackId, bool midi) {
        const int index = project.indexOfTrack(trackId);
        return index >= 0 && project.getTrack(index).isMidi() == midi;
    };

    // Where each goes (0: a new track, one for all that came from the same track).
    std::vector<model::ObjectId> targets;
    std::vector<model::EditScope> scopes;
    for (const auto& clip : clipboard)
    {
        model::ObjectId target = 0;
        if (oneTrack && targetTrack && fits(*targetTrack, clip.midi))
            target = *targetTrack;
        else if (fits(clip.trackId, clip.midi))
            target = clip.trackId;
        targets.push_back(target);
        scopes.push_back(target != 0 ? model::EditScope::track(target) : model::EditScope::project());
    }
    if (!startEdit(clipboard.size() == 1 ? "Paste Clip" : "Paste Clips", scopes))
        return pasted;

    std::map<model::ObjectId, model::ObjectId> newTracks; // by the track they came from
    position = std::max(model::Ticks{0}, position);
    for (std::size_t i = 0; i < clipboard.size(); ++i)
    {
        const auto& copy = clipboard[i];
        auto target = targets[i];
        if (target == 0)
        {
            auto& added = newTracks[copy.trackId];
            if (added == 0)
            {
                const auto name = "Track " + juce::String(project.getNumTracks() + 1);
                auto track = project.addTrack(
                    name, copy.midi ? model::TrackKind::midi : model::TrackKind::audio, &undoManager);
                if (copy.midi)
                    track.setInstrument(defaultInstrument, {}, &undoManager);
                added = track.getId();
            }
            target = added;
        }
        auto track = project.getTrack(project.indexOfTrack(target));
        const model::Clip source{copy.state};
        pasted.push_back(
            track.addCopyOf(source, position + copy.offsetFromFirst, &undoManager).getId());
    }
    return pasted;
}

std::vector<model::ObjectId> Session::duplicateClips(const std::vector<model::ObjectId>& clipIds)
{
    std::vector<model::ObjectId> copies;
    if (collaboration != nullptr)
    {
        juce::String why;
        if (!collaboration->mayEdit(scopesOfClips(clipIds), why))
        {
            editProblem = why;
            return copies;
        }
    }
    bool started = false;
    for (const auto clipId : clipIds)
    {
        const auto location = project.findClip(clipId);
        if (!location)
            continue;
        auto track = project.getTrack(location->trackIndex);
        const auto clip = track.getClip(location->clipIndex);
        const auto end = clip.getEnd();
        if (!end)
            continue; // its length is not known yet

        if (!started)
            [[maybe_unused]] const bool allowed = startEdit(
                clipIds.size() == 1 ? "Duplicate Clip" : "Duplicate Clips", scopesOfClips(clipIds));
        started = true;
        copies.push_back(track.addCopyOf(clip, *end, &undoManager).getId());
    }
    return copies;
}

model::ObjectId Session::copyClip(model::ObjectId clipId, model::ObjectId toTrackId,
                                  model::Ticks position)
{
    const auto location = project.findClip(clipId);
    const int trackIndex = project.indexOfTrack(toTrackId);
    if (!location || trackIndex < 0)
        return 0;

    auto track = project.getTrack(trackIndex);
    const auto clip = project.getTrack(location->trackIndex).getClip(location->clipIndex);
    if (track.getKind() != project.getTrack(location->trackIndex).getKind())
        return 0;

    if (!startEdit("Copy Clip", {model::EditScope::track(toTrackId)}))
        return 0;
    return track.addCopyOf(clip, std::max(model::Ticks{0}, position), &undoManager).getId();
}

model::ObjectId Session::addMidiClip(model::ObjectId trackId, model::Ticks position,
                                     model::Ticks length)
{
    auto track = findTrack(trackId);
    if (!track || !track->isMidi())
        return 0;

    if (!startEdit("New MIDI Clip", {model::EditScope::track(trackId)}))
        return 0;
    return track
        ->addMidiClip(track->getName(),
                      {std::max(model::Ticks{0}, position), 0, std::max(model::Clip::minimumLength, length)},
                      {}, {}, &undoManager)
        .getId();
}

void Session::renameClip(model::ObjectId clipId, const juce::String& name)
{
    if (const auto location = project.findClip(clipId))
    {
        auto clip = project.getTrack(location->trackIndex).getClip(location->clipIndex);
        if (clip.isMidi() && clip.getName() != name)
        {
            if (!startEdit("Rename Clip", {model::EditScope::track(project.getTrack(location->trackIndex).getId())}))
                return;
            clip.setName(name, &undoManager);
        }
    }
}

std::optional<model::MidiClip> Session::findMidiClip(model::ObjectId clipId) const
{
    if (const auto location = project.findClip(clipId))
        if (const auto clip = project.getTrack(location->trackIndex).getClip(location->clipIndex);
            clip.isMidi())
            return model::MidiClip(clip.getState());
    return std::nullopt;
}

void Session::setNotes(model::ObjectId clipId, std::vector<model::Note> notes,
                       const juce::String& actionName)
{
    if (auto clip = findMidiClip(clipId))
    {
        model::normalise(notes);
        if (notes == clip->getNotes())
            return;
        if (!startEdit(actionName, scopesOfClips({clipId})))
            return;
        clip->setNotes(std::move(notes), &undoManager);
    }
}

std::int32_t Session::addNote(model::ObjectId clipId, model::Note note)
{
    auto clip = findMidiClip(clipId);
    if (!clip)
        return 0;

    auto notes = clip->getNotes();
    std::int32_t largest = 0;
    for (const auto& existing : notes)
        largest = std::max(largest, existing.id);
    note.id = largest + 1;
    notes.push_back(note);
    setNotes(clipId, std::move(notes), "Add Note");
    return note.id;
}

void Session::removeNotes(model::ObjectId clipId, const std::vector<std::int32_t>& noteIds)
{
    if (const auto clip = findMidiClip(clipId))
    {
        auto notes = clip->getNotes();
        notes.erase(std::remove_if(notes.begin(), notes.end(),
                                   [&noteIds](const model::Note& note) {
                                       return std::find(noteIds.begin(), noteIds.end(), note.id) !=
                                              noteIds.end();
                                   }),
                    notes.end());
        setNotes(clipId, std::move(notes), noteIds.size() == 1 ? "Delete Note" : "Delete Notes");
    }
}

void Session::setControllerEvents(model::ObjectId clipId, const model::ControllerType& type,
                                  std::vector<model::ControllerEvent> events,
                                  const juce::String& actionName)
{
    if (auto clip = findMidiClip(clipId))
    {
        for (auto& event : events)
            event.type = type;
        model::normalise(events);
        if (events == clip->getControllerEvents(type))
            return;
        if (!startEdit(actionName, scopesOfClips({clipId})))
            return;
        clip->setControllerEvents(type, std::move(events), &undoManager);
    }
}

void Session::setTempo(double quarterNotesPerMinute)
{
    if (!startEdit("Tempo", {model::EditScope::project()}))
        return;
    project.setTempo(quarterNotesPerMinute, &undoManager);
}

void Session::setTimeSignature(model::TimeSignature timeSignature)
{
    if (!startEdit("Time Signature", {model::EditScope::project()}))
        return;
    project.setTimeSignature(timeSignature, &undoManager);
}

void Session::setLoopRange(model::Ticks start, model::Ticks end)
{
    if (!startEdit("Loop Region", {model::EditScope::project()}))
        return;
    project.setLoopRange(start, end, &undoManager);
}

void Session::setLoopEnabled(bool shouldLoop)
{
    if (!startSharedSetting(shouldLoop ? "Loop On" : "Loop Off", model::EditScope::project()))
        return;
    project.setLoopEnabled(shouldLoop);
    engine.setLooping(shouldLoop);
}

void Session::setSnapEnabled(bool shouldSnap)
{
    project.setSnapEnabled(shouldSnap);
}

void Session::setGridDivision(model::GridDivision division)
{
    project.setGridDivision(division);
}

bool Session::setTrackArmed(model::ObjectId trackId, bool armed)
{
    if (auto track = findTrack(trackId))
    {
        // MIDI needs no microphone permission.
        if (armed && inputAccess == InputAccess::denied && !track->isMidi())
            return false;
        track->setArmed(armed);
        return true;
    }
    return false;
}

bool Session::needsInputs() const
{
    if (inputsRequested)
        return true;

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        if (!track.getInput().isNone() &&
            (track.isArmed() || track.getMonitoring() == model::MonitoringMode::on))
            return true;
    }
    return false;
}

void Session::setMetronomeEnabled(bool shouldClick)
{
    project.setMetronomeEnabled(shouldClick);
}

void Session::setMetronomeVolume(double gain)
{
    project.setMetronomeVolume(gain);
}

void Session::setCountInEnabled(bool shouldCountIn)
{
    project.setCountInEnabled(shouldCountIn);
}

void Session::setCountInBars(int bars)
{
    project.setCountInBars(bars);
}

void Session::setPunchEnabled(bool shouldPunch)
{
    project.setPunchEnabled(shouldPunch);
}

void Session::setRecordingBitsPerSample(int bitsPerSample)
{
    project.setRecordingBitsPerSample(bitsPerSample);
}

juce::String Session::getUndoDescription() const
{
    return collaboration != nullptr ? collaboration->getUndoName() : undoManager.getUndoDescription();
}

juce::String Session::getRedoDescription() const
{
    return collaboration != nullptr ? collaboration->getRedoName() : undoManager.getRedoDescription();
}

bool Session::undo()
{
    finishWriting();
    if (collaboration != nullptr)
        return collaboration->undo();
    inGesture = false;
    return undoManager.undo();
}

bool Session::redo()
{
    finishWriting();
    if (collaboration != nullptr)
        return collaboration->redo();
    inGesture = false;
    return undoManager.redo();
}

// Transport --------------------------------------------------------------------------

void Session::play()
{
    engine.play();
}

void Session::pause()
{
    finishWriting();
    if (recording.isActive())
        recording.stop();
    else
        engine.pause();
}

void Session::stop()
{
    finishWriting();
    if (recording.isActive())
        recording.stop();
    else
        engine.stop();
}

// Recording --------------------------------------------------------------------------

juce::Result Session::record()
{
    if (recording.isActive())
        return juce::Result::fail("A recording is already running.");
    if (latencyMeasurement.isRunning())
        return juce::Result::fail("Wait for the latency measurement to finish.");

    const double rate = engineRate();
    RecordingRequest request;
    request.sampleRate = rate;
    request.bitsPerSample = project.getRecordingBitsPerSample();
    request.latency = getRecordingLatency();
    request.midiLatency = deviceOutputLatency;

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        const auto input = track.getInput();
        if (track.isArmed() && track.isMidi())
            request.midiTracks.push_back({track.getId(), midiFilterOf(track)});
        else if (track.isArmed() && !input.isNone())
            request.tracks.push_back(
                {track.getId(), track.getName(), input.channel, input.getNumChannels()});
    }

    // In co-op the recorded tracks must be free or this participant's, and stay so.
    if (collaboration != nullptr)
    {
        std::vector<model::EditScope> scopes;
        for (const auto& target : request.tracks)
            scopes.push_back(model::EditScope::track(target.trackId));
        for (const auto& target : request.midiTracks)
            scopes.push_back(model::EditScope::track(target.trackId));
        juce::String why;
        if (!collaboration->mayEdit(scopes, why))
            return juce::Result::fail(why);
        collaboration->holdLocks(scopes);
    }

    // Audio needs the microphone and a folder for its files; MIDI neither.
    if (!request.tracks.empty() || request.midiTracks.empty())
    {
        if (inputAccess == InputAccess::denied)
            return juce::Result::fail(microphoneDeniedMessage);
        if (collaboration != nullptr)
            request.folder = collaboration->getOwnFilesFolder();
        else if (projectFile == juce::File())
            return juce::Result::fail("Save the project first: recordings go into its folder.");
        else
            request.folder = projectFile.getParentDirectory().getChildFile(recordingsFolderName);
    }

    const auto start = getPlayhead();
    request.startPosition = model::ticksToSamples(start, rate);

    if (project.isCountInEnabled())
        request.countInLength =
            request.startPosition -
            model::ticksToSamples(countInStart(project.getTempoMap(), start,
                                               project.getCountInBars()),
                                  rate);

    // With Loop on (and no punch) the recording goes round the loop, from its start,
    // each pass a take.
    if (!project.isPunchEnabled() && project.isLoopEnabled() && project.getLoopEnd() > project.getLoopStart())
    {
        request.loopStart = model::ticksToSamples(project.getLoopStart(), rate);
        request.loopEnd = model::ticksToSamples(project.getLoopEnd(), rate);
        request.startPosition = request.loopStart;
        if (project.isCountInEnabled())
            request.countInLength =
                request.startPosition -
                model::ticksToSamples(countInStart(project.getTempoMap(), project.getLoopStart(),
                                                   project.getCountInBars()),
                                      rate);
    }

    if (project.isPunchEnabled())
    {
        if (project.getLoopEnd() <= project.getLoopStart())
            return juce::Result::fail("Punch in/out records the loop region: set one first.");
        request.punchIn = model::ticksToSamples(project.getLoopStart(), rate);
        request.punchOut = model::ticksToSamples(project.getLoopEnd(), rate);
    }

    // Recording starts from a silent transport.
    if (engine.getTransportState() != engine::TransportState::stopped)
        engine.stop();

    recordingProblem.clear();
    if (const auto started = recording.start(request); started.failed())
        return started;
    if (collaboration != nullptr)
        collaboration->setRecording(true);

    // Written down before the first sample, so that a crash leaves it recoverable.
    const auto keepStart = model::samplesToTicks(
        request.punchOut > request.punchIn ? request.punchIn : request.startPosition, rate);
    for (const auto& take : recording.getLiveTakes())
    {
        JournalEntry entry{take.file, take.trackId, model::samplesToTicks(take.firstPosition, rate),
                           keepStart, std::nullopt};
        if (request.punchOut > request.punchIn)
            entry.keepEnd = model::samplesToTicks(request.punchOut, rate);
        if (request.loopEnd > request.loopStart)
            entry.takeLength = model::samplesToTicks(request.loopEnd - request.loopStart, rate);
        journal.push_back(entry);
    }
    writeJournal();
    return juce::Result::ok();
}

void Session::discardRecording()
{
    recording.discard();
}

juce::String Session::takeRecordingProblem()
{
    return std::exchange(recordingProblem, {});
}

void Session::setMidiInputDevices(juce::StringArray names, MidiDeviceLookup lookup)
{
    midiInputNames = std::move(names);
    midiDevices = std::move(lookup);
    arrangementOutOfDate = true;
    ++revision;
}

bool Session::startNotePreview(model::ObjectId trackId, int key, int velocity)
{
    const auto track = findTrack(trackId);
    return track && track->isMidi() &&
           engine.startPreview(trackId, key, engine::midi::fromSevenBit(std::clamp(velocity, 1, 127)));
}

void Session::stopNotePreview(model::ObjectId trackId, int key)
{
    if (!unsentPreviewOffs.empty() || !engine.stopPreview(trackId, key))
        unsentPreviewOffs.emplace_back(trackId, key);
}

void Session::panic()
{
    engine.panic();
}

void Session::sendPreviewOffs()
{
    std::size_t sent = 0;
    while (sent < unsentPreviewOffs.size() &&
           engine.stopPreview(unsentPreviewOffs[sent].first, unsentPreviewOffs[sent].second))
        ++sent;
    unsentPreviewOffs.erase(unsentPreviewOffs.begin(),
                            unsentPreviewOffs.begin() + static_cast<std::ptrdiff_t>(sent));
}

void Session::setDeviceLatency(int inputSamples, int outputSamples)
{
    deviceInputLatency = std::max(0, inputSamples);
    deviceOutputLatency = std::max(0, outputSamples);
}

void Session::setLatencyOffset(int samples)
{
    latencyOffset = samples;
}

juce::int64 Session::getRecordingLatency() const noexcept
{
    return std::max(juce::int64{0},
                    juce::int64{deviceInputLatency} + deviceOutputLatency + latencyOffset);
}

juce::Result Session::measureLatency(int outputChannel, int inputChannel)
{
    if (recording.isActive())
        return juce::Result::fail("Stop recording before measuring the latency.");
    if (inputAccess == InputAccess::denied)
        return juce::Result::fail(microphoneDeniedMessage);

    latencyResult.reset();
    return latencyMeasurement.start(outputChannel, inputChannel,
                                    juce::int64{deviceInputLatency} + deviceOutputLatency);
}

std::optional<LatencyMeasurement::Result> Session::takeLatencyResult()
{
    return std::exchange(latencyResult, std::nullopt);
}

void Session::addRecording(const RecordingOutcome& outcome)
{
    // Nothing to keep: stopped during the count-in or before the punch in, or the track was
    // deleted meanwhile.
    const auto keepsNothing = [this, &outcome](const auto& take)
    {
        const auto start = std::max({outcome.keepStart, take.firstPosition, juce::int64{0}});
        const auto end = std::min(outcome.keepEnd, take.firstPosition + take.length);
        return end <= start || !findTrack(take.trackId);
    };

    if (collaboration != nullptr && !importingReadyFiles)
    {
        // The takes are hashed (and sent) before the clips refer to them.
        collaboration->setRecording(false);
        if (outcome.problem.isNotEmpty())
            recordingProblem = outcome.problem;
        for (const auto& take : outcome.takes)
        {
            // A file that is about to go is never offered to the others.
            if (keepsNothing(take))
                take.file.deleteFile();
            else if (take.file.existsAsFile())
                collaboration->addOwnFile(take.file);
        }
        waitingRecording = outcome;
        return;
    }

    if (outcome.problem.isNotEmpty() && collaboration == nullptr)
        recordingProblem = outcome.problem;

    const double rate = engineRate();
    bool started = false;
    const auto passLength = model::samplesToTicks(outcome.loopLength, rate);

    for (const auto& take : outcome.takes)
    {
        const auto start = std::max({outcome.keepStart, take.firstPosition, juce::int64{0}});
        const auto end = std::min(outcome.keepEnd, take.firstPosition + take.length);
        auto track = findTrack(take.trackId);

        // The file of a take with nothing to keep goes too.
        if (keepsNothing(take))
        {
            take.file.deleteFile();
            continue;
        }

        if (!started)
            [[maybe_unused]] const bool allowed = startEdit("Record", {}); // its tracks are held
        started = true;

        const auto position = model::samplesToTicks(start, rate);
        const auto offset = model::samplesToTicks(start - take.firstPosition, rate);
        const auto length = model::samplesToTicks(end, rate) - position;
        sources.request(take.file);
        const auto layout = layoutTakes(offset, length, passLength);
        track->addClip(take.file, {position, layout.offset, layout.length}, &undoManager)
            .setTakes(layout.takes, &undoManager);

        for (auto& entry : journal)
            if (entry.file == take.file)
            {
                entry.keepStart = position;
                entry.keepEnd = position + length;
                entry.takeLength = passLength;
            }
    }

    // MIDI takes become MIDI clips over what the recording kept; the notes before
    // and after stay in them, hidden, as handles. A take with nothing in it adds none.
    for (const auto& take : outcome.midiTakes)
    {
        auto track = findTrack(take.trackId);
        const auto content = midiTakeContent(take, outcome.stopPosition, rate);
        const auto start = std::max({outcome.keepStart, take.firstPosition, juce::int64{0}});
        if (!track || !track->isMidi() || content.isEmpty() || outcome.keepEnd <= start)
            continue;

        if (!started)
            [[maybe_unused]] const bool allowed = startEdit("Record", {}); // its tracks are held
        started = true;

        const auto position = model::samplesToTicks(start, rate);
        const auto offset = position - model::samplesToTicks(take.firstPosition, rate);
        const auto length = model::samplesToTicks(outcome.keepEnd, rate) - position;
        const auto layout = layoutTakes(offset, length, passLength);
        track->addMidiClip(track->getName(), {position, layout.offset, layout.length}, content.notes,
                           content.controllers, &undoManager)
            .setTakes(layout.takes, &undoManager);
    }

    // Takes that were discarded or kept nothing are gone from the disk.
    std::erase_if(journal, [](const JournalEntry& entry) { return !entry.file.existsAsFile(); });
    writeJournal();
}

engine::midi::InputFilter Session::midiFilterOf(const model::Track& track) const
{
    engine::midi::InputFilter filter;
    const auto input = track.getMidiInput();
    filter.channel = input.channel - 1;
    if (input.device.isNotEmpty() && midiDevices)
    {
        const int device = midiDevices(input.device);
        filter.device = device >= 0 ? device : engine::midi::InputFilter::noDevice;
    }
    return filter;
}

void Session::seek(model::Ticks position)
{
    const auto target = model::ticksToSamples(std::max(model::Ticks{0}, position), engineRate());
    seekCue.store(target); // the read-ahead starts loading there at once
    engine.seek(target);
    startAgain(std::max(model::Ticks{0}, position));
}

void Session::playAt(model::Ticks position, juce::int64 streamIndex)
{
    if (recording.isActive())
        return;
    const auto target = model::ticksToSamples(std::max(model::Ticks{0}, position), engineRate());
    seekCue.store(target); // the read-ahead loads it before the start
    engine.playAt(target, streamIndex);
}

model::Ticks Session::getPlayhead() const
{
    return model::samplesToTicks(engine.getPlayheadPosition(), engineRate());
}

engine::TransportState Session::getTransportState() const
{
    return engine.getTransportState();
}

void Session::setStretchFolder(const juce::File& folder)
{
    stretches = std::make_unique<StretchCache>(folder);
    arrangementOutOfDate = true;
}

juce::File Session::getPlayedFile(const model::Clip& clip) const
{
    return stretches->get(clip.getAudioFile(), clip.getStretch());
}

// Internals --------------------------------------------------------------------------

void Session::requestAllSources()
{
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int c = 0; c < track.getNumClips(); ++c)
            if (const auto clip = track.getClip(c); !clip.isMidi())
                if (const auto file = getPlayedFile(clip); file != juce::File())
                    sources.request(file);
    }
}

void Session::sourceChanged(const juce::File& file)
{
    resolveLengths(file);
    arrangementOutOfDate = true;
    ++revision;
}

void Session::resolveLengths(const juce::File& file)
{
    // In co-op every clip comes with its length (a change here would be everyone's).
    if (collaboration != nullptr)
        return;

    const auto length = getFileLength(file);
    if (!length)
        return;

    // Filling in a length learnt from the file is not an edit by the user.
    const juce::ScopedValueSetter<bool> resolving(resolvingLengths, true);

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int c = 0; c < track.getNumClips(); ++c)
        {
            auto clip = track.getClip(c);
            if (!clip.getLength() && clip.getAudioFile() == file)
                clip.resolveLength(*length);
        }
    }
}

void Session::rebuildArrangement()
{
    arrangementOutOfDate = false;
    requestAllSources(); // cheap for what is loaded; a changed stretch plays another file

    const auto lookup = [this](const juce::File& file) {
        const auto* source = sources.find(file);
        return source != nullptr ? source->audio : nullptr;
    };
    const auto meterFor = [this](model::ObjectId trackId) { return getTrackMeter(trackId); };
    const bool fadeIn = !freshEffects;
    const auto effectsFor = [this, fadeIn](const ChainOwner& owner,
                                           const std::vector<model::Effect>& chain) {
        return effectInstances.chainFor(owner, chain, fadeIn);
    };

    const auto samplesFor = [this](const juce::File& file) {
        instrumentSamples.request(file);
        return instrumentSamples.find(file);
    };

    auto arrangement = buildArrangement(project, sources.getSampleRate(), lookup, meterFor,
                                        effectsFor, midiDevices, samplesFor,
                                        [this](const ChainOwner& owner, const model::AutomationTarget& target)
                                            -> std::optional<double> {
                                            for (const auto& pass : passes)
                                                if (pass.owner == owner && pass.target == target)
                                                    return pass.samples.back().value;
                                            return std::nullopt;
                                        },
                                        [this](const model::Clip& clip) { return getPlayedFile(clip); });
    effectInstances.forgetUnused();
    freshEffects = false;

    // What an edit removed fades out before it goes.
    fadeOutKeeper.keep(*arrangement, playingArrangement.get(),
                       juce::Time::getMillisecondCounterHiRes() / 1000.0);

    // While playing, what the new arrangement plays at the playhead (read ahead of
    // what is heard by the effects' latency) must be loaded before it takes over;
    // meanwhile the read-ahead serves both.
    const bool playing = engine.getTransportState() == engine::TransportState::playing;
    if (playing && playingArrangement != nullptr &&
        !engine::isArrangementReady(*arrangement,
                                    engine.getPlayheadPosition() + engine.getLatency(),
                                    static_cast<juce::int64>(engine::Engine::readyAheadSeconds *
                                                             arrangement->sampleRate)))
    {
        if (pendingArrangement == nullptr)
            pendingSince = juce::Time::getMillisecondCounter();
        pendingArrangement = std::move(arrangement);
        sources.getStreamer().setPlan({playingArrangement.get(), pendingArrangement.get()});
        return;
    }

    pendingArrangement.reset();
    handOver(std::move(arrangement));
}

void Session::handOver(std::unique_ptr<engine::Arrangement> arrangement)
{
    sources.getStreamer().setPlan(*arrangement);
    playingArrangement = std::make_unique<engine::Arrangement>(*arrangement);
    engine.setArrangement(std::move(arrangement));
}

double Session::engineRate() const noexcept
{
    return engine.getSampleRate() > 0.0 ? engine.getSampleRate() : sources.getSampleRate();
}

// Effects, buses and sends ---------------------------------------------------------------

model::EffectList Session::getEffects(const ChainOwner& owner) const
{
    if (owner.kind == ChainOwner::Kind::track)
        if (const auto track = findTrack(owner.id))
            return track->getEffects();
    if (owner.kind == ChainOwner::Kind::bus)
        if (const auto bus = findBus(owner.id))
            return bus->getEffects();
    return project.getMasterEffects();
}

std::optional<EffectLocation> Session::findEffect(model::ObjectId effectId) const
{
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        if (const int index = track.getEffects().indexOf(effectId); index >= 0)
            return EffectLocation{ChainOwner::track(track.getId()), index};
    }
    for (int b = 0; b < project.getNumBuses(); ++b)
    {
        const auto bus = project.getBus(b);
        if (const int index = bus.getEffects().indexOf(effectId); index >= 0)
            return EffectLocation{ChainOwner::bus(bus.getId()), index};
    }
    if (const int index = project.getMasterEffects().indexOf(effectId); index >= 0)
        return EffectLocation{ChainOwner::master(), index};
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        if (const auto instrument = track.getInstrument(); instrument && instrument->getId() == effectId)
            return EffectLocation{ChainOwner::track(track.getId()), -1};
    }
    return std::nullopt;
}

std::optional<model::Effect> Session::getEffect(model::ObjectId effectId) const
{
    if (const auto location = findEffect(effectId))
    {
        if (location->isInstrument())
            return findTrack(location->owner.id)->getInstrument();
        return getEffects(location->owner).getEffect(location->index);
    }
    return std::nullopt;
}

std::shared_ptr<engine::fx::EffectInstance> Session::getEffectInstance(model::ObjectId effectId) const
{
    return effectInstances.find(effectId);
}

juce::String Session::takeEditProblem()
{
    return std::exchange(editProblem, {});
}

bool Session::refusesLatencyChange(int latency)
{
    if (latency <= 0 || !isRecording())
        return false;
    editProblem = latencyWhileRecordingMessage;
    return true;
}

model::ObjectId Session::addEffect(const ChainOwner& owner, const juce::String& type, int index)
{
    const bool ownerExists = owner.kind == ChainOwner::Kind::master ||
                             (owner.kind == ChainOwner::Kind::track && findTrack(owner.id)) ||
                             (owner.kind == ChainOwner::Kind::bus && findBus(owner.id));
    const auto probe = EffectInstances::makeInstance(type, sources.getSampleRate(), effectBlockSize,
                                                     false, effectInstances.getFactory());
    if (!ownerExists || probe == nullptr || probe->getDescription().isInstrument ||
        refusesLatencyChange(probe->getLatency()))
        return 0;

    // Delay and reverb on a bus: the bus carries only the effect, fully wet.
    std::vector<std::pair<juce::String, double>> parameters;
    if (owner.kind == ChainOwner::Kind::bus && probe->getDescription().indexOf("mix") >= 0 &&
        (type == "delay" || type == "reverb"))
        parameters.emplace_back("mix", 100.0);

    if (!startEdit("Add " + probe->getDescription().name, {scopeOf(owner)}))
        return 0;
    return getEffects(owner).add(type, index, parameters, &undoManager).getId();
}

bool Session::removeEffect(model::ObjectId effectId)
{
    const auto location = findEffect(effectId);
    if (!location)
        return false;
    if (location->isInstrument())
    {
        removeInstrument(location->owner.id);
        return true;
    }

    const auto instance = effectInstances.find(effectId);
    if (refusesLatencyChange(instance != nullptr ? instance->getLatency() : 0))
        return false;

    if (!startEdit("Remove Effect", {scopeOf(location->owner)}))
        return false;
    auto effects = getEffects(location->owner);
    keepPluginState(effects.getEffect(location->index));
    effects.remove(location->index, &undoManager);
    return true;
}

bool Session::moveEffect(model::ObjectId effectId, int toIndex)
{
    const auto location = findEffect(effectId);
    if (!location || location->isInstrument() || location->index == toIndex)
        return false;

    const auto instance = effectInstances.find(effectId);
    if (refusesLatencyChange(instance != nullptr ? instance->getLatency() : 0))
        return false;

    if (!startEdit("Move Effect", {scopeOf(location->owner)}))
        return false;
    auto effects = getEffects(location->owner);
    effectInstances.markMoved(effectId);
    effects.move(location->index, std::clamp(toIndex, 0, effects.getNumEffects() - 1), &undoManager);
    return true;
}

void Session::setEffectBypassed(model::ObjectId effectId, bool bypassed)
{
    if (auto effect = getEffect(effectId))
    {
        if (!startEdit(bypassed ? "Bypass Effect" : "Enable Effect", scopesOfEffect(effectId)))
            return;
        effect->setBypassed(bypassed, &undoManager);
    }
}

void Session::setEffectParameter(model::ObjectId effectId, const juce::String& parameterId,
                                 double value)
{
    if (auto effect = getEffect(effectId))
    {
        const auto location = findEffect(effectId);
        const auto instance = getEffectInstance(effectId);
        if (location && instance != nullptr)
        {
            const auto& description = instance->getDescription();
            const int index = description.indexOf(parameterId);
            if (index >= 0 && description.parameters[static_cast<std::size_t>(index)].automatable)
            {
                const float normalised = description.parameters[static_cast<std::size_t>(index)]
                                             .toNormalised(static_cast<float>(value));
                if (writeControl(location->owner,
                                 model::AutomationTarget::effectParameter(effectId, parameterId), normalised,
                                 inGesture))
                {
                    // A plugin takes its values from here; built-in effects from the arrangement.
                    if (auto* plugin = findPlugin(effectId))
                        plugin->setParameter(index, normalised);
                    return;
                }
            }
        }
        if (!startEdit("Change " + parameterId, scopesOfEffect(effectId)))
            return;
        // A plugin hears of it from the model (pushToPlugin()), as it does of undo.
        effect->setParameter(parameterId, value, &undoManager);
    }
}

void Session::setInstrumentFile(model::ObjectId effectId, const juce::String& key,
                                const juce::File& file)
{
    if (auto effect = getEffect(effectId); effect && effect->getFile(key) != file)
    {
        if (collaboration != nullptr && file != juce::File() && !importingReadyFiles)
        {
            // Into this participant's folder of the copy first, and in once hashed.
            loadSampleLater(effectId, key, file);
            return;
        }
        if (!startEdit(file == juce::File() ? "Remove Sample" : "Load Sample", scopesOfEffect(effectId)))
            return;
        effect->setFile(key, file, &undoManager);
        instrumentSamples.request(file);
    }
}

void Session::audition(const juce::File& file, float gain)
{
    if (isRecording())
        return;
    int wanted = 0;
    {
        const std::lock_guard lock(auditionLoad->lock);
        wanted = ++auditionLoad->wanted;
        auditionLoad->ready.reset();
    }
    auditionWorker.removeAllJobs(false, 0); // one that waits is no longer wanted
    auditionWorker.addJob([load = auditionLoad, file, gain, wanted, rate = sources.getSampleRate()] {
        auto loaded = engine::io::loadAudioFile(file, rate, auditionSeconds);
        if (!loaded.succeeded())
            return;
        auto clip = std::make_unique<engine::AuditionClip>();
        clip->audio = std::move(loaded.audio->samples);
        clip->sampleRate = rate;
        clip->gain = gain;
        const std::lock_guard lock(load->lock);
        if (load->wanted == wanted)
            load->ready = std::move(clip);
    });
}

void Session::stopAudition()
{
    {
        const std::lock_guard lock(auditionLoad->lock);
        ++auditionLoad->wanted;
        auditionLoad->ready.reset();
    }
    engine.stopAudition();
}

std::optional<model::EffectSettings> Session::getEffectSettings(model::ObjectId effectId) const
{
    const auto effect = getEffect(effectId);
    if (!effect)
        return std::nullopt;

    model::EffectSettings settings;
    settings.type = effect->getType();
    settings.plugin = effect->getPlugin();
    if (settings.plugin)
    {
        const auto* plugin = findPlugin(effectId);
        if (plugin == nullptr)
            return std::nullopt;
        settings.state = plugin->getExtraState();
        const auto& parameters = plugin->getDescription().parameters;
        for (int i = 0; i < static_cast<int>(parameters.size()); ++i)
            if (parameters[static_cast<std::size_t>(i)].automatable)
                settings.parameters.emplace_back(parameters[static_cast<std::size_t>(i)].id,
                                                 static_cast<double>(plugin->getParameter(i)));
        return settings;
    }

    const auto probe = EffectInstances::makeInstance(settings.type, sources.getSampleRate(), effectBlockSize,
                                                     false, effectInstances.getFactory());
    if (probe == nullptr)
        return std::nullopt;
    for (const auto& parameter : probe->getDescription().parameters)
        settings.parameters.emplace_back(
            parameter.id,
            effect->getParameter(parameter.id).value_or(static_cast<double>(parameter.defaultValue)));
    settings.files = effect->getFiles();
    return settings;
}

juce::Result Session::applyPreset(model::ObjectId effectId, const model::EffectSettings& settings)
{
    auto effect = getEffect(effectId);
    if (!effect)
        return juce::Result::fail("There is nothing to load it into.");
    const auto plugin = effect->getPlugin();
    const bool same = effect->getType() == settings.type && plugin.has_value() == settings.plugin.has_value()
                      && (!plugin || (plugin->format == settings.plugin->format
                                      && plugin->uniqueId == settings.plugin->uniqueId));
    if (!same)
        return juce::Result::fail("The preset is of something else.");
    if (isRecording())
        return juce::Result::fail(latencyWhileRecordingMessage);

    const bool ownGesture = !inGesture;
    if (ownGesture)
        beginGesture("Load Preset");
    if (!startEdit("Load Preset", scopesOfEffect(effectId)))
    {
        if (ownGesture)
            endGesture();
        return juce::Result::fail(takeEditProblem());
    }

    if (plugin)
    {
        // What the plugin holds now is what undo must bring back.
        keepPluginState(*effect);
        // First the state (the listener hands it to the plugin), then the parameters: undo
        // takes them back the other way round, so that the old state has the last word.
        effect->setExtraState(settings.state, &undoManager);
        for (const auto& [id, value] : settings.parameters)
            effect->setParameter(id, value, &undoManager);
    }
    else if (const auto probe = EffectInstances::makeInstance(settings.type, sources.getSampleRate(),
                                                              effectBlockSize, false,
                                                              effectInstances.getFactory()))
    {
        // Everything the effect has: what the preset does not say goes back to its default.
        for (const auto& parameter : probe->getDescription().parameters)
        {
            auto value = static_cast<double>(parameter.defaultValue);
            for (const auto& [id, chosen] : settings.parameters)
                if (id == parameter.id)
                    value = static_cast<double>(parameter.clamp(static_cast<float>(chosen)));
            effect->setParameter(parameter.id, value, &undoManager);
        }
        for (const auto& slot : probe->getDescription().sampleSlots)
        {
            juce::File file;
            for (const auto& [key, chosen] : settings.files)
                if (key == slot)
                    file = chosen;
            setInstrumentFile(effectId, slot, file);
        }
    }

    if (ownGesture)
        endGesture();
    return juce::Result::ok();
}

void Session::reviveEffect(model::ObjectId effectId)
{
    effectInstances.revive(effectId);
    arrangementOutOfDate = true;
}

std::optional<model::Bus> Session::findBus(model::ObjectId busId) const
{
    const int index = project.indexOfBus(busId);
    return index >= 0 ? std::optional<model::Bus>(project.getBus(index)) : std::nullopt;
}

model::ObjectId Session::addBus(const juce::String& name)
{
    if (!startEdit("New Bus", {model::EditScope::project()}))
        return 0;
    const auto busName = name.isNotEmpty() ? name : "Bus " + juce::String(project.getNumBuses() + 1);
    return project.addBus(busName, &undoManager).getId();
}

model::ObjectId Session::addGroup(const juce::String& name)
{
    if (!startEdit("New Group", {model::EditScope::project()}))
        return 0;
    int groups = 0;
    for (int b = 0; b < project.getNumBuses(); ++b)
        groups += project.getBus(b).isGroup() ? 1 : 0;
    const auto groupName = name.isNotEmpty() ? name : "Group " + juce::String(groups + 1);
    return project.addGroup(groupName, &undoManager).getId();
}

void Session::setBusSoloed(model::ObjectId busId, bool soloed)
{
    if (auto bus = findBus(busId); bus && bus->isGroup())
    {
        if (!startEdit(soloed ? "Solo" : "Unsolo", {})) // personal
            return;
        bus->setSoloed(soloed, &undoManager);
    }
}

void Session::setTrackOutput(model::ObjectId trackId, model::ObjectId groupId)
{
    auto track = findTrack(trackId);
    if (!track || track->getOutput() == groupId)
        return;
    if (groupId != 0)
        if (const auto group = findBus(groupId); !group || !group->isGroup())
            return;
    if (isRecording())
    {
        editProblem = latencyWhileRecordingMessage;
        return;
    }
    if (!startEdit("Set Output", {model::EditScope::track(trackId)}))
        return;
    track->setOutput(groupId, &undoManager);
}

bool Session::takesSidechain(model::ObjectId effectId) const
{
    // A plugin says so only once loaded.
    if (const auto instance = effectInstances.find(effectId))
        return instance->getDescription().takesSidechain;
    const auto effect = getEffect(effectId);
    if (!effect)
        return false;
    const auto probe = EffectInstances::makeInstance(effect->getType(), sources.getSampleRate(),
                                                     effectBlockSize, false,
                                                     effectInstances.getFactory());
    return probe != nullptr && probe->getDescription().takesSidechain;
}

bool Session::canSidechain(model::ObjectId effectId, model::ObjectId keyTrackId) const
{
    const auto location = findEffect(effectId);
    const auto effect = getEffect(effectId);
    if (!location || !effect || project.indexOfTrack(keyTrackId) < 0)
        return false;
    if (!takesSidechain(effectId))
        return false;
    if (location->owner.kind != ChainOwner::Kind::track)
        return true; // buses and the master key nothing

    // The key must not itself depend, directly or not, on this track.
    std::vector<model::ObjectId> needed{keyTrackId};
    for (std::size_t i = 0; i < needed.size(); ++i)
    {
        if (needed[i] == location->owner.id)
            return false;
        const int index = project.indexOfTrack(needed[i]);
        if (index < 0)
            continue;
        const auto effects = project.getTrack(index).getEffects();
        for (int e = 0; e < effects.getNumEffects(); ++e)
        {
            const auto other = effects.getEffect(e);
            const auto key = other.getSidechain();
            if (other.getId() != effectId && key != 0 &&
                std::find(needed.begin(), needed.end(), key) == needed.end())
                needed.push_back(key);
        }
    }
    return true;
}

void Session::setSidechain(model::ObjectId effectId, model::ObjectId keyTrackId)
{
    auto effect = getEffect(effectId);
    if (!effect || effect->getSidechain() == keyTrackId ||
        (keyTrackId != 0 && !canSidechain(effectId, keyTrackId)))
        return;
    if (isRecording())
    {
        editProblem = latencyWhileRecordingMessage;
        return;
    }
    if (!startEdit("Sidechain", scopesOfEffect(effectId)))
        return;
    effect->setSidechain(keyTrackId, &undoManager);
}

void Session::removeBus(model::ObjectId busId)
{
    if (const int index = project.indexOfBus(busId); index >= 0)
    {
        std::vector<model::EditScope> scopes{model::EditScope::project(), model::EditScope::bus(busId)};
        for (int t = 0; t < project.getNumTracks(); ++t)
            if (project.getTrack(t).indexOfSendTo(busId) >= 0 ||
                project.getTrack(t).getOutput() == busId)
                scopes.push_back(model::EditScope::track(project.getTrack(t).getId()));
        if (!startEdit("Delete Bus", scopes))
            return;
        keepPluginStates(project.getBus(index).getEffects());
        project.removeBus(index, &undoManager);
    }
}

void Session::renameBus(model::ObjectId busId, const juce::String& name)
{
    if (auto bus = findBus(busId))
    {
        if (!startEdit("Rename Bus", {model::EditScope::bus(busId)}))
            return;
        bus->setName(name, &undoManager);
    }
}

void Session::setBusVolume(model::ObjectId busId, double gain)
{
    if (auto bus = findBus(busId))
    {
        if (writeControl(ChainOwner::bus(busId), model::AutomationTarget::volume(),
                         engine::dsp::faderPosition(gain), inGesture))
            return;
        if (!startEdit("Bus Volume", {model::EditScope::bus(busId)}))
            return;
        bus->setVolume(gain, &undoManager);
    }
}

void Session::setBusPan(model::ObjectId busId, double pan)
{
    if (auto bus = findBus(busId))
    {
        if (writeControl(ChainOwner::bus(busId), model::AutomationTarget::pan(), (pan + 1.0) / 2.0, inGesture))
            return;
        if (!startEdit("Bus Pan", {model::EditScope::bus(busId)}))
            return;
        bus->setPan(pan, &undoManager);
    }
}

void Session::setBusMuted(model::ObjectId busId, bool muted)
{
    if (auto bus = findBus(busId))
    {
        if (!startEdit(muted ? "Mute Bus" : "Unmute Bus", {model::EditScope::bus(busId)}))
            return;
        bus->setMuted(muted, &undoManager);
    }
}

std::shared_ptr<engine::dsp::PeakLevelMeter> Session::getBusMeter(model::ObjectId busId)
{
    return getTrackMeter(busId); // ids are unique across tracks and buses
}

model::ObjectId Session::addSend(model::ObjectId trackId, model::ObjectId busId)
{
    auto track = findTrack(trackId);
    const auto bus = findBus(busId);
    if (!track || !bus || bus->isGroup())
        return 0;

    if (const int existing = track->indexOfSendTo(busId); existing >= 0)
        return track->getSend(existing).getId();

    if (!startEdit("Add Send", {model::EditScope::track(trackId)}))
        return 0;
    return track->addSend(busId, &undoManager).getId();
}

void Session::removeSend(model::ObjectId trackId, model::ObjectId sendId)
{
    if (auto track = findTrack(trackId))
        if (const int index = track->indexOfSend(sendId); index >= 0)
        {
            if (!startEdit("Remove Send", {model::EditScope::track(trackId)}))
                return;
            track->removeSend(index, &undoManager);
        }
}

void Session::setSendLevel(model::ObjectId trackId, model::ObjectId sendId, double gain)
{
    if (auto track = findTrack(trackId))
        if (const int index = track->indexOfSend(sendId); index >= 0)
        {
            if (writeControl(ChainOwner::track(trackId), model::AutomationTarget::sendLevel(sendId),
                             engine::dsp::faderPosition(gain), inGesture))
                return;
            if (!startEdit("Send Level", {model::EditScope::track(trackId)}))
                return;
            track->getSend(index).setLevel(gain, &undoManager);
        }
}

void Session::setSendPreFader(model::ObjectId trackId, model::ObjectId sendId, bool preFader)
{
    if (auto track = findTrack(trackId))
        if (const int index = track->indexOfSend(sendId); index >= 0)
        {
            if (!startEdit(preFader ? "Pre-Fader Send" : "Post-Fader Send", {model::EditScope::track(trackId)}))
                return;
            track->getSend(index).setPreFader(preFader, &undoManager);
        }
}

// Automation ------------------------------------------------------------------------------

model::Automation Session::getAutomation(const ChainOwner& owner) const
{
    if (owner.kind == ChainOwner::Kind::track)
        if (const auto track = findTrack(owner.id))
            return track->getAutomation();
    if (owner.kind == ChainOwner::Kind::bus)
        if (const auto bus = findBus(owner.id))
            return bus->getAutomation();
    return project.getMasterAutomation();
}

void Session::setAutomationMode(const ChainOwner& owner, model::AutomationMode mode)
{
    if (!startSharedSetting(mode == model::AutomationMode::read ? "Automation Read" : "Automation Off",
                            scopeOf(owner)))
        return;
    getAutomation(owner).setMode(mode);
}

int Session::addAutomationPoint(const ChainOwner& owner, const model::AutomationTarget& target,
                                model::AutomationPointData point)
{
    if (!startEdit("Add Automation Point", {scopeOf(owner)}))
        return -1;
    return getAutomation(owner).getOrAddLane(target, &undoManager).addPoint(point, &undoManager);
}

int Session::setAutomationPoint(const ChainOwner& owner, const model::AutomationTarget& target,
                                int index, model::AutomationPointData point)
{
    auto automation = getAutomation(owner);
    const int lane = automation.indexOfLane(target);
    if (lane < 0)
        return -1;

    if (!startEdit("Move Automation Point", {scopeOf(owner)}))
        return index;
    return automation.getLane(lane).setPoint(index, point, &undoManager);
}

void Session::removeAutomationPoint(const ChainOwner& owner, const model::AutomationTarget& target,
                                    int index)
{
    auto automation = getAutomation(owner);
    if (const int lane = automation.indexOfLane(target); lane >= 0)
    {
        if (!startEdit("Delete Automation Point", {scopeOf(owner)}))
            return;
        automation.getLane(lane).removePoint(index, &undoManager);
    }
}

void Session::clearAutomation(const ChainOwner& owner, const model::AutomationTarget& target)
{
    auto automation = getAutomation(owner);
    if (const int lane = automation.indexOfLane(target); lane >= 0)
    {
        if (!startEdit("Clear Automation", {scopeOf(owner)}))
            return;
        automation.removeLane(lane, &undoManager);
    }
}

std::optional<double> Session::getAutomatedValue(const ChainOwner& owner,
                                                 const model::AutomationTarget& target) const
{
    for (const auto& pass : passes)
        if (pass.owner == owner && pass.target == target)
            return pass.samples.back().value;

    const auto automation = getAutomation(owner);
    const int lane = automation.indexOfLane(target);
    if (automation.getMode() != model::AutomationMode::read || lane < 0)
        return std::nullopt;
    return automationValueAt(automation.getLane(lane), getPlayhead());
}

void Session::setAutomationWrite(AutomationWrite write)
{
    if (write == automationWrite)
        return;
    finishWriting();
    automationWrite = write;
    ++revision;
}

bool Session::isWritingPossible() const
{
    return automationWrite != AutomationWrite::off
           && engine.getTransportState() == engine::TransportState::playing;
}

bool Session::isWriting(const ChainOwner& owner, const model::AutomationTarget& target) const
{
    return std::any_of(passes.begin(), passes.end(), [&](const Pass& pass) {
        return pass.owner == owner && pass.target == target;
    });
}

bool Session::canMoveControl(const ChainOwner& owner, const model::AutomationTarget& target) const
{
    return isWritingPossible() || !getAutomatedValue(owner, target).has_value();
}

bool Session::writeControl(const ChainOwner& owner, const model::AutomationTarget& target, double value,
                           bool held)
{
    if (!fromHardware)
        movedControl = MovedControl{owner, target};
    if (!isWritingPossible())
        return false;
    updateWriting();

    auto found = std::find_if(passes.begin(), passes.end(), [&](const Pass& pass) {
        return pass.owner == owner && pass.target == target;
    });
    const auto position = getPlayhead();
    value = std::clamp(value, 0.0, 1.0);
    if (found == passes.end())
    {
        juce::String why;
        if (collaboration != nullptr && !collaboration->mayEdit({scopeOf(owner)}, why))
        {
            editProblem = why;
            return true; // refused, and not an edit of the value either
        }
        passes.push_back({owner, target, {}, position, position, false});
        found = std::prev(passes.end());
    }

    if (!found->samples.empty() && found->samples.back().position >= position)
        found->samples.back().value = value;
    else
        found->samples.push_back({position, value});
    found->lastChange = position;
    found->lastSeen = position;
    found->dragged = found->dragged || held;

    arrangementOutOfDate = true;
    ++revision;
    return true;
}

void Session::releaseControl(const ChainOwner& owner, const model::AutomationTarget& target)
{
    const auto found = std::find_if(passes.begin(), passes.end(), [&](const Pass& pass) {
        return pass.owner == owner && pass.target == target;
    });
    if (found == passes.end())
        return;
    found->dragged = false;
    if (automationWrite != AutomationWrite::touch)
        return;
    const auto pass = std::move(*found);
    passes.erase(found);
    writePass(pass);
}

void Session::updateWriting()
{
    if (passes.empty())
        return;
    if (!isWritingPossible())
    {
        finishWriting();
        return;
    }

    const auto position = getPlayhead();
    for (const auto& pass : passes)
        if (position < pass.lastSeen || position - pass.lastSeen > model::ticksPerSecond)
        {
            startAgain(position); // the loop went round, or the playhead jumped
            return;
        }

    std::vector<Pass> done;
    for (auto it = passes.begin(); it != passes.end();)
    {
        it->lastSeen = position;
        // Touch: a move outside a drag is let go after half a second of song.
        if (automationWrite == AutomationWrite::touch && !it->dragged
            && position - it->lastChange >= model::ticksPerSecond / 2)
        {
            done.push_back(std::move(*it));
            it = passes.erase(it);
        }
        else
            ++it;
    }
    for (const auto& pass : done)
        writePass(pass);
}

void Session::startAgain(model::Ticks position)
{
    auto ended = std::move(passes);
    passes.clear();
    for (const auto& pass : ended)
    {
        writePass(pass);
        // What is still held goes on from the new position.
        if (automationWrite == AutomationWrite::latch || pass.dragged)
            passes.push_back({pass.owner, pass.target, {{position, pass.samples.back().value}},
                              position, position, pass.dragged});
    }
}

void Session::finishWriting()
{
    const auto ended = std::move(passes);
    passes.clear();
    for (const auto& pass : ended)
        writePass(pass);
}

std::optional<double> Session::ownValue(const ChainOwner& owner,
                                        const model::AutomationTarget& target) const
{
    const auto volumeAndPan = [&target](double volume, double pan) -> std::optional<double> {
        if (target.kind == model::AutomationTarget::Kind::volume)
            return engine::dsp::faderPosition(volume);
        return (pan + 1.0) / 2.0;
    };

    if (target.kind == model::AutomationTarget::Kind::effectParameter)
    {
        const auto effect = getEffect(target.object);
        const auto instance = getEffectInstance(target.object);
        if (!effect || instance == nullptr)
            return std::nullopt;
        const auto& description = instance->getDescription();
        const int index = description.indexOf(target.parameter);
        if (index < 0)
            return std::nullopt;
        const auto& info = description.parameters[static_cast<std::size_t>(index)];
        return info.toNormalised(static_cast<float>(
            effect->getParameter(target.parameter).value_or(static_cast<double>(info.defaultValue))));
    }

    if (owner.kind == ChainOwner::Kind::master)
        return volumeAndPan(project.getMasterVolume(), 0.0);
    if (owner.kind == ChainOwner::Kind::bus)
    {
        const int bus = project.indexOfBus(owner.id);
        if (bus < 0)
            return std::nullopt;
        return volumeAndPan(project.getBus(bus).getVolume(), project.getBus(bus).getPan());
    }

    const auto track = findTrack(owner.id);
    if (!track)
        return std::nullopt;
    if (target.kind == model::AutomationTarget::Kind::sendLevel)
    {
        const int send = track->indexOfSend(target.object);
        if (send < 0)
            return std::nullopt;
        return engine::dsp::faderPosition(track->getSend(send).getLevel());
    }
    return volumeAndPan(track->getVolume(), track->getPan());
}

void Session::writePass(const Pass& pass)
{
    arrangementOutOfDate = true;
    ++revision;

    // Its owner or target may have gone meanwhile.
    const auto fallback = ownValue(pass.owner, pass.target);
    if (!fallback || pass.samples.empty())
        return;

    if (getAutomation(pass.owner).getMode() != model::AutomationMode::read)
        setAutomationMode(pass.owner, model::AutomationMode::read);
    if (!startEdit("Write Automation", {scopeOf(pass.owner)}))
        return;

    auto lane = getAutomation(pass.owner).getOrAddLane(pass.target, &undoManager);
    const auto points = writtenPass(lane, pass.samples, pass.lastSeen, *fallback);
    for (int i = lane.getNumPoints(); --i >= 0;)
        lane.removePoint(i, &undoManager);
    for (const auto& point : points)
        lane.addPoint(point, &undoManager);
}

std::optional<double> Session::getControlValue(const ChainOwner& owner,
                                               const model::AutomationTarget& target) const
{
    if (const auto automated = getAutomatedValue(owner, target))
        return automated;
    return ownValue(owner, target);
}

bool Session::setControl(const ChainOwner& owner, const model::AutomationTarget& target,
                         double normalised)
{
    if (!ownValue(owner, target) || !canMoveControl(owner, target))
        return false;
    const auto before = getControlValue(owner, target).value_or(0.0);
    normalised = std::clamp(normalised, 0.0, 1.0);

    const auto now = juce::Time::getMillisecondCounter();
    continuingStep = hardwareControl && hardwareControl->owner == owner && hardwareControl->target == target
                     && now - hardwareTime < 500
                     && (collaboration != nullptr || undoManager.getUndoDescription() == hardwareUndoName);
    const juce::ScopedValueSetter<bool> knob(fromHardware, true);

    const auto gain = static_cast<double>(engine::dsp::faderGain(static_cast<float>(normalised)));
    switch (target.kind)
    {
    case model::AutomationTarget::Kind::volume:
        if (owner.kind == ChainOwner::Kind::track)
            setTrackVolume(owner.id, gain);
        else if (owner.kind == ChainOwner::Kind::bus)
            setBusVolume(owner.id, gain);
        else
            setMasterVolume(gain);
        break;
    case model::AutomationTarget::Kind::pan:
        if (owner.kind == ChainOwner::Kind::track)
            setTrackPan(owner.id, 2.0 * normalised - 1.0);
        else
            setBusPan(owner.id, 2.0 * normalised - 1.0);
        break;
    case model::AutomationTarget::Kind::sendLevel:
        setSendLevel(owner.id, target.object, gain);
        break;
    case model::AutomationTarget::Kind::effectParameter:
        if (const auto instance = getEffectInstance(target.object))
        {
            const auto& description = instance->getDescription();
            if (const int index = description.indexOf(target.parameter); index >= 0)
                setEffectParameter(target.object, target.parameter,
                                   description.parameters[static_cast<std::size_t>(index)].fromNormalised(
                                       static_cast<float>(normalised)));
        }
        break;
    }

    continuingStep = false;
    hardwareControl = MovedControl{owner, target};
    hardwareTime = now;
    hardwareUndoName = undoManager.getUndoDescription();

    // Refused (someone else's lock) if it neither moved nor was there already.
    const auto after = getControlValue(owner, target).value_or(before);
    return std::abs(after - before) > 1e-6 || std::abs(after - normalised) < 1e-3;
}

std::optional<Session::MovedControl> Session::takeMovedControl()
{
    return std::exchange(movedControl, std::nullopt);
}

std::optional<model::Track> Session::findTrack(model::ObjectId trackId) const
{
    const int index = project.indexOfTrack(trackId);
    if (index < 0)
        return std::nullopt;
    return project.getTrack(index);
}

void Session::projectChanged()
{
    arrangementOutOfDate = true;
    ++revision;
    if (!resolvingLengths)
        unsavedChanges = true;
}

void Session::valueTreePropertyChanged(juce::ValueTree& tree, const juce::Identifier& property)
{
    pushToPlugin(tree, property);

    static const juce::Identifier loopEnabled("loopEnabled"), data("data"), effectType("Effect"),
        filesType("Files");
    if (tree == project.getState() && property == loopEnabled)
        engine.setLooping(project.isLoopEnabled());
    else if (tree.hasType(filesType))
        instrumentSamples.request(juce::File(tree[property].toString()));
    else if (tree.hasType(effectType) && property == data && !writingFromPlugin
             && pluginInstances != nullptr)
    {
        // A preset, its undo or another participant's state: the plugin takes it.
        const model::Effect effect(tree);
        if (auto* plugin = pluginInstances->findPlugin(effect.getId()))
            plugin->setExtraState(effect.getExtraState());
    }

    projectChanged();
}

void Session::valueTreeChildAdded(juce::ValueTree&, juce::ValueTree&)
{
    // A clip or track added (or brought back by undo) may use a file not loaded yet.
    requestAllSources();
    instrumentSamples.requestAll(project);
    projectChanged();
}

void Session::valueTreeChildRemoved(juce::ValueTree&, juce::ValueTree&, int)
{
    projectChanged();
}

void Session::valueTreeChildOrderChanged(juce::ValueTree&, int, int)
{
    projectChanged();
}

// Plugins ------------------------------------------------------------------------------

model::ObjectId Session::addPlugin(const ChainOwner& owner, const juce::PluginDescription& plugin, int index)
{
    const bool ownerExists = owner.kind == ChainOwner::Kind::master ||
                             (owner.kind == ChainOwner::Kind::track && findTrack(owner.id)) ||
                             (owner.kind == ChainOwner::Kind::bus && findBus(owner.id));
    if (!ownerExists || pluginInstances == nullptr || plugin.isInstrument)
        return 0;
    // Its latency is known once it has loaded: none may be added while recording.
    if (isRecording())
    {
        editProblem = latencyWhileRecordingMessage;
        return 0;
    }

    if (!startEdit("Add " + plugin.name, {scopeOf(owner)}))
        return 0;
    auto effect = getEffects(owner).add(model::pluginEffectType, index, {}, &undoManager);
    effect.setPlugin(PluginInstances::referenceTo(plugin), &undoManager);
    return effect.getId();
}

model::ObjectId Session::setInstrumentPlugin(model::ObjectId trackId, const juce::PluginDescription& plugin)
{
    auto track = findTrack(trackId);
    if (!track || !track->isMidi() || pluginInstances == nullptr || !plugin.isInstrument)
        return 0;
    if (isRecording())
    {
        editProblem = latencyWhileRecordingMessage;
        return 0;
    }

    if (!startEdit("Instrument: " + plugin.name, {model::EditScope::track(trackId)}))
        return 0;
    if (const auto old = track->getInstrument())
        keepPluginState(*old);
    auto instrument = track->setInstrument(model::pluginEffectType, {}, &undoManager);
    instrument.setPlugin(PluginInstances::referenceTo(plugin), &undoManager);
    return instrument.getId();
}

PluginStatus Session::getPluginStatus(model::ObjectId effectId) const
{
    return pluginInstances != nullptr ? pluginInstances->getStatus(effectId) : PluginStatus::missing;
}

juce::StringArray Session::getUnavailablePlugins() const
{
    return pluginInstances != nullptr ? pluginInstances->getUnavailable() : juce::StringArray();
}

juce::String Session::getPluginProblem(model::ObjectId effectId) const
{
    return pluginInstances != nullptr ? pluginInstances->getProblem(effectId)
                                      : juce::String("plugins are not available here");
}

engine::plugins::PluginEffect* Session::findPlugin(model::ObjectId effectId) const
{
    return pluginInstances != nullptr ? pluginInstances->findPlugin(effectId) : nullptr;
}

std::shared_ptr<engine::plugins::PluginEffect> Session::sharePlugin(model::ObjectId effectId) const
{
    return pluginInstances != nullptr ? pluginInstances->sharePlugin(effectId) : nullptr;
}

void Session::pluginsChanged()
{
    if (pluginInstances == nullptr)
        return;
    options.plugins->readFolders(*options.catalogue);
    pluginInstances->retryMissing();
    arrangementOutOfDate = true;
    ++revision;
}

void Session::holdBackPlugins(const juce::StringArray& displayNames)
{
    if (pluginInstances != nullptr)
        for (const auto& name : displayNames)
            pluginInstances->holdBack(name);
}

void Session::allowPlugin(model::ObjectId effectId)
{
    if (pluginInstances != nullptr)
        pluginInstances->allow(effectId);
    arrangementOutOfDate = true;
}

void Session::allowAllPlugins()
{
    if (pluginInstances != nullptr)
        pluginInstances->allowAll();
    arrangementOutOfDate = true;
}

void Session::takePluginLoads()
{
    const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (now - lastPluginLoads < 0.25)
        return;
    lastPluginLoads = now;
    std::vector<PluginLoads::Reading> readings;
    for (const auto& [effectId, plugin] : pluginInstances->getPlugins())
    {
        const auto load = plugin->takeLoad();
        readings.push_back({effectId, plugin->getPluginDescription().name, load.average, load.peak, load.overruns});
    }
    pluginLoads.add(readings, now);
}

const PluginCatalogue* Session::getPluginCatalogue() const noexcept
{
    return pluginInstances != nullptr ? options.catalogue : nullptr;
}

void Session::takePluginChanges()
{
    const auto now = juce::Time::getMillisecondCounter();
    for (const auto& [effectId, plugin] : pluginInstances->getPlugins())
    {
        if (plugin->takeStateChanged())
        {
            unsavedChanges = true;
            ++revision;
            if (collaboration != nullptr)
                pluginStatesChanged[effectId] = now; // sent a second after it settles
        }

        plugin->takeParameterReports(pluginReports);
        if (pluginReports.empty())
            continue;
        auto effect = getEffect(effectId);
        if (!effect)
            continue;

        const auto& parameters = plugin->getDescription().parameters;
        for (const auto& report : pluginReports)
        {
            const auto& info = parameters[static_cast<std::size_t>(report.index)];
            if (!info.automatable)
                continue; // a meter, or something read-only: not an edit

            // While the song plays with writing on, the hand writes automation instead.
            if (const auto location = findEffect(effectId))
            {
                const auto target = model::AutomationTarget::effectParameter(effectId, info.id);
                const bool ended = report.gestureEnded && !report.inGesture;
                if (writeControl(location->owner, target, report.value, report.inGesture))
                {
                    if (ended)
                        releaseControl(location->owner, target);
                    continue;
                }
            }

            // One undo step per gesture in the plugin's editor; changes without a
            // gesture are one step while they keep coming (half a second apart at
            // most).
            const bool sameEdit = pluginEdit.effectId == effectId && pluginEdit.index == report.index &&
                                  (pluginEdit.gesture || now - pluginEdit.lastChange < 500);
            if (collaboration != nullptr)
            {
                juce::String why;
                if (!collaboration->mayEdit(scopesOfEffect(effectId), why))
                {
                    // Someone else holds its track: the plugin goes back to the project.
                    const auto value = effect->getParameter(info.id);
                    plugin->setParameter(report.index, value ? static_cast<float>(*value) : info.defaultValue);
                    editProblem = why + " Changes in this plugin's editor are undone.";
                    continue;
                }
                collaboration->beginTransaction("Change " + info.name, true, sameEdit);
            }
            else if (!sameEdit)
                undoManager.beginNewTransaction("Change " + info.name);

            writingFromPlugin = true;
            effect->setParameter(info.id, report.value, &undoManager);
            writingFromPlugin = false;

            pluginEdit = {effectId, report.index, now, report.inGesture};
            if (report.gestureEnded && !report.inGesture)
                pluginEdit = {}; // the next change starts a step of its own
        }
    }
}

void Session::pushToPlugin(const juce::ValueTree& tree, const juce::Identifier& property)
{
    // A parameter the model changed (the generic editor, undo, redo) reaches the
    // plugin; one the plugin changed itself is already there.
    if (writingFromPlugin || pluginInstances == nullptr)
        return;
    const auto effect = model::Effect::ofParameters(tree);
    if (!effect || effect->getType() != model::pluginEffectType)
        return;
    auto* plugin = pluginInstances->findPlugin(effect->getId());
    if (plugin == nullptr)
        return;
    const auto& description = plugin->getDescription();
    const int index = description.indexOf(property.toString());
    if (index < 0)
        return;
    const auto value = effect->getParameter(property.toString());
    plugin->setParameter(index, value ? static_cast<float>(*value)
                                      : description.parameters[static_cast<std::size_t>(index)].defaultValue);
}

void Session::keepPluginState(const model::Effect& effect)
{
    // Not undoable itself: undoing the removal brings the effect back with the state
    // it had when it went (undoing this too would bring back an older one).
    const juce::ScopedValueSetter<bool> writing(writingFromPlugin, true);
    if (auto* plugin = findPlugin(effect.getId()))
        model::Effect(effect).setExtraState(plugin->getExtraState());
}

void Session::keepPluginStates(const model::EffectList& effects)
{
    for (int i = 0; i < effects.getNumEffects(); ++i)
        keepPluginState(effects.getEffect(i));
}

juce::String Session::makeRecoveryText() const
{
    model::Project copy(project.getState().createCopy());
    if (pluginInstances != nullptr)
    {
        const auto find = [](auto&& self, juce::ValueTree tree, model::ObjectId wanted) -> juce::ValueTree {
            static const juce::Identifier effectType("Effect");
            if (tree.hasType(effectType) && model::Effect(tree).getId() == wanted)
                return tree;
            for (auto child : tree)
                if (auto found = self(self, child, wanted); found.isValid())
                    return found;
            return {};
        };
        for (const auto& [effectId, plugin] : pluginInstances->getPlugins())
            if (auto effect = find(find, copy.getState(), effectId); effect.isValid())
                model::Effect(effect).setExtraState(plugin->getExtraState());
    }
    return model::toJson(copy, projectFile.getParentDirectory());
}

void Session::storePluginStates()
{
    // Not an edit: the file gets what each plugin holds now. In co-op only those of tracks
    // this participant holds (the others' come from whoever holds theirs).
    if (pluginInstances == nullptr)
        return;
    writingFromPlugin = true;
    for (const auto& [effectId, plugin] : pluginInstances->getPlugins())
        if (auto effect = getEffect(effectId))
        {
            if (collaboration != nullptr)
            {
                const auto scopes = scopesOfEffect(effectId);
                if (scopes.empty() || !collaboration->holds(scopes.front())
                    || effect->getExtraState() == plugin->getExtraState())
                    continue;
                collaboration->beginTransaction("Plugin State", false, false);
            }
            effect->setExtraState(plugin->getExtraState());
        }
    writingFromPlugin = false;
}

Session::ExportPlugins Session::makeExportPlugins(double sampleRate) const
{
    ExportPlugins result;
    const auto add = [&](const model::Effect& effect) {
        const auto reference = effect.getPlugin();
        if (effect.getType() != model::pluginEffectType || !reference)
            return;
        const auto info = pluginInstances != nullptr ? pluginInstances->findInCatalogue(*reference)
                                                     : std::optional<PluginInfo>{};
        juce::String error;
        auto instance = info && info->isSupported()
                            ? options.plugins->loadNow(info->description, sampleRate, effectBlockSize, error)
                            : nullptr;
        auto created = instance != nullptr ? engine::plugins::PluginEffect::create(std::move(instance))
                                           : std::variant<std::unique_ptr<engine::plugins::PluginEffect>,
                                                          juce::String>(juce::String("missing"));
        if (!std::holds_alternative<std::unique_ptr<engine::plugins::PluginEffect>>(created))
        {
            result.missing.add(reference->name);
            return;
        }

        std::shared_ptr<engine::plugins::PluginEffect> plugin =
            std::move(std::get<std::unique_ptr<engine::plugins::PluginEffect>>(created));
        engine::fx::ProcessSetup setup;
        setup.sampleRate = sampleRate;
        setup.maximumBlockSize = effectBlockSize;
        setup.offline = true;
        auto hosted = std::make_shared<engine::fx::EffectInstance>(
            std::make_unique<engine::plugins::PluginSlot>(plugin), setup, false);

        // What it holds now if it plays, else what the project holds.
        const auto* playing = pluginInstances->findPlugin(effect.getId());
        const auto state = playing != nullptr ? playing->getExtraState() : effect.getExtraState();
        plugin->setExtraState(state);
        for (const auto& [parameterId, value] : effect.getParameters())
            if (const int index = plugin->getDescription().indexOf(parameterId); index >= 0 && playing == nullptr)
                plugin->setParameter(index, static_cast<float>(value));
        result.instances[effect.getId()] = std::move(hosted);
    };

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        if (const auto instrument = track.getInstrument())
            add(*instrument);
        for (int i = 0; i < track.getEffects().getNumEffects(); ++i)
            add(track.getEffects().getEffect(i));
    }
    for (int b = 0; b < project.getNumBuses(); ++b)
        for (int i = 0; i < project.getBus(b).getEffects().getNumEffects(); ++i)
            add(project.getBus(b).getEffects().getEffect(i));
    for (int i = 0; i < project.getMasterEffects().getNumEffects(); ++i)
        add(project.getMasterEffects().getEffect(i));
    return result;
}

} // namespace daw::controller
