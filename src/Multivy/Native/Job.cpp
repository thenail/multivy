#include "pch.h"
#include "Native/Job.h"

namespace Multivy::Native
{
    namespace
    {
        std::wstring NameFor(std::wstring const& instanceId)
        {
            return L"Local\\Multivy.Instance." + instanceId;
        }
    }

    Job::Job(std::wstring const& instanceId)
    {
        auto name = NameFor(instanceId);
        m_job = OpenJobObjectW(JOB_OBJECT_ALL_ACCESS, FALSE, name.c_str());
        if (!m_job) m_job = CreateJobObjectW(nullptr, name.c_str());
    }

    Job::~Job()
    {
        if (m_job) CloseHandle(m_job);
    }

    bool Job::Exists(std::wstring const& instanceId)
    {
        HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, NameFor(instanceId).c_str());
        if (job) CloseHandle(job);
        return job != nullptr;
    }

    bool Job::Assign(HANDLE process) const
    {
        if (!m_job || !AssignProcessToJobObject(m_job, process)) return false;

        // The copy that keeps the job's name alive. Not closed: it belongs
        // to the process now, and goes when the process does.
        HANDLE copy = nullptr;
        DuplicateHandle(GetCurrentProcess(), m_job, process, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS);
        return true;
    }

    std::vector<DWORD> Job::ProcessIds() const
    {
        std::vector<DWORD> ids;
        if (!m_job) return ids;

        // Room for a fair number; asked again with more if it was not enough.
        for (DWORD room = 64; room <= 4096; room *= 4)
        {
            std::vector<BYTE> buffer(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + room * sizeof(ULONG_PTR));
            auto list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(buffer.data());
            if (QueryInformationJobObject(m_job, JobObjectBasicProcessIdList, list, static_cast<DWORD>(buffer.size()),
                                          nullptr) ||
                GetLastError() == ERROR_MORE_DATA)
            {
                if (list->NumberOfAssignedProcesses > list->NumberOfProcessIdsInList) continue;
                for (DWORD i = 0; i < list->NumberOfProcessIdsInList; ++i)
                    ids.push_back(static_cast<DWORD>(list->ProcessIdList[i]));
                return ids;
            }
            return ids;
        }
        return ids;
    }

    bool Job::Contains(DWORD processId) const
    {
        if (!m_job) return false;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
        if (!process) return false;
        BOOL inside = FALSE;
        IsProcessInJob(process, m_job, &inside);
        CloseHandle(process);
        return inside != FALSE;
    }

    void Job::Terminate() const
    {
        if (m_job) TerminateJobObject(m_job, 0);
    }

    bool Job::CapProcessor(unsigned rate) const
    {
        if (!m_job) return false;
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION control{};
        if (rate)
        {
            control.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            control.CpuRate = rate;
        }
        return SetInformationJobObject(m_job, JobObjectCpuRateControlInformation, &control, sizeof(control)) != FALSE;
    }
}
