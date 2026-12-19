#include "pch.h"
#include "Mcp/McpProcess.h"
#include "CommandLine.h"
#include "Mcp/Tools.h"
#include "Native/Shell.h"
#include "Paths.h"
#include "Settings.h"
#include "Trace.h"

namespace Multivy::McpProcess
{
    namespace
    {
        using Core::Json::Value;

        void WriteLine(std::string const& line)
        {
            HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
            std::string text = line + "\n";
            DWORD written = 0;
            WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
            FlushFileBuffers(out);
        }

        std::wstring Lower(std::wstring text)
        {
            for (auto& c : text) c = static_cast<wchar_t>(towlower(c));
            return text;
        }

        /// The instance this process is in: one of its jobs holds it.
        std::optional<Core::Instances::Instance> OwnInstance(Core::Instances::InstanceList const& list)
        {
            if (auto named = CommandLine::Value(L"--instance"))
            {
                for (auto const& i : list.Items)
                    if (Lower(i.Name) == Lower(*named) || i.Id == *named) return i;
                return std::nullopt;
            }
            for (auto const& instance : list.Items)
            {
                auto key = Native::Shell::Realm() + instance.Id;
                for (int n = 0; n <= 64; ++n)
                {
                    auto name = L"Local\\Multivy.Instance." + key + (n ? L"." + std::to_wstring(n) : L"");
                    HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, name.c_str());
                    if (!job)
                    {
                        if (n > 0) break;
                        continue;
                    }
                    BOOL inside = FALSE;
                    IsProcessInJob(GetCurrentProcess(), job, &inside);
                    CloseHandle(job);
                    if (inside) return instance;
                }
            }
            return std::nullopt;
        }

        std::string IsoNow()
        {
            SYSTEMTIME now{};
            GetSystemTime(&now);
            char text[32];
            sprintf_s(text, "%04u-%02u-%02uT%02u:%02u:%02uZ", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
            return text;
        }

        /// mcp-activity.jsonl: one line per tool call, the latest 500 kept
        /// (Settings > AI shows them).
        class Activity
        {
        public:
            explicit Activity(std::wstring path) : m_path(std::move(path)) { Trim(); }

            void Add(std::wstring const& instance, std::wstring const& tool, Value const& args, bool failed, unsigned ms)
            {
                auto entry = Value::MakeObject();
                entry.Set(L"at", Core::Json::FromUtf8(IsoNow()));
                entry.Set(L"instance", instance);
                entry.Set(L"tool", tool);
                auto text = Core::Json::WriteCompact(args);
                entry.Set(L"args", text.size() > 300 ? text.substr(0, 300) + L"…" : text);
                entry.Set(L"ok", !failed);
                entry.Set(L"ms", static_cast<double>(ms));
                auto line = Core::Json::ToUtf8(Core::Json::WriteCompact(entry)) + "\n";
                HANDLE file = CreateFileW(m_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                          OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE) return;
                DWORD written = 0;
                WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
                CloseHandle(file);
            }

        private:
            void Trim()
            {
                HANDLE file = CreateFileW(m_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE) return;
                LARGE_INTEGER size{};
                GetFileSizeEx(file, &size);
                std::string text(static_cast<size_t>(std::min<LONGLONG>(size.QuadPart, 8 * 1024 * 1024)), '\0');
                DWORD read = 0;
                ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
                CloseHandle(file);
                text.resize(read);
                size_t lines = std::count(text.begin(), text.end(), '\n');
                if (lines <= 600) return;
                size_t at = 0;
                for (size_t skip = lines - 500; skip > 0; --skip) at = text.find('\n', at) + 1;
                file = CreateFileW(m_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE) return;
                DWORD written = 0;
                WriteFile(file, text.data() + at, static_cast<DWORD>(text.size() - at), &written, nullptr);
                CloseHandle(file);
            }

            std::wstring m_path;
        };
    }

    int Run()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto data = Core::Paths::DataDirectory();
        auto list = Core::Instances::InstanceList::Load(data + L"\\instances.json");
        auto instance = OwnInstance(list);
        Trace::Log(L"mcp: started by a client" + (instance ? L", in " + instance->Id + L" (" + instance->Name + L")"
                                                           : std::wstring(L", in no instance")));

        Mcp::Tools tools(instance.value_or(Core::Instances::Instance{}), data);
        Core::Mcp::Server server([&](std::wstring const& name, Value const& args) { return tools.Call(name, args); },
                                 [data] { return Core::AppSettings::Load(data + L"\\settings.json").Mcp; },
                                 Native::Shell::Version(), instance ? instance->Name : std::wstring());
        tools.ClientName = [&server] { return server.ClientName(); };
        Activity activity(data + L"\\mcp-activity.jsonl");
        auto id = instance ? instance->Id : std::wstring();
        server.Called = [&](std::wstring const& tool, Value const& args, bool failed, unsigned ms)
        {
            activity.Add(id, tool, args, failed, ms);
        };

        // A line at a time: one request, one answer.
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        std::string pending;
        char buffer[65536];
        DWORD read = 0;
        while (ReadFile(in, buffer, sizeof(buffer), &read, nullptr) && read > 0)
        {
            pending.append(buffer, read);
            size_t end;
            while ((end = pending.find('\n')) != std::string::npos)
            {
                auto line = pending.substr(0, end);
                pending.erase(0, end + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (auto answer = server.Handle(line)) WriteLine(*answer);
            }
        }
        Trace::Log(L"mcp: the client went away");
        CoUninitialize();
        return 0;
    }
}
