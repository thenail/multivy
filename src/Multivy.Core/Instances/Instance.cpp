#include "pch.h"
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

        std::wstring Lower(std::wstring text)
        {
            for (auto& c : text) c = static_cast<wchar_t>(std::towlower(c));
            return text;
        }

        std::wstring FileName(std::wstring const& path)
        {
            auto slash = path.find_last_of(L"\\/");
            return slash == std::wstring::npos ? path : path.substr(slash + 1);
        }

        std::optional<std::string> ReadAllBytes(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return std::nullopt;
            LARGE_INTEGER size{};
            std::optional<std::string> result;
            if (GetFileSizeEx(file, &size) && size.QuadPart < 16 * 1024 * 1024)
            {
                std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
                DWORD read = 0;
                if (ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) &&
                    read == bytes.size())
                    result = std::move(bytes);
            }
            CloseHandle(file);
            return result;
        }
    }

    // ------------------------------------------------------------ JSON

    Json::Value Pin::ToJson() const
    {
        auto o = Json::Value::MakeObject();
        o.Set(L"name", Name);
        o.Set(L"path", Path);
        if (!Arguments.empty()) o.Set(L"arguments", Arguments);
        if (!WorkingDirectory.empty()) o.Set(L"workingDirectory", WorkingDirectory);
        if (!Shortcut.empty()) o.Set(L"shortcut", Shortcut);
        if (!AppId.empty()) o.Set(L"appId", AppId);
        return o;
    }

    Pin Pin::FromJson(Json::Value const& value)
    {
        return { StringOf(value, L"name"), StringOf(value, L"path"), StringOf(value, L"arguments"),
                 StringOf(value, L"workingDirectory"), StringOf(value, L"shortcut"), StringOf(value, L"appId") };
    }

    Json::Value Opened::ToJson() const
    {
        auto o = Json::Value::MakeObject();
        o.Set(L"pin", Pin);
        if (!Target.empty()) o.Set(L"target", Target);
        o.Set(L"process", static_cast<double>(Process));
        // A FILETIME is past what a JSON number holds exactly.
        o.Set(L"started", std::to_wstring(Started));
        if (!Program.empty()) o.Set(L"program", Program);
        if (Placed)
        {
            auto place = Json::Value::MakeObject();
            place.Set(L"fills", Fills);
            place.Set(L"left", Place.Left);
            place.Set(L"top", Place.Top);
            place.Set(L"right", Place.Right);
            place.Set(L"bottom", Place.Bottom);
            o.Set(L"place", place);
        }
        return o;
    }

    Opened Opened::FromJson(Json::Value const& value)
    {
        Opened opened;
        opened.Pin = StringOf(value, L"pin");
        opened.Target = StringOf(value, L"target");
        if (auto process = value.Find(L"process")) opened.Process = static_cast<uint32_t>(process->AsNumber().value_or(0));
        opened.Started = _wcstoui64(StringOf(value, L"started").c_str(), nullptr, 10);
        opened.Program = StringOf(value, L"program");
        if (auto place = value.Find(L"place"); place && place->GetKind() == Json::Value::Kind::Object)
        {
            auto number = [&](wchar_t const* name)
            {
                auto v = place->Find(name);
                return v ? v->AsInt().value_or(0) : 0;
            };
            opened.Placed = true;
            if (auto fills = place->Find(L"fills")) opened.Fills = fills->AsBool().value_or(false);
            opened.Place = { number(L"left"), number(L"top"), number(L"right"), number(L"bottom") };
        }
        return opened;
    }

    bool Opened::SameAs(Opened const& other) const
    {
        return Lower(Pin) == Lower(other.Pin) && Lower(Target) == Lower(other.Target);
    }

    Json::Value Instance::ToJson() const
    {
        auto o = Json::Value::MakeObject();
        o.Set(L"id", Id);
        o.Set(L"name", Name);
        o.Set(L"color", Color);
        o.Set(L"folder", Folder);
        o.Set(L"slot", Slot);
        if (Paused) o.Set(L"paused", true);
        if (RestartAfterReboot) o.Set(L"restartAfterReboot", true);
        if (WasRunning) o.Set(L"wasRunning", true);
        auto pins = Json::Value::MakeArray();
        for (auto const& pin : Taskbar) pins.Append(pin.ToJson());
        o.Set(L"taskbar", pins);
        auto reopen = Json::Value::MakeArray();
        for (auto const& opened : Reopen) reopen.Append(opened.ToJson());
        o.Set(L"reopen", reopen);
        return o;
    }

    Instance Instance::FromJson(Json::Value const& value)
    {
        Instance instance;
        instance.Id = StringOf(value, L"id");
        instance.Name = StringOf(value, L"name");
        instance.Color = StringOf(value, L"color");
        instance.Folder = StringOf(value, L"folder");
        if (auto slot = value.Find(L"slot")) instance.Slot = std::max(0, slot->AsInt().value_or(0));
        if (auto paused = value.Find(L"paused")) instance.Paused = paused->AsBool().value_or(false);
        if (auto restart = value.Find(L"restartAfterReboot")) instance.RestartAfterReboot = restart->AsBool().value_or(false);
        if (auto was = value.Find(L"wasRunning")) instance.WasRunning = was->AsBool().value_or(false);
        if (auto pins = value.Find(L"taskbar"))
            for (auto const& pin : pins->Items()) instance.Taskbar.push_back(Pin::FromJson(pin));
        if (auto reopen = value.Find(L"reopen"))
            for (auto const& opened : reopen->Items())
            {
                auto entry = Opened::FromJson(opened);
                if (!entry.Pin.empty()) instance.Reopen.push_back(std::move(entry));
            }
        return instance;
    }

    Json::Value InstanceList::ToJson() const
    {
        auto list = Json::Value::MakeArray();
        for (auto const& instance : Items) list.Append(instance.ToJson());
        auto root = Json::Value::MakeObject();
        root.Set(L"instances", list);
        return root;
    }

    InstanceList InstanceList::FromJson(Json::Value const& value)
    {
        InstanceList list;
        if (auto items = value.Find(L"instances"))
            for (auto const& item : items->Items())
            {
                auto instance = Instance::FromJson(item);
                if (!instance.Id.empty() && !list.Find(instance.Id)) list.Items.push_back(std::move(instance));
            }
        return list;
    }

    InstanceList InstanceList::Load(std::wstring const& path)
    {
        auto bytes = ReadAllBytes(path);
        if (!bytes) return {};
        auto root = Json::Parse(Json::FromUtf8(*bytes));
        if (!root || root->GetKind() != Json::Value::Kind::Object) return {};
        return FromJson(*root);
    }

    bool InstanceList::Save(std::wstring const& path) const
    {
        auto directory = path.substr(0, path.find_last_of(L'\\'));
        SHCreateDirectoryExW(nullptr, directory.c_str(), nullptr);

        // Written aside and moved over, so a crash mid-write leaves the old file.
        auto temp = path + L".tmp";
        auto bytes = Json::ToUtf8(Json::Write(ToJson()));
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                  written == bytes.size();
        CloseHandle(file);
        ok = ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!ok) DeleteFileW(temp.c_str());
        return ok;
    }

    // ------------------------------------------------------------ the list

    Instance const* InstanceList::Find(std::wstring const& id) const
    {
        auto found = std::find_if(Items.begin(), Items.end(), [&](auto const& i) { return i.Id == id; });
        return found == Items.end() ? nullptr : &*found;
    }

    Instance* InstanceList::Find(std::wstring const& id)
    {
        auto found = std::find_if(Items.begin(), Items.end(), [&](auto const& i) { return i.Id == id; });
        return found == Items.end() ? nullptr : &*found;
    }

    Instance& InstanceList::Add(std::wstring const& name, std::wstring const& folder, std::vector<Pin> taskbar)
    {
        Instance instance;

        // Ids are never reused, even after a delete: a job or a folder left
        // behind by an old one must not be mistaken for a new one's.
        int highest = 0;
        for (auto const& i : Items)
            if (i.Id.size() > 1 && i.Id[0] == L'i') highest = std::max(highest, _wtoi(i.Id.c_str() + 1));
        instance.Id = L"i" + std::to_wstring(highest + 1);

        // The lowest slot no instance has.
        std::set<int> used;
        for (auto const& i : Items) used.insert(i.Slot);
        while (used.contains(instance.Slot)) ++instance.Slot;

        // The colour used least so far, the earliest of those in the palette.
        auto const& palette = Palette();
        size_t best = 0, fewest = SIZE_MAX;
        for (size_t c = 0; c < palette.size(); ++c)
        {
            size_t count = std::count_if(Items.begin(), Items.end(), [&](auto const& i) { return i.Color == palette[c]; });
            if (count < fewest) { fewest = count; best = c; }
        }
        instance.Color = palette[best];

        instance.Name = Trimmed(name);
        instance.Folder = Trimmed(folder);
        instance.Taskbar = std::move(taskbar);
        Items.push_back(std::move(instance));
        return Items.back();
    }

    bool InstanceList::Remove(std::wstring const& id)
    {
        auto before = Items.size();
        std::erase_if(Items, [&](auto const& i) { return i.Id == id; });
        return Items.size() != before;
    }

    // ------------------------------------------------------------ what to reopen

    void Remember(Instance& instance, Opened opened, std::function<bool(Opened const&)> const& alive)
    {
        auto found = std::find_if(instance.Reopen.begin(), instance.Reopen.end(),
                                  [&](Opened const& o) { return o.SameAs(opened); });
        if (found == instance.Reopen.end())
            instance.Reopen.push_back(std::move(opened));
        else if (!alive(*found))
        {
            // Reopened: the place it had is kept for its window.
            if (!opened.Placed)
            {
                opened.Placed = found->Placed;
                opened.Fills = found->Fills;
                opened.Place = found->Place;
            }
            *found = std::move(opened);
        }
    }

    std::optional<Layout::Rect> RestoredFrame(Opened const& opened, Layout::Rect const& area)
    {
        if (!opened.Placed) return std::nullopt;
        if (opened.Fills) return area;
        auto frame = opened.Place.Offset(area.Left, area.Top);
        return Layout::FitInside(frame, area).value_or(frame);
    }

    bool Forget(Instance& instance, std::function<bool(Opened const&)> const& alive)
    {
        return std::erase_if(instance.Reopen, [&](Opened const& o) { return !alive(o); }) > 0;
    }

    std::wstring ReopenText(Instance const& instance)
    {
        std::wstring text;
        for (auto const& opened : instance.Reopen)
        {
            if (!text.empty()) text += L", ";
            text += opened.Pin;
            if (!opened.Target.empty()) text += L" (" + FileName(opened.Target) + L")";
        }
        return text;
    }

    // ------------------------------------------------------------ names and colours

    std::vector<std::wstring> const& Palette()
    {
        static std::vector<std::wstring> const colors{ L"#0078D4", L"#E3008C", L"#10893E", L"#CA5010",
                                                       L"#8764B8", L"#00B7C3", L"#C239B3", L"#986F0B" };
        return colors;
    }

    std::wstring Trimmed(std::wstring const& text)
    {
        auto first = text.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) return {};
        auto last = text.find_last_not_of(L" \t\r\n");
        return text.substr(first, last - first + 1);
    }

    std::optional<std::wstring> NameProblem(std::vector<Instance> const& instances, std::wstring const& name,
                                            std::wstring const& except)
    {
        auto trimmed = Trimmed(name);
        if (trimmed.empty()) return L"Give the instance a name.";
        if (trimmed.size() > 40) return L"Keep the name to 40 characters.";
        for (auto const& i : instances)
            if (i.Id != except && Lower(i.Name) == Lower(trimmed))
                return L"There is already an instance called " + i.Name + L".";
        return std::nullopt;
    }

    // ------------------------------------------------------------ launching

    std::wstring QuoteArgument(std::wstring const& argument)
    {
        if (!argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos) return argument;

        std::wstring quoted = L"\"";
        size_t backslashes = 0;
        for (wchar_t c : argument)
        {
            if (c == L'\\')
            {
                ++backslashes;
                continue;
            }
            if (c == L'"')
                quoted.append(backslashes * 2 + 1, L'\\');
            else
                quoted.append(backslashes, L'\\');
            backslashes = 0;
            quoted.push_back(c);
        }
        quoted.append(backslashes * 2, L'\\');
        quoted.push_back(L'"');
        return quoted;
    }

    std::wstring InstanceDirectory(Instance const& instance, std::wstring const& dataDirectory)
    {
        return dataDirectory + L"\\instances\\" + instance.Id;
    }

    App AppOf(Pin const& pin)
    {
        auto file = Lower(FileName(pin.Path));
        if (pin.AppId == L"Microsoft.Windows.Explorer") return App::Folders;
        if (file == L"unity hub.exe" || pin.AppId == L"com.unity3d.unityhub") return App::Unity;
        if (file == L"code.exe" || file == L"code - insiders.exe") return App::VsCode;
        if (pin.Path.empty()) return pin.AppId.find(L'!') != std::wstring::npos ? App::Packaged : App::None;
        static wchar_t const* const browsers[] = { L"chrome.exe", L"msedge.exe", L"brave.exe", L"vivaldi.exe", L"chromium.exe" };
        if (std::any_of(std::begin(browsers), std::end(browsers), [&](wchar_t const* b) { return file == b; }))
            return App::Browser;
        if (file == L"firefox.exe") return App::Firefox;
        return App::Program;
    }

    Pin Normalized(Pin pin)
    {
        if (AppOf(pin) == App::Unity) pin.Name = L"Unity";
        return pin;
    }

    namespace
    {
        /// instances\<id>\apps\<program's name>: a profile of the instance's own.
        std::wstring AppProfile(Pin const& pin, Instance const& instance, LaunchContext const& context)
        {
            auto name = FileName(pin.Path);
            auto dot = name.find_last_of(L'.');
            if (dot != std::wstring::npos) name.resize(dot);
            return InstanceDirectory(instance, context.DataDirectory) + L"\\apps\\" + Lower(name);
        }
    }

    std::optional<Launch> LaunchFor(Pin const& pin, Instance const& instance, LaunchContext const& context,
                                    std::wstring const& target)
    {
        Launch launch;
        switch (AppOf(pin))
        {
        case App::None:
            return std::nullopt;

        case App::VsCode:
            // The instance's own profile, and the folder in a window of its own.
            launch.Target = target.empty() ? instance.Folder : target;
            launch.CommandLine = QuoteArgument(pin.Path) + L" --user-data-dir " +
                                 QuoteArgument(InstanceDirectory(instance, context.DataDirectory) + L"\\vscode");
            if (!launch.Target.empty()) launch.CommandLine += L" --new-window " + QuoteArgument(launch.Target);
            launch.WorkingDirectory = pin.WorkingDirectory;
            break;

        case App::Unity:
            // Not Hub: the editor itself, for the project, with the
            // instance's bridge ports. It starts Hub for its licence if Hub
            // isn't running (spike 2).
            if (target.empty() || context.UnityEditor.empty()) return std::nullopt;
            launch.Target = target;
            launch.CommandLine = QuoteArgument(context.UnityEditor) + L" -projectPath " + QuoteArgument(target) +
                                 L" -multivy-editor-port " + std::to_wstring(instance.EditorPort()) +
                                 L" -multivy-port " + std::to_wstring(instance.RuntimePort()) +
                                 L" -multivy-sound -multivy-fps -1";
            launch.WorkingDirectory = target;
            break;

        case App::Folders:
            if (context.Multivy.empty()) return std::nullopt;
            launch.Target = !target.empty() ? target : !instance.Folder.empty() ? instance.Folder : context.Home;
            launch.CommandLine = QuoteArgument(context.Multivy) + L" " + QuoteArgument(L"--folder=" + launch.Target);
            launch.WorkingDirectory = launch.Target;
            break;

        case App::Packaged:
            launch.AppUserModelId = pin.AppId;
            break;

        case App::Browser:
            launch.Profile = AppProfile(pin, instance, context);
            launch.CommandLine = QuoteArgument(pin.Path) + L" " + QuoteArgument(L"--user-data-dir=" + launch.Profile) +
                                 L" --no-first-run --no-default-browser-check";
            if (context.Reopening) launch.CommandLine += L" --restore-last-session";
            if (!pin.Arguments.empty()) launch.CommandLine += L" " + pin.Arguments;
            launch.WorkingDirectory = pin.WorkingDirectory;
            break;

        case App::Firefox:
            launch.Profile = AppProfile(pin, instance, context);
            launch.CommandLine = QuoteArgument(pin.Path) + L" -profile " + QuoteArgument(launch.Profile) + L" -no-remote";
            if (!pin.Arguments.empty()) launch.CommandLine += L" " + pin.Arguments;
            launch.WorkingDirectory = pin.WorkingDirectory;
            break;

        case App::Program:
            launch.CommandLine = QuoteArgument(pin.Path);
            if (context.Electron)
            {
                launch.Profile = AppProfile(pin, instance, context);
                launch.CommandLine += L" " + QuoteArgument(L"--user-data-dir=" + launch.Profile);
            }
            if (!pin.Arguments.empty()) launch.CommandLine += L" " + pin.Arguments;
            if (context.Console && !context.ConsoleHost.empty())
                launch.CommandLine = QuoteArgument(context.ConsoleHost) + L" " + launch.CommandLine;
            launch.WorkingDirectory = pin.WorkingDirectory;
            break;
        }

        if (launch.WorkingDirectory.empty()) launch.WorkingDirectory = instance.Folder;
        return launch;
    }

    std::wstring VsCodeUserDirectory(std::wstring const& codeExe, std::wstring const& appData)
    {
        auto file = Lower(FileName(codeExe));
        if (file == L"code.exe") return appData + L"\\Code\\User";
        if (file == L"code - insiders.exe") return appData + L"\\Code - Insiders\\User";
        return {};
    }
}
