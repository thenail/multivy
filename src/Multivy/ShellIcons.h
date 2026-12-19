#pragma once

#include <string>

namespace Multivy::ShellIcons
{
    /// The icon Explorer shows for a file - a shortcut, a program - at about
    /// this many pixels, for an Image. Null when there is none. Kept, so each
    /// file is asked for once per process.
    winrt::Microsoft::UI::Xaml::Media::ImageSource For(std::wstring const& path, int pixels);
}
