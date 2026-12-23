#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <vector>

namespace daw::controller
{

class Session;

/** The folder next to a project file where earlier saves of it are kept. */
inline constexpr const char* backupsFolderName = "Backups";
inline constexpr int backupsToKeep = 10;

/** Whether the file is one of the backups keepBackup() makes. */
[[nodiscard]] bool isBackup(const juce::File& file);

/** Before projectFile is written again: copies what it holds now into Backups/, as
    "<name> <date>.micin", and keeps the newest backupsToKeep of this project. Does
    nothing without a file to copy. False if the copy could not be made. */
bool keepBackup(const juce::File& projectFile, juce::Time now = juce::Time::getCurrentTime());

/** A recovery copy left by a run that ended without closing its project. */
struct AbandonedCopy
{
    juce::File file;        ///< the copy itself
    juce::File projectFile; ///< the project it was made from; empty if never saved
    juce::Time savedAt;
    juce::String project;   ///< the project as model::toJson() writes it
};

/**
    The recovery copy of the open project: a file of its own in a folder of the
    user's settings, written while there are unsaved changes and removed as soon as
    there are none (saved, or left on purpose), so the user's project file only ever
    changes on Save. A copy whose run holds it no longer is offered at the next start.

    None while recording (the takes have their journal) or in a co-op session (its
    copy is saved on its own).

    Message thread.
*/
class ProjectRecovery
{
public:
    static constexpr double intervalSeconds = 60.0;

    explicit ProjectRecovery(juce::File folderToUse);
    /** A run that ends on purpose leaves no copy. */
    ~ProjectRecovery();

    ProjectRecovery(const ProjectRecovery&) = delete;
    ProjectRecovery& operator=(const ProjectRecovery&) = delete;

    /** Writes or removes this run's copy as the session needs; call regularly. */
    void update(const Session& session, double nowSeconds);

    /** Writes this run's copy at once (after recovering one). False if it could not. */
    bool writeNow(const Session& session);

    /** Copies of runs that are over, newest first. */
    [[nodiscard]] std::vector<AbandonedCopy> findAbandoned() const;

    static void remove(const AbandonedCopy& copy);

private:
    void discard();

    const juce::File folder;
    const juce::String id;
    const juce::File file;
    std::unique_ptr<juce::InterProcessLock> lock; // held while this run's copy may exist
    double changedSince = -1.0;                   // when unwritten changes appeared
    juce::uint64 writtenRevision = 0;
};

} // namespace daw::controller
