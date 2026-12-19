#include "pch.h"
#include "Paths.h"

#include <ShlObj.h>
#include <appmodel.h>

namespace Multivy::Core::Paths
{
    namespace
    {
        std::wstring KnownFolder(KNOWNFOLDERID const& id)
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
            CoTaskMemFree(path);
            return result;
        }
    }

    std::wstring PackageLocalState()
    {
        UINT32 length = 0;
        if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER) return {};
        std::wstring family(length, L'\0');
        if (GetCurrentPackageFamilyName(&length, family.data()) != ERROR_SUCCESS) return {};
        family.resize(length ? length - 1 : 0);

        auto local = KnownFolder(FOLDERID_LocalAppData);
        return local.empty() ? std::wstring() : local + L"\\Packages\\" + family + L"\\LocalState";
    }

    std::wstring DataOverride()
    {
        wchar_t folder[MAX_PATH]{};
        auto length = GetEnvironmentVariableW(L"MULTIVY_DATA", folder, MAX_PATH);
        return length > 0 && length < MAX_PATH ? std::wstring(folder, length) : std::wstring();
    }

    std::wstring DataDirectory()
    {
        if (auto data = DataOverride(); !data.empty()) return data;
        if (auto packaged = PackageLocalState(); !packaged.empty()) return packaged;
        return KnownFolder(FOLDERID_LocalAppData) + L"\\Multivy";
    }
}
