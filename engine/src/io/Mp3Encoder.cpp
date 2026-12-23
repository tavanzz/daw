#include "daw/engine/io/Mp3Encoder.h"

namespace daw::engine::io
{
juce::File defaultMp3Encoder()
{
#if JUCE_WINDOWS
    constexpr const char* name = "lame.exe";
#else
    constexpr const char* name = "lame";
#endif
    return juce::File::getSpecialLocation(juce::File::currentExecutableFile).getSiblingFile(name);
}

Mp3Result encodeMp3(const juce::File& encoder, const juce::File& wav, const juce::File& target,
                    int kilobitsPerSecond, const std::function<bool()>& keepGoing)
{
    const auto failed = [&target](const juce::String& reason) {
        return Mp3Result{juce::Result::fail("Could not export \"" + target.getFileName()
                                            + "\": " + reason),
                         false};
    };
    if (!encoder.existsAsFile())
        return failed("this copy of the app has no MP3 encoder.");

    const juce::TemporaryFile temporary(target);
    juce::ChildProcess process;
    // No output is read, so it asks for none: a full pipe would stall it.
    if (!process.start(juce::StringArray{encoder.getFullPathName(), "--silent", "--cbr", "-b",
                                         juce::String(kilobitsPerSecond), wav.getFullPathName(),
                                         temporary.getFile().getFullPathName()},
                       0))
        return failed("the MP3 encoder could not be started.");

    while (!process.waitForProcessToFinish(50))
        if (keepGoing && !keepGoing())
        {
            process.kill();
            process.waitForProcessToFinish(5000);
            return {juce::Result::ok(), true};
        }

    if (process.getExitCode() != 0 || temporary.getFile().getSize() == 0)
        return failed("the MP3 encoder failed (is the disk full?).");
    if (!temporary.overwriteTargetFileWithTemporary())
        return failed("the existing file could not be replaced.");
    return {};
}
} // namespace daw::engine::io
