#include "pch.h"
#include "Native/Audio.h"

#include <audiopolicy.h>
#include <mmdeviceapi.h>

namespace Multivy::Native::Audio
{
    void Mute(std::set<unsigned long> const& processIds)
    {
        if (processIds.empty()) return;
        winrt::com_ptr<IMMDeviceEnumerator> devices;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(devices.put()))))
            return;
        winrt::com_ptr<IMMDeviceCollection> outputs;
        if (FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, outputs.put()))) return;
        UINT count = 0;
        outputs->GetCount(&count);
        for (UINT i = 0; i < count; ++i)
        {
            winrt::com_ptr<IMMDevice> device;
            winrt::com_ptr<IAudioSessionManager2> manager;
            winrt::com_ptr<IAudioSessionEnumerator> sessions;
            if (FAILED(outputs->Item(i, device.put())) ||
                FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, manager.put_void())) ||
                FAILED(manager->GetSessionEnumerator(sessions.put())))
                continue;
            int sessionCount = 0;
            sessions->GetCount(&sessionCount);
            for (int s = 0; s < sessionCount; ++s)
            {
                winrt::com_ptr<IAudioSessionControl> control;
                if (FAILED(sessions->GetSession(s, control.put()))) continue;
                auto control2 = control.try_as<IAudioSessionControl2>();
                DWORD pid = 0;
                if (!control2 || FAILED(control2->GetProcessId(&pid)) || !processIds.contains(pid)) continue;
                if (auto volume = control.try_as<ISimpleAudioVolume>())
                {
                    BOOL muted = FALSE;
                    volume->GetMute(&muted);
                    if (!muted) volume->SetMute(TRUE, nullptr);
                }
            }
        }
    }
}
