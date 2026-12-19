#pragma once

#include <string>
#include <vector>

namespace Multivy::Native
{
    /// An instance's job object (DESIGN.md sections 5 and 11): everything the
    /// instance runs is in it, and so is everything those processes start.
    ///
    /// Named Local\Multivy.Instance.<id>, so a host started again finds it.
    /// Windows drops the name once no process holds a handle to the job -
    /// even with processes still in it (spike 9, R3) - so each process put in
    /// it gets a copy of the handle, and the name lasts as long as any of
    /// them runs. Not KILL_ON_JOB_CLOSE: the host quitting or crashing must
    /// not take the user's editor with it.
    class Job
    {
    public:
        /// The instance's job if it exists (a host before this one made it),
        /// else a new one.
        explicit Job(std::wstring const& instanceId);
        ~Job();

        Job(Job const&) = delete;
        Job& operator=(Job const&) = delete;

        /// Only opens; nothing when the instance has no job.
        static bool Exists(std::wstring const& instanceId);

        bool Valid() const { return m_job != nullptr; }

        /// Puts a process in the job and gives it a copy of the job's handle.
        /// The process handle needs PROCESS_SET_QUOTA, PROCESS_TERMINATE and
        /// PROCESS_DUP_HANDLE.
        bool Assign(HANDLE process) const;

        std::vector<DWORD> ProcessIds() const;
        bool Contains(DWORD processId) const;

        /// Ends every process in it at once.
        void Terminate() const;

        /// Holds every process in it to a hard share of the processor, in
        /// hundredths of a percent (100: 1%); 0 lifts it. Pause (DESIGN.md
        /// section 7).
        bool CapProcessor(unsigned rate) const;

    private:
        HANDLE m_job{};
    };
}
