#pragma once

#include <atomic>
#include <thread>

namespace Multivy::Native
{
    /// What the user last did with the mouse and the keyboard, for the focus
    /// guard (DESIGN.md section 10): low-level hooks on a thread of their own,
    /// so a busy host can never make the user's mouse lag.
    ///
    /// Only times are kept, and which window a button press landed on - never
    /// which keys, and nothing is written anywhere (section 16).
    class InputWatch
    {
    public:
        InputWatch();
        ~InputWatch();

        InputWatch(InputWatch const&) = delete;
        InputWatch& operator=(InputWatch const&) = delete;

        /// GetTickCount64 times; 0 for never.
        uint64_t ClickAt() const { return m_clickAt.load(); }
        /// The top-level window under the last button press.
        HWND ClickedWindow() const { return reinterpret_cast<HWND>(m_clicked.load()); }
        /// Its process, as it was at the press: the window may be gone since
        /// (a dialog closes with the click that answers it).
        DWORD ClickedProcess() const { return m_clickedProcess.load(); }
        uint64_t KeyAt() const { return m_keyAt.load(); }
        /// The last press or release of Alt or a Windows key.
        uint64_t SwitchKeyAt() const { return m_switchKeyAt.load(); }

    private:
        void Run();

        std::atomic<uint64_t> m_clickAt{ 0 };
        std::atomic<uintptr_t> m_clicked{ 0 };
        std::atomic<DWORD> m_clickedProcess{ 0 };
        std::atomic<uint64_t> m_keyAt{ 0 };
        std::atomic<uint64_t> m_switchKeyAt{ 0 };
        std::atomic<DWORD> m_threadId{ 0 };
        std::thread m_thread;
    };
}
