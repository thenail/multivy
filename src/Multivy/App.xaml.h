#pragma once

#include "App.xaml.g.h"
#include "FlyoutWindow.xaml.h"
#include "InstanceWindow.xaml.h"
#include "Link.h"
#include "MainWindow.xaml.h"
#include "Services.h"

namespace winrt::Multivy::implementation
{
    /// The UI process: the main window and the tray flyout - from M2 also
    /// the instance windows - and nothing that has to keep running once they
    /// are closed. Started by the host (see Link.h); exits when no window is
    /// open.
    struct App : AppT<App>
    {
        App();

        void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);

    private:
        enum class Action { Flyout, Main, Settings, Open };

        void OnMessage(::Multivy::Link::Message const& message);
        void Send(::Multivy::Link::Message const& message);
        void SetupServices();
        void ReadInstances(::Multivy::Core::Json::Value const& list);

        /// Sends a request the host answers (create, rename, delete), and
        /// keeps what to do with its answer.
        void Ask(::Multivy::Link::Message message, ::Multivy::Services::Answered answered);

        void OpenMain(bool settings);
        /// An instance in a window of its own; and back in the main window.
        void OpenOwnWindow(std::wstring const& id);
        void BringBack(std::wstring const& id);
        void ExitIfIdle();
        void Close();

        ::Multivy::Services m_services;
        std::unique_ptr<::Multivy::Link::Endpoint> m_link;
        HWND m_host{};

        /// What the host started this process to open, opened once the
        /// host's state has arrived.
        Action m_action{ Action::Flyout };
        std::wstring m_openId; // --open=<id>: the instance to open in its own window
        void OpenFromShortcut(std::wstring const& id);
        bool m_started{ false };

        std::map<std::wstring, ::Multivy::Services::Answered> m_waiting;
        int m_nextRequest{ 1 };

        com_ptr<FlyoutWindow> m_flyout;
        com_ptr<MainWindow> m_main;
        std::map<std::wstring, com_ptr<InstanceWindow>> m_own;

        /// Gives up if the host never answers, rather than lingering unseen.
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_helloTimeout{ nullptr };

        bool m_exiting{ false };
    };
}
