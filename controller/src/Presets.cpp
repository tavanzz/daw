#include "daw/controller/Presets.h"

#include <algorithm>

namespace daw::controller
{

juce::File presetFolder(const juce::File& root, const model::EffectSettings& settings)
{
    const auto name = settings.plugin
                          ? settings.plugin->format + "-" + juce::String::toHexString(settings.plugin->uniqueId)
                          : settings.type;
    return root.getChildFile(juce::File::createLegalFileName(name));
}

std::vector<juce::File> listPresets(const juce::File& folder)
{
    std::vector<juce::File> result;
    for (const auto& file :
         folder.findChildFiles(juce::File::findFiles, false, "*" + model::presetFileExtension))
        result.push_back(file);
    std::sort(result.begin(), result.end(), [](const juce::File& a, const juce::File& b) {
        return a.getFileNameWithoutExtension().compareNatural(b.getFileNameWithoutExtension()) < 0;
    });
    return result;
}

juce::Result savePreset(const juce::File& root, const juce::String& name,
                        const model::EffectSettings& settings)
{
    const auto fileName = juce::File::createLegalFileName(name.trim());
    if (fileName.isEmpty() || fileName.startsWithChar('.'))
        return juce::Result::fail("A preset needs a name.");
    const auto folder = presetFolder(root, settings);
    if (const auto made = folder.createDirectory(); made.failed())
        return made;

    auto kept = settings;
    const auto samples = folder.getChildFile(fileName + " samples");
    for (auto& [key, file] : kept.files)
    {
        const auto copy = samples.getChildFile(key + " " + file.getFileName());
        if (file == copy)
            continue;
        if (!file.existsAsFile())
            return juce::Result::fail("Cannot find " + file.getFileName() + ".");
        if (samples.createDirectory().failed() || !file.copyFileTo(copy))
            return juce::Result::fail("Cannot copy " + file.getFileName() + ".");
        file = copy;
    }

    const auto target = folder.getChildFile(fileName + model::presetFileExtension);
    if (!target.replaceWithText(model::toPresetJson(kept, folder), false, false, "\n"))
        return juce::Result::fail("Cannot write " + target.getFileName() + ".");
    return juce::Result::ok();
}

juce::Result loadPreset(const juce::File& file, model::EffectSettings& settings)
{
    if (!file.existsAsFile())
        return juce::Result::fail("Cannot find " + file.getFileName() + ".");
    const auto read = model::readPreset(file.loadFileAsString(), file.getParentDirectory(), settings);
    if (read.failed())
        return juce::Result::fail("Cannot load " + file.getFileNameWithoutExtension() + ": "
                                  + read.getErrorMessage() + ".");
    return read;
}

} // namespace daw::controller
