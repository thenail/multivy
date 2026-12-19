#include "pch.h"
#include "Settings.h"

namespace Multivy::Core
{
    Json::Value AppSettings::ToJson() const
    {
        auto o = Json::Value::MakeObject();
        o.Set(L"mcp", Mcp.ToJson());
        return o;
    }

    AppSettings AppSettings::FromJson(Json::Value const& value)
    {
        AppSettings settings;
        if (auto mcp = value.Find(L"mcp")) settings.Mcp = Mcp::Permissions::FromJson(*mcp);
        return settings;
    }

    AppSettings AppSettings::Load(std::wstring const& path)
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return {};
        std::string bytes;
        LARGE_INTEGER size{};
        if (GetFileSizeEx(file, &size) && size.QuadPart < 1024 * 1024)
        {
            bytes.resize(static_cast<size_t>(size.QuadPart));
            DWORD read = 0;
            if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) bytes.clear();
            bytes.resize(read);
        }
        CloseHandle(file);
        auto root = Json::Parse(Json::FromUtf8(bytes));
        return root && root->GetKind() == Json::Value::Kind::Object ? FromJson(*root) : AppSettings{};
    }

    bool AppSettings::Save(std::wstring const& path) const
    {
        auto temp = path + L".tmp";
        auto bytes = Json::ToUtf8(Json::Write(ToJson()));
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
        CloseHandle(file);
        ok = ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!ok) DeleteFileW(temp.c_str());
        return ok;
    }
}
