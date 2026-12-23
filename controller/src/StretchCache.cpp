#include "daw/controller/StretchCache.h"

#include "daw/engine/io/Stretch.h"
#include "daw/model/Clip.h"

namespace daw::controller
{

static_assert(engine::io::minimumStretch == model::Clip::minimumStretch
              && engine::io::maximumStretch == model::Clip::maximumStretch);

StretchCache::StretchCache(juce::File folderToUse) : folder(std::move(folderToUse))
{
    prune();
}

StretchCache::~StretchCache()
{
    state->stop.store(true);
    worker.removeAllJobs(true, -1);
}

juce::File StretchCache::defaultFolder()
{
    return juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("daw-stretched");
}

juce::File StretchCache::fileFor(const juce::File& source, double stretch) const
{
    const auto identity = source.getFullPathName() + "|" + juce::String(source.getSize()) + "|"
                          + juce::String(source.getLastModificationTime().toMilliseconds()) + "|"
                          + juce::String(stretch, 9);
    return folder.getChildFile(juce::String::toHexString(identity.hashCode64()) + ".wav");
}

void StretchCache::prune() const
{
    const auto old = juce::Time::getCurrentTime() - juce::RelativeTime::days(30.0);
    for (const auto& file : folder.findChildFiles(juce::File::findFiles, false, "*.wav"))
        if (file.getLastModificationTime() < old)
            file.deleteFile();
}

juce::File StretchCache::get(const juce::File& source, double stretch)
{
    if (juce::exactlyEqual(stretch, 1.0) || !source.existsAsFile())
        return source;

    const auto target = fileFor(source, stretch);
    const auto path = target.getFullPathName();
    if (target.existsAsFile())
    {
        if (touched.insert(path).second)
            target.setLastModificationTime(juce::Time::getCurrentTime());
        return target;
    }

    {
        const std::scoped_lock lock(state->lock);
        if (state->failed.contains(path) || !state->pending.insert(path).second)
            return {};
    }
    state->running.fetch_add(1);
    worker.addJob([shared = state, source, target, stretch, path] {
        const auto result = engine::io::stretchFile(source, target, stretch,
                                                    [&shared](double) { return !shared->stop.load(); });
        {
            const std::scoped_lock lock(shared->lock);
            shared->pending.erase(path);
            if (result.failed())
            {
                shared->failed.insert(path);
                shared->problem = result.getErrorMessage();
            }
        }
        shared->finished.fetch_add(1);
        shared->running.fetch_sub(1);
    });
    return {};
}

bool StretchCache::hasFailed(const juce::File& source, double stretch) const
{
    if (juce::exactlyEqual(stretch, 1.0) || !source.existsAsFile())
        return false;
    const auto path = fileFor(source, stretch).getFullPathName();
    const std::scoped_lock lock(state->lock);
    return state->failed.contains(path);
}

juce::Result StretchCache::render(const juce::File& source, double stretch,
                                  const std::function<bool(double)>& progress)
{
    if (juce::exactlyEqual(stretch, 1.0))
        return juce::Result::ok();
    const auto target = fileFor(source, stretch);
    if (target.existsAsFile())
        return juce::Result::ok();
    return engine::io::stretchFile(source, target, stretch, progress);
}

juce::String StretchCache::takeProblem()
{
    const std::scoped_lock lock(state->lock);
    return std::exchange(state->problem, {});
}

} // namespace daw::controller
