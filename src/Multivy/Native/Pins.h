#pragma once

#include <optional>
#include <vector>
#include "Instances/Instance.h"

namespace Multivy::Native::Pins
{
    /// The user's taskbar pins: the shortcuts in
    /// %APPDATA%\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar,
    /// resolved and normalized (Unity Hub's shows as Unity), in name order. A
    /// new instance's taskbar starts from these (DESIGN.md section 8).
    std::vector<Core::Instances::Pin> Read();

    /// A program or a shortcut the user picked to add to an instance's
    /// taskbar; nothing for anything else.
    std::optional<Core::Instances::Pin> FromFile(std::wstring const& path);

    /// A shortcut's AppUserModelID, or empty.
    std::wstring AppIdOf(std::wstring const& shortcut);

    /// The pins an instance's taskbar can have even if the user's has
    /// neither: Unity (when Unity Hub is installed) and the folder view.
    std::optional<Core::Instances::Pin> Unity();
    Core::Instances::Pin Folders();
}
