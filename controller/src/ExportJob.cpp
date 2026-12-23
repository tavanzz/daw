#include "daw/controller/ExportJob.h"

#include "daw/controller/ArrangementBuilder.h"
#include "daw/controller/SampleCache.h"
#include "daw/controller/Session.h"
#include "daw/engine/io/SourcePool.h"

namespace daw::controller
{

ExportJob::ExportJob(const Session& session, ExportSettings settingsToUse)
    : projectState(session.getProject().getState().createCopy())
    , settings(std::move(settingsToUse))
    , stretchFolder(session.getStretchFolder())
{
    auto exportPlugins = session.makeExportPlugins(settings.sampleRate);
    plugins = std::move(exportPlugins.instances);
    missingPlugins = std::move(exportPlugins.missing);
}

juce::String ExportJob::extension() const
{
    switch (settings.format)
    {
    case ExportSettings::Format::flac:
        return ".flac";
    case ExportSettings::Format::mp3:
        return ".mp3";
    case ExportSettings::Format::wav:
        break;
    }
    return ".wav";
}

engine::io::BounceResult ExportJob::write(const engine::Arrangement& arrangement,
                                          const engine::io::BounceSettings& bounce,
                                          const std::function<bool(double)>& keepGoing) const
{
    if (settings.format != ExportSettings::Format::mp3)
        return engine::io::bounceToWav(arrangement, bounce, keepGoing);

    const juce::TemporaryFile wav(".wav");
    auto whole = bounce;
    whole.file = wav.getFile();
    whole.bitsPerSample = 32;
    whole.dither = false;
    auto outcome = engine::io::bounceToWav(arrangement, whole, keepGoing);
    if (outcome.cancelled || outcome.result.failed())
        return outcome;

    const auto encoder = settings.mp3Encoder != juce::File() ? settings.mp3Encoder
                                                             : engine::io::defaultMp3Encoder();
    const auto encoded = engine::io::encodeMp3(
        encoder, wav.getFile(), bounce.file, settings.mp3Bitrate,
        [&keepGoing] { return !keepGoing || keepGoing(1.0); });
    outcome.result = encoded.result;
    outcome.cancelled = encoded.cancelled;
    return outcome;
}

engine::io::BounceResult ExportJob::run(const std::function<bool(double)>& keepGoing)
{
    const model::Project project(projectState);

    if (settings.format == ExportSettings::Format::mp3 && settings.sampleRate > 48000.0)
    {
        engine::io::BounceResult refused;
        refused.result = juce::Result::fail("MP3 files are exported at 44.1 or 48 kHz.");
        return refused;
    }

    // Its own streams, at the export's rate: the session's belong to the audio thread,
    // which never waits for the disk; this thread may, so it reads what it needs as
    // it goes (synchronous streaming) and no file is held whole in memory.
    engine::io::StreamingOptions streaming;
    streaming.mode = engine::io::DiskStreamer::Mode::synchronous;
    streaming.computePeaks = false;
    engine::io::SourcePool pool(settings.sampleRate, 2, streaming);

    // Stretched clips play copies of their files: those not made yet are made first.
    StretchCache stretches(stretchFolder);
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int c = 0; c < track.getNumClips(); ++c)
            if (const auto clip = track.getClip(c); !clip.isMidi() && clip.getAudioFile().existsAsFile())
            {
                const auto made = stretches.render(clip.getAudioFile(), clip.getStretch(),
                                                   [&keepGoing](double) { return !keepGoing || keepGoing(0.0); });
                if (made.failed())
                {
                    engine::io::BounceResult failed;
                    failed.cancelled = keepGoing && !keepGoing(0.0);
                    if (!failed.cancelled)
                        failed.result = made;
                    return failed;
                }
            }
    }
    const auto playedFile = [&stretches](const model::Clip& clip) {
        return stretches.get(clip.getAudioFile(), clip.getStretch());
    };

    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        for (int c = 0; c < track.getNumClips(); ++c)
            if (const auto clip = track.getClip(c); !clip.isMidi())
                if (const auto file = playedFile(clip); file != juce::File())
                    pool.request(file);
    }

    while (!pool.waitForLoads(50))
    {
        if (keepGoing && !keepGoing(0.0))
        {
            engine::io::BounceResult cancelled;
            cancelled.cancelled = true;
            return cancelled;
        }
    }
    pool.collectFinishedLoads();

    const auto lookup = [&pool](const juce::File& file) {
        const auto* source = pool.find(file);
        return source != nullptr ? source->audio : nullptr;
    };

    // The instruments' samples, at the export's rate.
    SampleCache samples(settings.sampleRate);
    samples.requestAll(project);
    while (!samples.waitForLoads(50))
    {
        if (keepGoing && !keepGoing(0.0))
        {
            engine::io::BounceResult cancelled;
            cancelled.cancelled = true;
            return cancelled;
        }
    }

    // Built-in effects fresh at the export's rate, plugins the constructor's.
    const auto effects = [this](const ChainOwner&, const std::vector<model::Effect>& list) {
        std::vector<engine::ChainSlot> slots;
        for (const auto& effect : list)
        {
            engine::ChainSlot slot;
            if (effect.getType() == model::pluginEffectType)
            {
                const auto found = plugins.find(effect.getId());
                slot.instance = found != plugins.end() ? found->second : nullptr;
            }
            else
            {
                slot.instance = EffectInstances::makeInstance(effect.getType(), settings.sampleRate,
                                                              Session::effectBlockSize, false);
            }
            slots.push_back(std::move(slot));
        }
        return slots;
    };
    const auto build = [&] {
        // Plugins go through several renders for stems: each starts them afresh.
        for (const auto& [id, instance] : plugins)
            if (instance != nullptr)
                instance->restart();
        return buildArrangement(project, settings.sampleRate, lookup, {}, effects, {},
                                [&samples](const juce::File& file) { return samples.find(file); }, {},
                                playedFile);
    };
    auto arrangement = build();

    engine::io::BounceSettings bounce;
    bounce.file = settings.file;
    bounce.type = settings.format == ExportSettings::Format::flac
                      ? engine::io::BounceSettings::FileType::flac
                      : engine::io::BounceSettings::FileType::wav;
    bounce.bitsPerSample = settings.bitsPerSample;
    bounce.dither = settings.dither;
    bounce.includeTail = settings.includeTail;
    bounce.start = 0;
    bounce.end = arrangement->length;

    if (settings.range == ExportSettings::Range::loopRegion &&
        arrangement->loopEnd > arrangement->loopStart)
    {
        bounce.start = arrangement->loopStart;
        bounce.end = arrangement->loopEnd;
    }

    if (!settings.stems)
    {
        writtenTo = settings.file;
        return write(*arrangement, bounce, keepGoing);
    }

    // The mix first, thrown away: its length, tail included, is every stem's.
    if (bounce.includeTail && bounce.end > bounce.start)
    {
        const juce::TemporaryFile mix(".tmp");
        auto whole = bounce;
        whole.file = mix.getFile();
        const auto measured = engine::io::bounceToWav(
            *arrangement, whole, [&keepGoing](double) { return !keepGoing || keepGoing(0.0); });
        if (measured.cancelled || measured.result.failed())
            return measured;
        bounce.includeTail = false;
        bounce.silentAfter = bounce.end;
        bounce.end = bounce.start + measured.samplesWritten;
    }

    struct Stem
    {
        juce::int64 id = 0;
        bool bus = false;
        juce::String name;
    };
    std::vector<Stem> stems;
    for (std::size_t i = 0; i < arrangement->tracks.size(); ++i)
    {
        const auto id = arrangement->tracks[i].id;
        // A grouped track is in its group's stem, so that the stems add up to the mix.
        if (arrangement->tracks[i].heard && arrangement->tracks[i].toMix)
            stems.push_back({id, false, project.getTrack(project.indexOfTrack(id)).getName()});
    }
    for (const auto& bus : arrangement->buses)
    {
        const bool fed = std::any_of(
            arrangement->tracks.begin(), arrangement->tracks.end(), [&bus](const auto& track) {
                return track.heard && std::any_of(track.sends.begin(), track.sends.end(),
                                   [&bus](const auto& send) { return send.bus == bus.id; });
            });
        if (fed && (bus.leftGain > 0.0f || bus.rightGain > 0.0f))
            stems.push_back({bus.id, true,
                             project.getBus(project.indexOfBus(bus.id)).getName()});
    }

    engine::io::BounceResult outcome;
    if (stems.empty())
    {
        outcome.result = juce::Result::fail("There is nothing to export: no track is heard.");
        return outcome;
    }

    const auto folder = settings.file.getParentDirectory().getNonexistentChildFile(
        settings.file.getFileNameWithoutExtension() + " stems", "");
    if (!folder.createDirectory())
    {
        outcome.result = juce::Result::fail("The folder for the stems could not be made.");
        return outcome;
    }
    writtenTo = folder;

    int number = 0;
    for (const auto& stem : stems)
    {
        auto one = build();
        one->masterInserts = {};
        if (stem.bus)
        {
            // Its senders, heard only through their send to it.
            for (auto& track : one->tracks)
            {
                track.toMix = false;
                std::erase_if(track.sends,
                              [&stem](const auto& send) { return send.bus != stem.id; });
                for (auto& send : track.sends)
                    send.busIndex = 0;
            }
            std::erase_if(one->tracks, [](const auto& track) { return track.sends.empty(); });
            std::erase_if(one->buses, [&stem](const auto& bus) { return bus.id != stem.id; });
        }
        else
        {
            std::erase_if(one->tracks,
                          [&stem](const auto& track) { return track.id != stem.id; });
            for (auto& track : one->tracks)
                track.sends.clear();
            one->buses.clear();
        }

        // Tracks that key an effect of what is left stay, unheard.
        {
            std::vector<juce::int64> wanted;
            const auto need = [&wanted](const engine::EffectChain& chain) {
                for (const auto& slot : chain.slots)
                    if (slot.sidechain != 0)
                        wanted.push_back(slot.sidechain);
            };
            for (const auto& track : one->tracks)
                need(track.inserts);
            for (const auto& bus : one->buses)
                need(bus.inserts);
            const auto full = wanted.empty() ? nullptr : build();
            for (std::size_t w = 0; w < wanted.size(); ++w)
            {
                const auto is = [id = wanted[w]](const auto& track) { return track.id == id; };
                if (std::any_of(one->tracks.begin(), one->tracks.end(), is))
                    continue;
                const auto found = std::find_if(full->tracks.begin(), full->tracks.end(), is);
                if (found == full->tracks.end())
                    continue;
                found->toMix = false;
                found->sends.clear();
                need(found->inserts);
                one->tracks.push_back(std::move(*found));
            }
            // What they read stays alive with the full arrangement's sources.
            if (full != nullptr)
                one->sources.insert(one->sources.end(), full->sources.begin(), full->sources.end());
        }

        ++number;
        bounce.file = folder.getChildFile(
            juce::File::createLegalFileName(juce::String(number).paddedLeft('0', 2) + " "
                                            + stem.name)
            + extension());
        const auto written = write(*one, bounce, [&](double progress) {
            return !keepGoing
                   || keepGoing((number - 1 + progress) / static_cast<double>(stems.size()));
        });
        outcome.peak = std::max(outcome.peak, written.peak);
        outcome.samplesWritten = written.samplesWritten;
        if (written.cancelled || written.result.failed())
        {
            folder.deleteRecursively(); // made by this export: half a set is no use
            outcome.cancelled = written.cancelled;
            outcome.result = written.result;
            return outcome;
        }
    }
    return outcome;
}

} // namespace daw::controller
