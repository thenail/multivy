#pragma once

#include <UIAutomation.h>
#include <string>

/// Small UI Automation helpers shared by the MCP tools and the instance page.
namespace Multivy::Native::Uia
{
    /// A classic Win32 button: an HWND of its own, of the system's "Button"
    /// class (a #32770 dialog's buttons are these).
    inline bool IsWin32Button(IUIAutomationElement* element)
    {
        UIA_HWND native = nullptr;
        if (FAILED(element->get_CurrentNativeWindowHandle(&native)) || !native) return false;
        wchar_t name[32]{};
        GetClassNameW(static_cast<HWND>(native), name, 32);
        return _wcsicmp(name, L"Button") == 0;
    }

    inline HRESULT DefaultAction(IUIAutomationElement* element)
    {
        IUIAutomationLegacyIAccessiblePattern* legacy = nullptr;
        HRESULT hr = element->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId, IID_PPV_ARGS(&legacy));
        if (FAILED(hr) || !legacy) return FAILED(hr) ? hr : E_NOINTERFACE;
        hr = legacy->DoDefaultAction();
        legacy->Release();
        return hr;
    }

    /// Presses a button or anything else that can be invoked. A Win32 button
    /// is pressed through its default action: UI Automation's Invoke on one
    /// makes the app wait 2 s before it sees the click, the default action
    /// 7 ms (spike C1, c1_probe.py). Everything else through Invoke, and
    /// failing that its default action.
    inline HRESULT Press(IUIAutomationElement* element)
    {
        if (IsWin32Button(element))
        {
            HRESULT hr = DefaultAction(element);
            if (SUCCEEDED(hr)) return hr;
        }
        IUIAutomationInvokePattern* invoke = nullptr;
        HRESULT hr = element->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&invoke));
        if (SUCCEEDED(hr) && invoke)
        {
            hr = invoke->Invoke();
            invoke->Release();
            return hr;
        }
        return DefaultAction(element);
    }
}
