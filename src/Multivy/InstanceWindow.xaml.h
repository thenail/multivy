#pragma once

#include "InstanceWindow.g.h"
#include "InstancePage.xaml.h"

namespace winrt::Multivy::implementation
{
    struct InstanceWindow : InstanceWindowT<InstanceWindow>
    {
        InstanceWindow();
        ~InstanceWindow();

        void ShowInstance(std::wstring const& id);
        std::wstring const& Id() const { return m_id; }
        void RestoreAndActivate();

        /// Back to the main window.
        std::function<void()> BringBack;

    private:
        void SetFullScreen(bool fullScreen);
        void UpdateActive();
        void UpdateTitle();

        std::wstring m_id;
        std::wstring m_taskbarName; // the name its taskbar button was given
        bool m_fullScreen{ false };
        HICON m_icon{};
        int m_changedToken{ 0 };
    };
}

namespace winrt::Multivy::factory_implementation
{
    struct InstanceWindow : InstanceWindowT<InstanceWindow, implementation::InstanceWindow>
    {
    };
}
