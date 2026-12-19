#include "pch.h"
#include "Services.h"

namespace Multivy
{
    namespace
    {
        Services* g_services = nullptr;
    }

    Services& Services::Get()
    {
        return *g_services;
    }

    void Services::Set(Services* services)
    {
        g_services = services;
    }

    InstanceView const* Services::Find(std::wstring const& id) const
    {
        auto found = std::find_if(Instances.begin(), Instances.end(), [&](auto const& v) { return v.Instance.Id == id; });
        return found == Instances.end() ? nullptr : &*found;
    }

    std::wstring StatusText(InstanceView const& view)
    {
        if (view.Stopping) return L"Stopping…";
        if (view.Instance.Paused) return L"Paused";
        if (view.Attention) return L"Waiting for an answer";
        if (view.Running)
            return L"Running – " + std::to_wstring(view.Processes) + (view.Processes == 1 ? L" process" : L" processes");
        if (view.Launching) return L"Starting…";
        return L"Not running";
    }
}
