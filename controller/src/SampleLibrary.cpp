#include "daw/controller/SampleLibrary.h"

#include <algorithm>

namespace daw::controller
{

SampleLibrary::SampleLibrary() = default;

SampleLibrary::~SampleLibrary()
{
    ++shared->generation; // the jobs give up
    workers.removeAllJobs(true, 5000);
}

void SampleLibrary::addFolder(const juce::File& folder)
{
    if (folder == juce::File() || folders.contains(folder))
        return;
    folders.add(folder);
    ++revision;
    rescan();
}

void SampleLibrary::removeFolder(const juce::File& folder)
{
    if (folders.removeAllInstancesOf(folder) == 0)
        return;
    std::erase_if(samples, [&folder](const LibrarySample& sample) {
        return sample.file.isAChildOf(folder);
    });
    ++revision;
    rescan();
}

void SampleLibrary::rescan()
{
    const int generation = ++shared->generation;
    ++shared->running;
    workers.addJob([state = shared, chosen = folders, generation] {
        std::vector<LibrarySample> found;
        for (const auto& folder : chosen)
        {
            for (const auto& entry : juce::RangedDirectoryIterator(
                     folder, true, "*.wav;*.aif;*.aiff;*.flac;*.mp3", juce::File::findFiles,
                     juce::File::FollowSymlinks::noCycles))
            {
                if (state->generation != generation || found.size() >= maximumFiles)
                    break;
                const auto file = entry.getFile();
                if (entry.isHidden() || file.getFileName().startsWithChar('.'))
                    continue;
                auto where = file.getParentDirectory().getRelativePathFrom(folder);
                where = where == "." ? folder.getFileName()
                                     : folder.getFileName() + "/" + where.replaceCharacter('\\', '/');
                found.push_back({file, file.getFileNameWithoutExtension(), where, false});
            }
        }
        std::sort(found.begin(), found.end(), [](const LibrarySample& a, const LibrarySample& b) {
            const int byFolder = a.folder.compareNatural(b.folder);
            return byFolder != 0 ? byFolder < 0 : a.name.compareNatural(b.name) < 0;
        });
        if (state->generation == generation)
        {
            const std::lock_guard lock(state->lock);
            state->finished = std::move(found);
            state->finishedGeneration = generation;
        }
        --state->running;
    });
}

bool SampleLibrary::isScanning() const noexcept
{
    return shared->running > 0;
}

bool SampleLibrary::update()
{
    const std::lock_guard lock(shared->lock);
    if (shared->finishedGeneration != shared->generation)
        return false;
    samples = std::move(shared->finished);
    shared->finished.clear();
    shared->finishedGeneration = -1;
    ++revision;
    return true;
}

bool SampleLibrary::waitForScan(int timeoutMilliseconds)
{
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(timeoutMilliseconds);
    while (isScanning() && juce::Time::getMillisecondCounter() < end)
        juce::Thread::sleep(2);
    update();
    return !isScanning();
}

std::vector<LibrarySample> SampleLibrary::search(const juce::String& text, bool favouritesOnly) const
{
    const auto words = juce::StringArray::fromTokens(text, " ", {});
    std::vector<LibrarySample> result;
    for (const auto& sample : samples)
    {
        const bool favourite = favourites.contains(sample.file.getFullPathName());
        if (favouritesOnly && !favourite)
            continue;
        const auto where = sample.folder + "/" + sample.name;
        if (std::all_of(words.begin(), words.end(),
                        [&where](const juce::String& word) { return where.containsIgnoreCase(word); }))
        {
            result.push_back(sample);
            result.back().favourite = favourite;
        }
    }
    return result;
}

void SampleLibrary::setFavourite(const juce::File& file, bool favourite)
{
    const bool changed = favourite ? favourites.insert(file.getFullPathName()).second
                                   : favourites.erase(file.getFullPathName()) > 0;
    if (changed)
        ++revision;
}

juce::String SampleLibrary::toJson() const
{
    juce::Array<juce::var> paths, liked;
    for (const auto& folder : folders)
        paths.add(folder.getFullPathName());
    for (const auto& path : favourites)
        liked.add(path);
    auto* object = new juce::DynamicObject();
    object->setProperty("folders", paths);
    object->setProperty("favourites", liked);
    return juce::JSON::toString(juce::var(object), true);
}

void SampleLibrary::fromJson(const juce::String& json)
{
    const auto value = juce::JSON::parse(json);
    folders.clear();
    favourites.clear();
    if (const auto* paths = value["folders"].getArray())
        for (const auto& path : *paths)
            if (juce::File::isAbsolutePath(path.toString()))
                folders.addIfNotAlreadyThere(juce::File(path.toString()));
    if (const auto* paths = value["favourites"].getArray())
        for (const auto& path : *paths)
            favourites.insert(path.toString());
    samples.clear();
    ++revision;
    rescan();
}

} // namespace daw::controller
