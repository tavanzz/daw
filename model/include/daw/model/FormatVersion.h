#pragma once

namespace daw::model
{

/** Version of the project file format written by this build.

    Bump it whenever the on-disk format changes, and add a migration from the
    previous version so that older projects keep loading. */
inline constexpr int currentFormatVersion = 10;

/** True if this build can read a project saved with the given format version.
    Files written by newer builds are rejected rather than half-read. */
[[nodiscard]] bool canReadFormatVersion(int version) noexcept;

/** Part of the message a project from a newer version is refused with, so that a UI can
    offer to update the app. */
inline constexpr const char* newerFormatMessage = "saved by a newer version of the app";

} // namespace daw::model
