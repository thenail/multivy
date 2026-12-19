#pragma once

#include <set>

/// Test runs play no sound through the user's speakers (DESIGN.md section
/// 12): a Unity player is told so by its bridge; anything else is muted
/// through its own volume in Windows' mixer.
namespace Multivy::Native::Audio
{
    /// Mutes every audio session of these processes on every output device.
    /// A process has a session only once it has played something, so this is
    /// called again while they run.
    void Mute(std::set<unsigned long> const& processIds);
}
