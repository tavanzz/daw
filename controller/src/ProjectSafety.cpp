#include "daw/controller/ProjectSafety.h"

#include "daw/controller/Session.h"
#include "daw/model/ProjectFile.h"

#include <algorithm>

namespace daw::controller
{

namespace
{
constexpr const char* recoveryExtension = ".recovery";
constexpr const char* recoveryMarker = "micin-recovery";
constexpr const char* lockPrefix = "micinstation-recovery-";

// "<name> 2026-01-31 14-05-09", or with " (n)" for more saves in one second.
bool isBackupNameOf(const juce::String& fileName, const juce::String& projectName)
{
    if (!fileName.startsWith(projectName + " "))
        return false;
    const auto stamp = fileName.substring(projectName.length() + 1).upToFirstOccurrenceOf(" (", false, false);
    return stamp.length() == 19 && stamp.containsOnly("0123456789- ");
}
} // namespace

bool isBackup(const juce::File& file)
{
    if (file.getParentDirectory().getFileName() != backupsFolderName || !model::isProjectFile(file))
        return false;
    const auto name = file.getFileNameWithoutExtension().upToFirstOccurrenceOf(" (", false, false);
    return name.length() > 20 && isBackupNameOf(name, name.dropLastCharacters(20));
}

bool keepBackup(const juce::File& projectFile, juce::Time now)
{
    if (!projectFile.existsAsFile())
        return true;

    const auto folder = projectFile.getParentDirectory().getChildFile(backupsFolderName);
    if (!folder.createDirectory())
        return false;

    const auto name = projectFile.getFileNameWithoutExtension();
    const auto extension = projectFile.getFileExtension();
    const auto target =
        folder.getNonexistentChildFile(name + " " + now.formatted("%Y-%m-%d %H-%M-%S"), extension);
    if (!projectFile.copyFileTo(target))
        return false;

    auto backups = folder.findChildFiles(juce::File::findFiles, false, "*" + extension);
    backups.removeIf([&name](const juce::File& file) {
        return !isBackupNameOf(file.getFileNameWithoutExtension(), name);
    });
    // By name: the date in it, not the time the file system gives a copy.
    std::sort(backups.begin(), backups.end(), [](const juce::File& a, const juce::File& b) {
        return a.getFileName().compareNatural(b.getFileName()) > 0;
    });
    for (int i = backupsToKeep; i < backups.size(); ++i)
        backups.getReference(i).deleteFile();
    return true;
}

ProjectRecovery::ProjectRecovery(juce::File folderToUse)
    : folder(std::move(folderToUse))
    , id(juce::Uuid().toString())
    , file(folder.getChildFile(id + recoveryExtension))
{
}

ProjectRecovery::~ProjectRecovery()
{
    discard();
}

void ProjectRecovery::update(const Session& session, double nowSeconds)
{
    if (!session.hasUnsavedChanges())
    {
        discard();
        return;
    }
    if (session.isRecording() || session.isCollaborating())
        return;

    if (session.getRevision() == writtenRevision)
        return;
    if (changedSince < 0.0)
        changedSince = nowSeconds;
    else if (nowSeconds - changedSince >= intervalSeconds)
        writeNow(session);
}

bool ProjectRecovery::writeNow(const Session& session)
{
    changedSince = -1.0; // tried: the next one an interval from now, even after a failure
    if (!folder.createDirectory())
        return false;
    if (lock == nullptr)
    {
        lock = std::make_unique<juce::InterProcessLock>(lockPrefix + id);
        if (!lock->enter(0))
        {
            lock.reset();
            return false;
        }
    }

    auto* envelope = new juce::DynamicObject();
    envelope->setProperty("format", recoveryMarker);
    envelope->setProperty("projectFile", session.getProjectFile().getFullPathName());
    envelope->setProperty("savedAt", juce::Time::currentTimeMillis());
    envelope->setProperty("project", session.makeRecoveryText());

    const juce::TemporaryFile temporary(file);
    if (!temporary.getFile().replaceWithText(juce::JSON::toString(juce::var(envelope)), false, false, "\n")
        || !temporary.overwriteTargetFileWithTemporary())
        return false;

    writtenRevision = session.getRevision();
    return true;
}

std::vector<AbandonedCopy> ProjectRecovery::findAbandoned() const
{
    std::vector<AbandonedCopy> copies;
    for (const auto& candidate :
         folder.findChildFiles(juce::File::findFiles, false, juce::String("*") + recoveryExtension))
    {
        if (candidate == file)
            continue;
        juce::InterProcessLock other(lockPrefix + candidate.getFileNameWithoutExtension());
        if (!other.enter(0))
            continue; // its run is still going
        other.exit();

        const auto envelope = juce::JSON::parse(candidate);
        const auto text = envelope["project"].toString();
        if (envelope["format"].toString() != recoveryMarker || text.isEmpty())
            continue;
        const auto path = envelope["projectFile"].toString();
        copies.push_back({candidate, path.isEmpty() ? juce::File() : juce::File(path),
                          juce::Time(static_cast<juce::int64>(envelope["savedAt"])), text});
    }

    std::sort(copies.begin(), copies.end(),
              [](const AbandonedCopy& a, const AbandonedCopy& b) { return a.savedAt > b.savedAt; });
    return copies;
}

void ProjectRecovery::remove(const AbandonedCopy& copy)
{
    copy.file.deleteFile();
}

void ProjectRecovery::discard()
{
    changedSince = -1.0;
    writtenRevision = 0;
    if (lock != nullptr)
    {
        file.deleteFile();
        lock.reset();
    }
}

} // namespace daw::controller
