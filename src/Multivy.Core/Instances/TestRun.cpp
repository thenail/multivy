#include "pch.h"
#include "Instances/TestRun.h"
#include "Instances/Instance.h"

#include <ShlObj.h>

namespace Multivy::Core::Instances
{
    namespace
    {
        std::wstring StringOf(Json::Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsString().value_or(L"") : L"";
        }

        double NumberOf(Json::Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(0) : 0;
        }

        std::wstring Lower(std::wstring text)
        {
            for (auto& c : text) c = static_cast<wchar_t>(towlower(c));
            return text;
        }

        wchar_t const* KindName(TestRun::Kind kind)
        {
            switch (kind)
            {
            case TestRun::Kind::Player: return L"player";
            case TestRun::Kind::Packaged: return L"packaged";
            default: return L"program";
            }
        }

        /// The arguments mention this switch already (-multivy, not -multivy-port).
        bool HasSwitch(std::wstring const& arguments, std::wstring const& name)
        {
            auto text = L" " + Lower(arguments) + L" ";
            return text.find(L" " + name + L" ") != std::wstring::npos;
        }
    }

    Json::Value TestRun::ToJson() const
    {
        auto o = Json::Value::MakeObject();
        o.Set(L"id", Id);
        if (!Request.empty()) o.Set(L"request", Request);
        o.Set(L"name", Name);
        o.Set(L"path", Path);
        if (!Arguments.empty()) o.Set(L"arguments", Arguments);
        o.Set(L"kind", KindName(What));
        o.Set(L"process", static_cast<double>(Process));
        o.Set(L"started", std::to_wstring(Started));
        if (Port) o.Set(L"port", Port);
        if (!Error.empty()) o.Set(L"error", Error);
        if (Ended)
        {
            o.Set(L"ended", true);
            o.Set(L"exitCode", static_cast<double>(ExitCode));
        }
        return o;
    }

    TestRun TestRun::FromJson(Json::Value const& value)
    {
        TestRun run;
        run.Id = StringOf(value, L"id");
        run.Request = StringOf(value, L"request");
        run.Name = StringOf(value, L"name");
        run.Path = StringOf(value, L"path");
        run.Arguments = StringOf(value, L"arguments");
        auto kind = StringOf(value, L"kind");
        run.What = kind == L"player" ? Kind::Player : kind == L"packaged" ? Kind::Packaged : Kind::Program;
        run.Process = static_cast<uint32_t>(NumberOf(value, L"process"));
        run.Started = _wcstoui64(StringOf(value, L"started").c_str(), nullptr, 10);
        run.Port = static_cast<int>(NumberOf(value, L"port"));
        run.Error = StringOf(value, L"error");
        if (auto ended = value.Find(L"ended")) run.Ended = ended->AsBool().value_or(false);
        run.ExitCode = static_cast<uint32_t>(NumberOf(value, L"exitCode"));
        return run;
    }

    TestRuns TestRuns::Load(std::wstring const& path)
    {
        TestRuns runs;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return runs;
        LARGE_INTEGER size{};
        GetFileSizeEx(file, &size);
        std::string bytes(static_cast<size_t>(std::min<LONGLONG>(size.QuadPart, 4 * 1024 * 1024)), '\0');
        DWORD read = 0;
        ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
        CloseHandle(file);
        bytes.resize(read);
        auto root = Json::Parse(Json::FromUtf8(bytes));
        if (!root) return runs;
        if (auto list = root->Find(L"runs"))
            for (auto const& item : list->Items())
                if (item.GetKind() == Json::Value::Kind::Object) runs.Items.push_back(TestRun::FromJson(item));
        return runs;
    }

    bool TestRuns::Save(std::wstring const& path) const
    {
        auto directory = path.substr(0, path.find_last_of(L'\\'));
        SHCreateDirectoryExW(nullptr, directory.c_str(), nullptr);
        auto list = Json::Value::MakeArray();
        for (auto const& run : Items) list.Append(run.ToJson());
        auto root = Json::Value::MakeObject();
        root.Set(L"runs", list);

        // Written aside and moved over: a reader never sees half a file.
        auto temp = path + L".tmp";
        auto bytes = Json::ToUtf8(Json::Write(root));
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
        CloseHandle(file);
        ok = ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (!ok) DeleteFileW(temp.c_str());
        return ok;
    }

    TestRun const* TestRuns::Find(std::wstring const& id) const
    {
        auto found = std::find_if(Items.begin(), Items.end(), [&](auto const& r) { return r.Id == id; });
        return found == Items.end() ? nullptr : &*found;
    }

    TestRun* TestRuns::Find(std::wstring const& id)
    {
        auto found = std::find_if(Items.begin(), Items.end(), [&](auto const& r) { return r.Id == id; });
        return found == Items.end() ? nullptr : &*found;
    }

    TestRun const* TestRuns::ForRequest(std::wstring const& request) const
    {
        if (request.empty()) return nullptr;
        auto found = std::find_if(Items.begin(), Items.end(), [&](auto const& r) { return r.Request == request; });
        return found == Items.end() ? nullptr : &*found;
    }

    std::wstring TestRuns::NextId() const
    {
        int highest = 0;
        for (auto const& run : Items)
            if (run.Id.size() > 1 && run.Id[0] == L't') highest = std::max(highest, _wtoi(run.Id.c_str() + 1));
        return L"t" + std::to_wstring(highest + 1);
    }

    int TestRuns::FreePort(int base) const
    {
        for (int port = base;; ++port)
            if (std::none_of(Items.begin(), Items.end(), [&](auto const& r) { return r.Port == port && !r.Ended && r.Error.empty(); }))
                return port;
    }

    void TestRuns::DropEnded(size_t keep)
    {
        size_t ended = std::count_if(Items.begin(), Items.end(), [](auto const& r) { return r.Ended || !r.Error.empty(); });
        for (auto i = Items.begin(); i != Items.end() && ended > keep;)
        {
            if (i->Ended || !i->Error.empty())
            {
                i = Items.erase(i);
                --ended;
            }
            else
                ++i;
        }
    }

    std::wstring TestCommandLine(TestRun const& run)
    {
        auto command = QuoteArgument(run.Path);
        if (!run.Arguments.empty()) command += L" " + run.Arguments;
        if (run.What == TestRun::Kind::Player)
        {
            // The port before -multivy: bridges before 0.2.1 took the first
            // of the two they met, and -multivy alone means the default port.
            if (!HasSwitch(run.Arguments, L"-multivy-port") && run.Port) command += L" -multivy-port " + std::to_wstring(run.Port);
            if (!HasSwitch(run.Arguments, L"-multivy")) command += L" -multivy";
            if (!HasSwitch(run.Arguments, L"-screen-fullscreen")) command += L" -screen-fullscreen 0";
        }
        return command;
    }

    std::wstring TestDesktopName(std::wstring const& realm, std::wstring const& instanceId)
    {
        return L"Multivy." + realm + instanceId + L".Test";
    }

    std::wstring TestRunsPath(std::wstring const& dataDirectory, std::wstring const& instanceId)
    {
        return dataDirectory + L"\\instances\\" + instanceId + L"\\tests.json";
    }
}
