#include "pch.h"
#include "Mcp/Tools.h"
#include "Link.h"
#include "Native/Shell.h"
#include "Native/Programs.h"
#include "Native/TestDesktop.h"
#include "Native/Uia.h"
#include "Native/Windows.h"
#include "Paths.h"
#include "Settings.h"
#include "Trace.h"

#include <condition_variable>
#include <UIAutomation.h>
#include <wincodec.h>
#include <wincrypt.h>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "ws2_32.lib")

namespace Multivy::Mcp
{
    using Core::Json::Value;
    using Core::Mcp::ToolResult;
    namespace W = Native::Windows;

    namespace
    {
        [[noreturn]] void Fail(std::wstring const& message)
        {
            throw ToolResult::Text(message, true);
        }

        std::wstring Text(Value const& v, wchar_t const* name)
        {
            auto f = v.Find(name);
            if (!f) return {};
            if (auto s = f->AsString()) return *s;
            if (auto n = f->AsNumber()) return std::to_wstring(static_cast<long long>(*n));
            return {};
        }

        std::optional<double> Number(Value const& v, wchar_t const* name)
        {
            auto f = v.Find(name);
            if (!f) return std::nullopt;
            if (auto n = f->AsNumber()) return *n;
            if (auto s = f->AsString(); s && !s->empty()) return _wtof(s->c_str());
            return std::nullopt;
        }

        bool Flag(Value const& v, wchar_t const* name)
        {
            auto f = v.Find(name);
            if (!f) return false;
            if (auto b = f->AsBool()) return *b;
            return f->AsString().value_or(L"") == L"true";
        }

        std::wstring Lower(std::wstring text)
        {
            for (auto& c : text) c = static_cast<wchar_t>(towlower(c));
            return text;
        }

        std::wstring FileName(std::wstring const& path)
        {
            return path.substr(path.find_last_of(L"\\/") + 1);
        }

        std::wstring Base64(BYTE const* data, DWORD size)
        {
            DWORD length = 0;
            CryptBinaryToStringW(data, size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &length);
            std::wstring text(length, L'\0');
            CryptBinaryToStringW(data, size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, text.data(), &length);
            text.resize(length);
            return text;
        }

        // ------------------------------------------------------------ pictures

        /// A window's own picture (PrintWindow, so also when it is covered),
        /// as a PNG in base64, scaled down to maxWidth.
        std::wstring WindowPng(HWND hwnd, int maxWidth, int& width, int& height)
        {
            // In the window's own DPI mode: an app Windows scales up reports
            // a size it doesn't draw at.
            struct Dpi
            {
                DPI_AWARENESS_CONTEXT Previous;
                ~Dpi() { SetThreadDpiAwarenessContext(Previous); }
            } dpi{ SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(hwnd)) };
            RECT r{};
            GetWindowRect(hwnd, &r);
            int w = r.right - r.left, h = r.bottom - r.top;
            if (w <= 0 || h <= 0) return {};

            BITMAPINFO info{};
            info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
            void* bits = nullptr;
            HDC screen = GetDC(nullptr);
            HDC memory = CreateCompatibleDC(screen);
            HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            auto old = SelectObject(memory, dib);
            PrintWindow(hwnd, memory, PW_RENDERFULLCONTENT);
            GdiFlush();
            // PrintWindow leaves the alpha empty.
            auto pixels = static_cast<BYTE*>(bits);
            for (int i = 0; i < w * h; ++i) pixels[i * 4 + 3] = 255;

            std::wstring png;
            winrt::com_ptr<IWICImagingFactory> factory;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()))))
            {
                winrt::com_ptr<IWICBitmap> bitmap;
                winrt::com_ptr<IWICBitmapSource> source;
                factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA, w * 4, w * h * 4, pixels, bitmap.put());
                source = bitmap;
                width = w;
                height = h;
                if (bitmap && maxWidth > 0 && w > maxWidth)
                {
                    winrt::com_ptr<IWICBitmapScaler> scaler;
                    factory->CreateBitmapScaler(scaler.put());
                    height = static_cast<int>(static_cast<long long>(h) * maxWidth / w);
                    width = maxWidth;
                    scaler->Initialize(bitmap.get(), width, height, WICBitmapInterpolationModeFant);
                    source = scaler;
                }
                winrt::com_ptr<IStream> stream;
                winrt::com_ptr<IWICBitmapEncoder> encoder;
                winrt::com_ptr<IWICBitmapFrameEncode> frame;
                winrt::com_ptr<IPropertyBag2> properties;
                if (source && SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, stream.put())) &&
                    SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) &&
                    SUCCEEDED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(encoder->CreateNewFrame(frame.put(), properties.put())) &&
                    SUCCEEDED(frame->Initialize(properties.get())))
                {
                    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
                    frame->SetSize(width, height);
                    frame->SetPixelFormat(&format);
                    if (SUCCEEDED(frame->WriteSource(source.get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
                        SUCCEEDED(encoder->Commit()))
                    {
                        HGLOBAL global = nullptr;
                        GetHGlobalFromStream(stream.get(), &global);
                        STATSTG stat{};
                        stream->Stat(&stat, STATFLAG_NONAME);
                        if (auto data = static_cast<BYTE*>(GlobalLock(global)))
                        {
                            png = Base64(data, static_cast<DWORD>(stat.cbSize.QuadPart));
                            GlobalUnlock(global);
                        }
                    }
                }
            }
            SelectObject(memory, old);
            DeleteObject(dib);
            DeleteDC(memory);
            ReleaseDC(nullptr, screen);
            return png;
        }

        std::wstring FilePng(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) return {};
            LARGE_INTEGER size{};
            GetFileSizeEx(file, &size);
            std::vector<BYTE> bytes(static_cast<size_t>(size.QuadPart));
            DWORD read = 0;
            ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
            CloseHandle(file);
            return Base64(bytes.data(), read);
        }

        // ------------------------------------------------------------ UI Automation

        std::wstring Bstr(BSTR text)
        {
            std::wstring result = text ? std::wstring(text, SysStringLen(text)) : std::wstring();
            SysFreeString(text);
            return result;
        }

        bool Available(IUIAutomationElement* element, PROPERTYID property)
        {
            VARIANT v{};
            bool yes = SUCCEEDED(element->GetCurrentPropertyValue(property, &v)) && v.vt == VT_BOOL && v.boolVal;
            VariantClear(&v);
            return yes;
        }

        std::wstring OneLine(std::wstring text, size_t max)
        {
            for (auto& c : text)
                if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
            if (text.size() > max) text = text.substr(0, max) + L"…";
            return text;
        }

        /// Runs an action on an element on a thread of its own: a button that
        /// opens a modal dialog doesn't return until the dialog closes, and
        /// that mustn't hold the server. True when it finished in time.
        bool RunBriefly(std::function<HRESULT()> action, HRESULT& result, DWORD wait = 5000, HDESK desktop = nullptr)
        {
            struct Shared
            {
                std::mutex Lock;
                std::condition_variable Done;
                bool Finished{ false };
                HRESULT Result{ S_OK };
            };
            auto shared = std::make_shared<Shared>();
            std::thread([shared, action, desktop]
            {
                if (desktop) Native::TestDesktop::Enter(desktop);
                CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                auto hr = action();
                CoUninitialize();
                std::lock_guard guard(shared->Lock);
                shared->Finished = true;
                shared->Result = hr;
                shared->Done.notify_all();
            }).detach();
            std::unique_lock lock(shared->Lock);
            bool finished = shared->Done.wait_for(lock, std::chrono::milliseconds(wait), [&] { return shared->Finished; });
            result = shared->Result;
            return finished;
        }

        // ------------------------------------------------------------ the Unity bridges

        /// One connection to a bridge: a JSON object per line each way.
        class Bridge
        {
        public:
            explicit Bridge(int port) : m_port(port) {}
            ~Bridge() { Close(); }

            void Close()
            {
                if (m_socket != INVALID_SOCKET) closesocket(m_socket);
                m_socket = INVALID_SOCKET;
            }

            /// The answer, or nothing when the bridge isn't there (or went:
            /// compiling reloads the editor's scripts and drops connections).
            std::optional<Value> Send(std::wstring const& command, Value const& args, DWORD timeout)
            {
                if (m_socket == INVALID_SOCKET && !Connect()) return std::nullopt;
                auto request = Value::MakeObject();
                request.Set(L"id", std::to_wstring(++m_next));
                request.Set(L"cmd", command);
                for (auto const& [name, value] : args.Members()) request.Set(name, value);
                auto line = Core::Json::ToUtf8(Core::Json::WriteCompact(request)) + "\n";
                setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));
                if (send(m_socket, line.data(), static_cast<int>(line.size()), 0) <= 0)
                {
                    Close();
                    return std::nullopt;
                }
                std::string answer;
                char buffer[8192];
                while (answer.find('\n') == std::string::npos)
                {
                    int got = recv(m_socket, buffer, sizeof(buffer), 0);
                    if (got <= 0)
                    {
                        Close();
                        return std::nullopt;
                    }
                    answer.append(buffer, got);
                }
                auto parsed = Core::Json::Parse(Core::Json::FromUtf8(answer.substr(0, answer.find('\n'))));
                if (!parsed) return std::nullopt;
                return *parsed;
            }

        private:
            bool Connect()
            {
                m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (m_socket == INVALID_SOCKET) return false;
                DWORD timeout = 5000;
                setsockopt(m_socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));
                sockaddr_in address{};
                address.sin_family = AF_INET;
                address.sin_port = htons(static_cast<u_short>(m_port));
                address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                if (connect(m_socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
                {
                    Close();
                    return false;
                }
                return true;
            }

            int m_port;
            SOCKET m_socket{ INVALID_SOCKET };
            int m_next{ 0 };
        };

        bool Bool(Value const& v, wchar_t const* name)
        {
            auto f = v.Find(name);
            return f && f->AsBool().value_or(false);
        }

        double Num(Value const& v, wchar_t const* name)
        {
            auto f = v.Find(name);
            return f ? f->AsNumber().value_or(0) : 0;
        }

        bool Idle(Value const& s)
        {
            return !Bool(s, L"compiling") && !Bool(s, L"updating") && !Bool(s, L"changingPlayMode");
        }
    }

    // ------------------------------------------------------------ the instance

    Tools::Tools(Core::Instances::Instance instance, std::wstring dataDirectory)
        : m_instance(std::move(instance)), m_data(std::move(dataDirectory))
    {
        WSADATA data{};
        WSAStartup(MAKEWORD(2, 2), &data);
        CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_uia));
    }

    Tools::~Tools()
    {
        ForgetElements();
        if (m_uia) m_uia->Release();
        if (m_testUia) m_testUia->Release();
        WSACleanup();
    }

    void Tools::ForgetElements()
    {
        for (auto& [id, element] : m_elements) element.Ptr->Release();
        m_elements.clear();
    }

    Core::Instances::Instance Tools::Fresh()
    {
        auto list = Core::Instances::InstanceList::Load(m_data + L"\\instances.json");
        if (auto found = list.Find(m_instance.Id)) m_instance = *found;
        return m_instance;
    }

    std::vector<unsigned long> Tools::Processes()
    {
        // The instance's jobs, by name: its own, and one per packaged app.
        std::vector<unsigned long> pids;
        auto key = Native::Shell::Realm() + m_instance.Id;
        std::vector<std::wstring> names{ L"Local\\Multivy.Instance." + key };
        for (int n = 1; n <= 64; ++n) names.push_back(L"Local\\Multivy.Instance." + key + L"." + std::to_wstring(n));
        for (auto const& name : names)
        {
            HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, name.c_str());
            if (!job) continue;
            std::vector<BYTE> buffer(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 4096 * sizeof(ULONG_PTR));
            auto list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(buffer.data());
            if (QueryInformationJobObject(job, JobObjectBasicProcessIdList, list, static_cast<DWORD>(buffer.size()), nullptr))
                for (DWORD i = 0; i < list->NumberOfProcessIdsInList; ++i)
                    pids.push_back(static_cast<unsigned long>(list->ProcessIdList[i]));
            CloseHandle(job);
        }
        return pids;
    }

    bool Tools::InInstance(unsigned long processId)
    {
        auto pids = Processes();
        return std::find(pids.begin(), pids.end(), processId) != pids.end();
    }

    std::vector<Tools::WindowInfo> Tools::Windows()
    {
        struct Search
        {
            std::vector<unsigned long> Pids;
            std::vector<WindowInfo> Found;
        } search{ Processes(), {} };
        EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
        {
            auto s = reinterpret_cast<Search*>(context);
            auto pid = W::ProcessOf(hwnd);
            if (std::find(s->Pids.begin(), s->Pids.end(), pid) == s->Pids.end()) return TRUE;
            bool shown = IsWindowVisible(hwnd);
            if (!shown && !W::IsHiddenByMultivy(hwnd)) return TRUE;
            if (!W::IsPlaceable(hwnd) && !W::IsDialog(hwnd)) return TRUE;
            s->Found.push_back({ hwnd, W::TitleOf(hwnd), FileName(W::ExecutableOf(pid)), W::IsDialog(hwnd), shown });
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));

        // The test desktop's, marked with their run.
        if (auto test = TestDesk())
        {
            auto runs = Runs();
            for (auto hwnd : Native::TestDesktop::Windows(test))
            {
                auto pid = W::ProcessOf(hwnd);
                if (std::find(search.Pids.begin(), search.Pids.end(), pid) == search.Pids.end()) continue;
                std::wstring run = L"test";
                for (auto const& r : runs.Items)
                {
                    // The run's process, or one it started.
                    unsigned long p = pid;
                    for (int up = 0; up < 4 && p && run == L"test"; ++up, p = Native::Programs::ParentOf(p))
                        if (p == r.Process && !r.Ended) run = r.Id;
                }
                search.Found.push_back({ hwnd, W::TitleOf(hwnd), FileName(W::ExecutableOf(pid)), W::IsDialog(hwnd), true, run });
            }
        }
        return search.Found;
    }

    HDESK Tools::TestDesk()
    {
        return Native::TestDesktop::Open(m_instance.Id);
    }

    HDESK Tools::DesktopOf(HWND hwnd)
    {
        auto test = TestDesk();
        return test && Native::TestDesktop::Has(test, hwnd) ? test : nullptr;
    }

    Core::Instances::TestRuns Tools::Runs()
    {
        return Core::Instances::TestRuns::Load(Core::Instances::TestRunsPath(m_data, m_instance.Id));
    }

    void Tools::WithUia(HDESK desktop, std::function<void(IUIAutomation*)> const& work)
    {
        if (!desktop)
        {
            work(m_uia);
            return;
        }
        Native::TestDesktop::Run(desktop, [&]
        {
            // Made on the test desktop, and kept.
            if (!m_testUia)
                CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_testUia));
            work(m_testUia);
        });
    }

    HWND Tools::WindowArg(Value const& args, wchar_t const* name, bool required)
    {
        auto id = Number(args, name);
        if (!id)
        {
            if (required) Fail(std::wstring(L"'") + name + L"' is required: a window id from list_windows.");
            return nullptr;
        }
        auto hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(*id));
        if (!IsWindow(hwnd) || !InInstance(W::ProcessOf(hwnd)))
            Fail(L"There's no window " + std::to_wstring(static_cast<long long>(*id)) + L" in this instance. See list_windows.");
        return hwnd;
    }

    void Tools::RefuseIfPaused()
    {
        if (Fresh().Paused)
            Fail(L"The instance is paused in Multivy: its apps barely run. Ask the user to resume it.");
    }

    ToolResult Tools::Call(std::wstring const& name, Value const& args)
    {
        if (name == L"instance_info") return InstanceInfo();
        if (name == L"list_windows") return ListWindows();
        if (name == L"screenshot") return Screenshot(args);
        if (name == L"ui_tree") return UiTree(args);
        if (name.starts_with(L"ui_")) return Act(name, args);
        if (name == L"list_dialogs") return ListDialogs();
        if (name == L"answer_dialog") return AnswerDialog(args);
        if (name == L"unity_editor") return UnityEditor(args);
        if (name == L"unity_game") return UnityGame(args);
        if (name == L"launch_app") return LaunchApp(args);
        if (name == L"close_window") return CloseWindow(args);
        if (name == L"stop_instance") return StopInstance(args);
        if (name == L"test_start") return TestStart(args);
        if (name == L"test_stop") return TestStop(args);
        if (name.starts_with(L"pointer_")) return Pointer(name, args);
        if (name == L"user_activity") return UserActivity();
        Fail(L"There is no tool called " + name + L".");
    }

    // ------------------------------------------------------------ see

    ToolResult Tools::InstanceInfo()
    {
        auto instance = Fresh();
        auto pids = Processes();
        std::wstring text = L"Instance: " + instance.Name + L" (" + instance.Id + L")\n";
        text += L"Folder: " + (instance.Folder.empty() ? std::wstring(L"(none)") : instance.Folder) + L"\n";
        text += L"State: " + std::wstring(pids.empty() ? L"not running" : instance.Paused ? L"paused" : L"running") +
                L" (" + std::to_wstring(pids.size()) + L" processes)\n";
        text += L"Unity Editor bridge: 127.0.0.1:" + std::to_wstring(instance.EditorPort()) +
                L", Play mode: 127.0.0.1:" + std::to_wstring(instance.RuntimePort()) + L"\n";
        text += L"Taskbar (for launch_app):";
        for (auto const& pin : instance.Taskbar)
            if (Core::Instances::AppOf(pin) != Core::Instances::App::None) text += L" " + pin.Name + L";";
        text += L"\nWindows:\n";
        for (auto const& w : Windows())
            text += L"  " + std::to_wstring(reinterpret_cast<uintptr_t>(w.Hwnd)) + L"  " + w.Program + L"  " +
                    OneLine(w.Title, 80) + (w.Dialog ? L"  [dialog]" : L"") + (w.Shown ? L"" : L"  [hidden]") +
                    (w.Run.empty() ? L"" : L"  [test run " + w.Run + L"]") + L"\n";
        auto runs = Runs();
        text += L"Test runs (test desktop; players' bridges from 127.0.0.1:" +
                std::to_wstring(Core::Instances::PlayerPortBase(instance.PortBase)) + L"):";
        if (runs.Items.empty()) text += L" none";
        text += L"\n";
        for (auto const& r : runs.Items)
        {
            text += L"  " + r.Id + L"  " + r.Name + L"  ";
            if (!r.Error.empty()) text += L"didn't start: " + r.Error;
            else if (r.Ended) text += L"ended, exit code " + std::to_wstring(r.ExitCode);
            else if (!r.Process) text += L"starting";
            else text += L"running (pid " + std::to_wstring(r.Process) + L")";
            if (r.Port) text += L", bridge port " + std::to_wstring(r.Port);
            text += L"\n";
        }
        return ToolResult::Text(text);
    }

    ToolResult Tools::ListWindows()
    {
        auto windows = Windows();
        if (windows.empty()) return ToolResult::Text(L"The instance has no windows open. See instance_info, launch_app.");
        std::wstring text;
        for (auto const& w : windows)
            text += std::to_wstring(reinterpret_cast<uintptr_t>(w.Hwnd)) + L"  " + w.Program + L"  \"" + OneLine(w.Title, 100) +
                    L"\"" + (w.Dialog ? L"  [dialog]" : L"") + (w.Shown ? L"" : L"  [hidden: the instance isn't on screen]") +
                    (w.Run.empty() ? L"" : L"  [test run " + w.Run + L", on the test desktop]") + L"\n";
        return ToolResult::Text(Core::Mcp::Untrusted(L"window titles", text));
    }

    ToolResult Tools::Screenshot(Value const& args)
    {
        RefuseIfPaused();
        HWND hwnd = WindowArg(args, L"window", false);
        if (!hwnd)
        {
            // The largest of the instance's shown windows.
            long long best = 0;
            for (auto const& w : Windows())
            {
                if (!w.Shown) continue;
                auto frame = W::FrameOf(w.Hwnd);
                long long area = static_cast<long long>(frame.Width()) * frame.Height();
                if (area > best) { best = area; hwnd = w.Hwnd; }
            }
            if (!hwnd) Fail(L"The instance has no window on screen to take a picture of. See list_windows.");
        }
        int maxWidth = static_cast<int>(Number(args, L"max_width").value_or(1600));
        int width = 0, height = 0;
        std::wstring png;
        Native::TestDesktop::Run(DesktopOf(hwnd), [&] { png = WindowPng(hwnd, std::clamp(maxWidth, 200, 3840), width, height); });
        if (png.empty()) Fail(L"The window gave no picture.");
        ToolResult result;
        result.Items.push_back({ W::TitleOf(hwnd) + L" - " + std::to_wstring(width) + L"x" + std::to_wstring(height) +
                                     (IsWindowVisible(hwnd) ? L"" : L" (hidden: may be empty or old)"),
                                 {} });
        result.Items.push_back({ {}, png });
        return result;
    }

    ToolResult Tools::UiTree(Value const& args)
    {
        RefuseIfPaused();
        HWND hwnd = WindowArg(args, L"window", true);
        int depthLimit = std::clamp(static_cast<int>(Number(args, L"depth").value_or(6)), 1, 12);
        auto filter = Lower(Text(args, L"filter"));
        ForgetElements();
        auto desktop = DesktopOf(hwnd);

        struct Line
        {
            int Depth;
            std::wstring Text;
            bool Match;
        };
        std::vector<Line> lines;
        int count = 0;
        constexpr int MaxElements = 600;
        IUIAutomationTreeWalker* walker = nullptr;
        std::function<void(IUIAutomationElement*, int)> visit = [&](IUIAutomationElement* element, int depth)
        {
            if (count >= MaxElements) return;
            BSTR name = nullptr, id = nullptr, type = nullptr;
            element->get_CurrentName(&name);
            element->get_CurrentAutomationId(&id);
            element->get_CurrentLocalizedControlType(&type);
            auto nameText = Bstr(name), idText = Bstr(id), typeText = Bstr(type);
            BOOL enabled = TRUE;
            element->get_CurrentIsEnabled(&enabled);

            auto ref = L"e" + std::to_wstring(++count);
            element->AddRef();
            m_elements[ref] = { element, desktop, hwnd };

            std::wstring actions;
            if (Available(element, UIA_IsInvokePatternAvailablePropertyId)) actions += L" invoke";
            if (Available(element, UIA_IsTogglePatternAvailablePropertyId)) actions += L" toggle";
            if (Available(element, UIA_IsSelectionItemPatternAvailablePropertyId)) actions += L" select";
            if (Available(element, UIA_IsExpandCollapsePatternAvailablePropertyId)) actions += L" expand";
            if (Available(element, UIA_IsScrollPatternAvailablePropertyId)) actions += L" scroll";
            std::wstring value;
            if (Available(element, UIA_IsValuePatternAvailablePropertyId))
            {
                actions += L" set_value";
                VARIANT v{};
                if (SUCCEEDED(element->GetCurrentPropertyValue(UIA_ValueValuePropertyId, &v)) && v.vt == VT_BSTR && v.bstrVal)
                    value = std::wstring(v.bstrVal);
                VariantClear(&v);
            }

            std::wstring text = ref + L" " + (typeText.empty() ? L"element" : typeText);
            if (!nameText.empty()) text += L" \"" + OneLine(nameText, 80) + L"\"";
            if (!idText.empty()) text += L" id=" + idText;
            if (!value.empty()) text += L" value=\"" + OneLine(value, 60) + L"\"";
            if (!actions.empty()) text += L" [" + actions.substr(1) + L"]";
            if (!enabled) text += L" (disabled)";
            bool match = filter.empty() || Lower(nameText).find(filter) != std::wstring::npos ||
                         Lower(idText).find(filter) != std::wstring::npos;
            lines.push_back({ depth, text, match });

            if (depth + 1 >= depthLimit || !walker) return;
            IUIAutomationElement* child = nullptr;
            walker->GetFirstChildElement(element, &child);
            while (child && count < MaxElements)
            {
                visit(child, depth + 1);
                IUIAutomationElement* next = nullptr;
                walker->GetNextSiblingElement(child, &next);
                child->Release();
                child = next;
            }
            if (child) child->Release();
        };
        bool seen = false;
        WithUia(desktop, [&](IUIAutomation* uia)
        {
            IUIAutomationElement* root = nullptr;
            if (!uia || FAILED(uia->ElementFromHandle(hwnd, &root)) || !root) return;
            seen = true;
            uia->get_ControlViewWalker(&walker);
            visit(root, 0);
            root->Release();
            if (walker) walker->Release();
        });
        if (!seen) Fail(L"UI Automation can't see that window.");

        // A filter keeps the matches and the elements above them.
        std::vector<bool> keep(lines.size(), filter.empty());
        if (!filter.empty())
            for (size_t i = 0; i < lines.size(); ++i)
                if (lines[i].Match)
                {
                    keep[i] = true;
                    int depth = lines[i].Depth;
                    for (size_t j = i; j-- > 0 && depth > 0;)
                        if (lines[j].Depth < depth)
                        {
                            keep[j] = true;
                            depth = lines[j].Depth;
                        }
                }
        std::wstring text;
        for (size_t i = 0; i < lines.size(); ++i)
            if (keep[i]) text += std::wstring(lines[i].Depth * 2, L' ') + lines[i].Text + L"\n";
        if (count >= MaxElements) text += L"(stopped at " + std::to_wstring(MaxElements) + L" elements: use depth or filter)\n";
        return ToolResult::Text(Core::Mcp::Untrusted(L"ui of " + OneLine(W::TitleOf(hwnd), 60), text));
    }

    // ------------------------------------------------------------ act

    ToolResult Tools::Act(std::wstring const& tool, Value const& args)
    {
        RefuseIfPaused();
        auto ref = Text(args, L"element");
        auto found = m_elements.find(ref);
        if (found == m_elements.end()) Fail(L"There's no element '" + ref + L"': get ids from ui_tree first.");
        auto element = found->second.Ptr;
        auto desktop = found->second.Desktop;
        int pid = 0;
        Native::TestDesktop::Run(desktop, [&] { element->get_CurrentProcessId(&pid); });
        if (!InInstance(static_cast<unsigned long>(pid))) Fail(L"That element isn't in this instance (any more).");

        // The user first, then the agent's cursor to the element, pressing.
        if (HWND window = found->second.Window)
        {
            WaitForUser(window);
            if (!desktop && IsWindowVisible(window) && Settings().ShowCursors)
            {
                POINT center{};
                bool onScreen = false;
                {
                    auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                    RECT r{};
                    if (SUCCEEDED(element->get_CurrentBoundingRectangle(&r)) && r.right > r.left && r.bottom > r.top)
                    {
                        center = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
                        HWND hit = WindowFromPoint(center);
                        onScreen = hit && GetAncestor(hit, GA_ROOT) == window;
                    }
                    SetThreadDpiAwarenessContext(previous);
                }
                if (onScreen)
                {
                    ShowCursor(window, center, false);
                    ShowCursor(window, center, true);
                }
            }
        }

        auto value = Text(args, L"value");
        bool collapse = Flag(args, L"collapse");
        auto direction = Lower(Text(args, L"direction"));
        int amount = std::clamp(static_cast<int>(Number(args, L"amount").value_or(1)), 1, 50);
        element->AddRef();
        auto action = [tool, element, value, collapse, direction, amount]() -> HRESULT
        {
            HRESULT hr = E_NOINTERFACE;
            auto pattern = [&](PATTERNID id, REFIID iid, void** out) { return element->GetCurrentPatternAs(id, iid, out); };
            if (tool == L"ui_invoke")
                hr = Native::Uia::Press(element);
            else if (tool == L"ui_set_value")
            {
                IUIAutomationValuePattern* v = nullptr;
                if (SUCCEEDED(pattern(UIA_ValuePatternId, IID_PPV_ARGS(&v))) && v)
                {
                    BSTR text = SysAllocString(value.c_str());
                    hr = v->SetValue(text);
                    SysFreeString(text);
                    v->Release();
                }
            }
            else if (tool == L"ui_toggle")
            {
                IUIAutomationTogglePattern* t = nullptr;
                if (SUCCEEDED(pattern(UIA_TogglePatternId, IID_PPV_ARGS(&t))) && t)
                {
                    hr = t->Toggle();
                    t->Release();
                }
            }
            else if (tool == L"ui_select")
            {
                IUIAutomationSelectionItemPattern* s = nullptr;
                if (SUCCEEDED(pattern(UIA_SelectionItemPatternId, IID_PPV_ARGS(&s))) && s)
                {
                    hr = s->Select();
                    s->Release();
                }
            }
            else if (tool == L"ui_expand")
            {
                IUIAutomationExpandCollapsePattern* e = nullptr;
                if (SUCCEEDED(pattern(UIA_ExpandCollapsePatternId, IID_PPV_ARGS(&e))) && e)
                {
                    hr = collapse ? e->Collapse() : e->Expand();
                    e->Release();
                }
            }
            else if (tool == L"ui_scroll")
            {
                IUIAutomationScrollPattern* s = nullptr;
                if (SUCCEEDED(pattern(UIA_ScrollPatternId, IID_PPV_ARGS(&s))) && s)
                {
                    auto horizontal = direction == L"left" ? ScrollAmount_SmallDecrement
                                      : direction == L"right" ? ScrollAmount_SmallIncrement : ScrollAmount_NoAmount;
                    auto vertical = direction == L"up" ? ScrollAmount_SmallDecrement
                                    : direction == L"left" || direction == L"right" ? ScrollAmount_NoAmount
                                                                                     : ScrollAmount_SmallIncrement;
                    for (int i = 0; i < amount; ++i) hr = s->Scroll(horizontal, vertical);
                    s->Release();
                }
            }
            else if (tool == L"ui_focus")
            {
                hr = element->SetFocus();
            }
            element->Release();
            return hr;
        };

        HRESULT hr = S_OK;
        if (!RunBriefly(action, hr, 5000, desktop))
            return ToolResult::Text(L"Done, and the app is still busy with it: what it opened may be waiting for an "
                                    L"answer - see list_dialogs.");
        if (hr == E_NOINTERFACE)
            Fail(L"That element can't do " + tool.substr(3) + L": see what ui_tree lists for it in [brackets].");
        if (FAILED(hr))
        {
            wchar_t code[16];
            swprintf_s(code, L"0x%08X", static_cast<unsigned>(hr));
            Fail(L"It didn't work (" + std::wstring(code) + L").");
        }
        return ToolResult::Text(L"Done.");
    }

    // ------------------------------------------------------------ dialogs

    std::wstring Tools::DescribeDialog(HWND dialog)
    {
        std::wstring text = std::to_wstring(reinterpret_cast<uintptr_t>(dialog)) + L"  \"" + W::TitleOf(dialog) + L"\"  (" +
                            FileName(W::ExecutableOf(W::ProcessOf(dialog))) + L")\n";
        std::wstring message, buttons;
        WithUia(DesktopOf(dialog), [&](IUIAutomation* uia)
        {
        IUIAutomationElement* root = nullptr;
        if (uia && SUCCEEDED(uia->ElementFromHandle(dialog, &root)) && root)
        {
            IUIAutomationCondition* all = nullptr;
            uia->CreateTrueCondition(&all);
            IUIAutomationElementArray* found = nullptr;
            if (all && SUCCEEDED(root->FindAll(TreeScope_Descendants, all, &found)) && found)
            {
                int length = 0;
                found->get_Length(&length);
                for (int i = 0; i < length; ++i)
                {
                    IUIAutomationElement* e = nullptr;
                    found->GetElement(i, &e);
                    if (!e) continue;
                    CONTROLTYPEID type = 0;
                    e->get_CurrentControlType(&type);
                    BSTR name = nullptr;
                    e->get_CurrentName(&name);
                    auto n = Bstr(name);
                    if (type == UIA_ButtonControlTypeId && !n.empty() && n != L"Close") buttons += L" [" + n + L"]";
                    else if (type == UIA_TextControlTypeId && !n.empty()) message += OneLine(n, 400) + L"\n";
                    e->Release();
                }
                found->Release();
            }
            if (all) all->Release();
            root->Release();
        }
        });
        if (DesktopOf(dialog)) text += L"  (on the test desktop)\n";
        return text + L"  " + (message.empty() ? L"(no text)\n" : message) + L"  buttons:" + buttons + L"\n";
    }

    ToolResult Tools::ListDialogs()
    {
        std::wstring text;
        for (auto const& w : Windows())
            if (w.Dialog) text += DescribeDialog(w.Hwnd);
        if (text.empty()) return ToolResult::Text(L"No dialog is waiting in the instance.");
        return ToolResult::Text(Core::Mcp::Untrusted(L"dialogs", text));
    }

    ToolResult Tools::AnswerDialog(Value const& args)
    {
        HWND dialog = WindowArg(args, L"dialog", true);
        auto wanted = Lower(Text(args, L"button"));
        std::erase(wanted, L'&');
        if (wanted.empty()) Fail(L"'button' is required: its text, as list_dialogs shows it.");

        auto desktop = DesktopOf(dialog);
        IUIAutomationElement* chosen = nullptr;
        std::wstring names;
        bool seen = false;
        WithUia(desktop, [&](IUIAutomation* uia)
        {
        IUIAutomationElement* root = nullptr;
        if (!uia || FAILED(uia->ElementFromHandle(dialog, &root)) || !root) return;
        seen = true;
        IUIAutomationCondition* isButton = nullptr;
        VARIANT type{};
        type.vt = VT_I4;
        type.lVal = UIA_ButtonControlTypeId;
        uia->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &isButton);
        IUIAutomationElementArray* buttons = nullptr;
        root->FindAll(TreeScope_Descendants, isButton, &buttons);
        int length = 0;
        if (buttons) buttons->get_Length(&length);
        for (int i = 0; i < length && !chosen; ++i)
        {
            IUIAutomationElement* b = nullptr;
            buttons->GetElement(i, &b);
            BSTR name = nullptr;
            b->get_CurrentName(&name);
            auto n = Bstr(name);
            names += L" [" + n + L"]";
            auto plain = Lower(n);
            std::erase(plain, L'&');
            if (plain == wanted) chosen = b;
            else b->Release();
        }
        if (buttons) buttons->Release();
        if (isButton) isButton->Release();
        root->Release();
        });
        if (!seen) Fail(L"UI Automation can't see that dialog.");
        if (!chosen) Fail(L"The dialog has no button \"" + Text(args, L"button") + L"\". Its buttons:" + names);

        HRESULT hr = S_OK;
        RunBriefly([chosen]() -> HRESULT
        {
            HRESULT hr = Native::Uia::Press(chosen);
            chosen->Release();
            return hr;
        }, hr, 5000, desktop);
        // A dialog closes a moment after its button is pressed.
        for (int i = 0; i < 20 && IsWindow(dialog) && IsWindowVisible(dialog); ++i) Sleep(100);
        return ToolResult::Text(IsWindow(dialog) && IsWindowVisible(dialog) ? L"Pressed; the dialog is still there."
                                                                              : L"Answered.");
    }

    // ------------------------------------------------------------ Unity

    ToolResult Tools::UnityEditor(Value const& args)
    {
        auto instance = Fresh();
        if (instance.Paused) Fail(L"The instance is paused in Multivy: the editor barely runs. Ask the user to resume it.");
        auto command = Lower(Text(args, L"command"));
        if (command.empty()) Fail(L"'command' is required: refresh, errors, log, tests, play, stop, status, execute, menu, open or save.");
        auto commandArgs = args.Find(L"args") ? *args.Find(L"args") : Value::MakeObject();
        if (commandArgs.GetKind() != Value::Kind::Object) commandArgs = Value::MakeObject();

        Bridge bridge(instance.EditorPort());
        auto waitingDialogs = [&]
        {
            std::wstring text;
            for (auto const& w : Windows())
                if (w.Dialog) text += DescribeDialog(w.Hwnd);
            return text;
        };
        auto blocked = [&](std::wstring const& dialogs)
        {
            Fail(L"The Unity Editor is waiting for an answer before it can go on:\n" +
                 Core::Mcp::Untrusted(L"dialogs", dialogs) + L"\nAnswer it with answer_dialog, or ask the user.");
        };

        // The editor may be starting (a cold start takes minutes) or reloading
        // its scripts; a dialog before its scripts load blocks it before the
        // bridge exists.
        auto start = GetTickCount64();
        while (!bridge.Send(L"status", Value::MakeObject(), 5000))
        {
            if (GetTickCount64() - start > 120000)
                Fail(L"No Unity Editor bridge answers on 127.0.0.1:" + std::to_wstring(instance.EditorPort()) +
                     L". Start Unity from the instance's taskbar (launch_app Unity, target = the project's folder), and "
                     L"make sure the project has the package com.multivy.bridge.");
            if (auto dialogs = waitingDialogs(); !dialogs.empty()) blocked(dialogs);
            Sleep(1000);
        }

        auto waitFor = [&](std::function<bool(Value const&)> done, ULONGLONG limit) -> Value
        {
            auto from = GetTickCount64();
            while (GetTickCount64() - from < limit)
            {
                if (auto s = bridge.Send(L"status", Value::MakeObject(), 5000))
                {
                    if (Num(*s, L"stalledFor") > 10)
                        if (auto dialogs = waitingDialogs(); !dialogs.empty()) blocked(dialogs);
                    if (done(*s)) return *s;
                }
                Sleep(500);
            }
            Fail(L"The Unity Editor didn't finish in time.");
        };
        auto reply = [](Value const& answer) { return ToolResult::Text(Core::Mcp::Untrusted(L"unity editor", Core::Json::Write(answer)), !Bool(answer, L"ok")); };

        if (command == L"refresh")
        {
            double before = Num(waitFor(Idle, 600000), L"compileGeneration");
            auto answer = bridge.Send(L"refresh", Value::MakeObject(), 600000);
            if (!answer) Fail(L"The editor didn't take the refresh.");
            if (!Bool(*answer, L"ok")) return reply(*answer);
            auto asked = GetTickCount64();
            // A compile bumps the generation; none within 3 s: nothing needed one.
            auto s = waitFor([&](Value const& s) { return Idle(s) && (Num(s, L"compileGeneration") > before || GetTickCount64() - asked > 3000); }, 600000);
            bool compiled = Num(s, L"compileGeneration") > before;
            std::wstring errors;
            if (auto list = s.Find(L"errors"))
                for (auto const& e : list->Items()) errors += L"  " + e.AsString().value_or(L"") + L"\n";
            if (Bool(s, L"compileFailed"))
                return ToolResult::Text(L"COMPILE ERRORS:\n" + Core::Mcp::Untrusted(L"compiler", errors), true);
            return ToolResult::Text(compiled ? L"Compiled without errors." : L"Nothing needed compiling.");
        }
        if (command == L"play" || command == L"stop")
        {
            bool play = command == L"play";
            auto answer = bridge.Send(command, Value::MakeObject(), 30000);
            if (!answer) Fail(L"The editor didn't take " + command + L".");
            if (!Bool(*answer, L"ok")) return reply(*answer);
            auto s = waitFor([&](Value const& s) { return Bool(s, L"playing") == play && Idle(s); }, 300000);
            return ToolResult::Text(play ? L"In Play mode (scene " + Text(s, L"scene") + L"). The game: unity_game."
                                         : L"Out of Play mode.");
        }
        if (command == L"tests")
        {
            auto answer = bridge.Send(L"tests", commandArgs, 60000);
            if (!answer) Fail(L"The editor didn't take the tests.");
            if (!Bool(*answer, L"ok")) return reply(*answer);
            auto from = GetTickCount64();
            while (GetTickCount64() - from < 3600000)
            {
                waitFor([](Value const& s) { return !Bool(s, L"testsRunning") && Idle(s); }, 3600000);
                if (auto result = bridge.Send(L"testresult", Value::MakeObject(), 30000);
                    result && !Bool(*result, L"running") && result->Find(L"result") && !result->Find(L"result")->IsNull())
                {
                    auto r = *result->Find(L"result");
                    return ToolResult::Text(Core::Mcp::Untrusted(L"test results", Core::Json::Write(r)), Num(r, L"failed") > 0);
                }
                Sleep(1000);
            }
            Fail(L"The tests didn't finish within an hour.");
        }
        // Passed straight through.
        auto answer = bridge.Send(command, commandArgs, 600000);
        if (!answer) Fail(L"The editor didn't answer " + command + L" (it may be reloading: try again).");
        return reply(*answer);
    }

    ToolResult Tools::UnityGame(Value const& args)
    {
        auto instance = Fresh();
        if (instance.Paused) Fail(L"The instance is paused in Multivy. Ask the user to resume it.");
        auto command = Lower(Text(args, L"command"));
        if (command.empty()) Fail(L"'command' is required: ui, click, type, key, scroll, screenshot, wait, log, scene, load, find, timescale or call.");
        auto commandArgs = args.Find(L"args") ? *args.Find(L"args") : Value::MakeObject();
        if (commandArgs.GetKind() != Value::Kind::Object) commandArgs = Value::MakeObject();

        std::wstring picture;
        if (command == L"screenshot" && !commandArgs.Find(L"path"))
        {
            wchar_t temp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, temp);
            picture = std::wstring(temp) + L"multivy-game-" + std::to_wstring(GetCurrentProcessId()) + L".png";
            DeleteFileW(picture.c_str());
            commandArgs.Set(L"path", picture);
        }
        int port = instance.RuntimePort();
        auto runId = Text(args, L"run");
        if (!runId.empty())
        {
            auto runs = Runs();
            auto run = runs.Find(runId);
            if (!run) Fail(L"There's no test run " + runId + L". See instance_info.");
            if (!run->Port) Fail(L"Test run " + runId + L" isn't a Unity player.");
            if (run->Ended) Fail(L"Test run " + runId + L" has ended (exit code " + std::to_wstring(run->ExitCode) + L").");
            port = run->Port;
        }
        Bridge bridge(port);
        auto answer = bridge.Send(command, commandArgs, 120000);
        // A player that has just started: its bridge comes up with its first scene.
        for (int i = 0; !answer && !runId.empty() && i < 30; ++i)
        {
            Sleep(1000);
            answer = bridge.Send(command, commandArgs, 120000);
        }
        if (!answer && !runId.empty())
            Fail(L"Test run " + runId + L"'s player doesn't answer on 127.0.0.1:" + std::to_wstring(port) +
                 L". Is it built with the com.multivy.bridge package?");
        if (!answer)
            Fail(L"No game answers on 127.0.0.1:" + std::to_wstring(port) +
                 L". Enter Play mode first (unity_editor play), with the project's com.multivy.bridge package.");
        if (!picture.empty() && Bool(*answer, L"ok"))
        {
            auto png = FilePng(picture);
            DeleteFileW(picture.c_str());
            if (!png.empty())
            {
                ToolResult result;
                result.Items.push_back({ L"The game, from its own camera.", {} });
                result.Items.push_back({ {}, png });
                return result;
            }
        }
        return ToolResult::Text(Core::Mcp::Untrusted(L"game", Core::Json::Write(*answer)), !Bool(*answer, L"ok"));
    }

    // ------------------------------------------------------------ launch, close, stop

    namespace
    {
        /// A message to the host, which starts and stops things.
        bool ToHost(Link::Message const& message)
        {
            HWND host = FindWindowExW(HWND_MESSAGE, nullptr, Link::HostClass, nullptr);
            if (!host) return false;
            Link::Endpoint sender(L"Multivy.Mcp", nullptr);
            return sender.Send(host, message);
        }
    }

    ToolResult Tools::LaunchApp(Value const& args)
    {
        auto instance = Fresh();
        auto app = Lower(Text(args, L"app"));
        auto target = Text(args, L"target");
        if (app.empty()) Fail(L"'app' is required: an app's name from instance_info.");
        size_t index = SIZE_MAX;
        for (size_t i = 0; i < instance.Taskbar.size() && index == SIZE_MAX; ++i)
            if (Lower(instance.Taskbar[i].Name) == app) index = i;
        for (size_t i = 0; i < instance.Taskbar.size() && index == SIZE_MAX; ++i)
            if (Lower(instance.Taskbar[i].Name).find(app) != std::wstring::npos) index = i;
        if (index == SIZE_MAX) Fail(L"The instance's taskbar has no app called \"" + Text(args, L"app") + L"\". See instance_info.");
        auto const& pin = instance.Taskbar[index];
        if (Core::Instances::AppOf(pin) == Core::Instances::App::Unity && target.empty())
            target = instance.Folder;

        auto before = Windows().size();
        auto message = Link::Make(Link::Type::Launch);
        message.Set(L"id", instance.Id);
        message.Set(L"pin", static_cast<double>(index));
        if (!target.empty()) message.Set(L"target", target);
        // Started by the AI, not the user: it doesn't get to take the foreground.
        message.Set(L"byAi", true);
        if (!ToHost(message)) Fail(L"Multivy isn't running, or didn't answer.");

        auto start = GetTickCount64();
        while (GetTickCount64() - start < 30000)
        {
            Sleep(500);
            if (Windows().size() > before) break;
        }
        auto windows = ListWindows();
        windows.Items.insert(windows.Items.begin(), { L"Started " + pin.Name + L". The instance's windows now:", {} });
        return windows;
    }

    ToolResult Tools::CloseWindow(Value const& args)
    {
        HWND hwnd = WindowArg(args, L"window", true);
        Native::TestDesktop::Run(DesktopOf(hwnd), [&] { PostMessageW(hwnd, WM_CLOSE, 0, 0); });
        Sleep(500);
        return ToolResult::Text(IsWindow(hwnd) ? L"Asked it to close; it's still open (see list_dialogs)." : L"Closed.");
    }

    ToolResult Tools::StopInstance(Value const& args)
    {
        auto message = Link::Make(Link::Type::StopInstance);
        message.Set(L"id", m_instance.Id);
        if (Flag(args, L"save_scenes")) message.Set(L"saveScenes", true);
        if (!ToHost(message)) Fail(L"Multivy isn't running, or didn't answer.");
        // This server runs in the instance: it goes with it.
        return ToolResult::Text(L"Stopping the instance. This server stops with it.");
    }

    // ------------------------------------------------------------ test runs

    ToolResult Tools::TestStart(Value const& args)
    {
        auto instance = Fresh();
        if (instance.Paused) Fail(L"The instance is paused in Multivy. Ask the user to resume it.");
        auto path = Text(args, L"path");
        if (path.empty()) Fail(L"'path' is required: a program (.exe), or a packaged app's AppUserModelID.");
        bool packaged = path.find(L'!') != std::wstring::npos && path.find(L'\\') == std::wstring::npos;
        if (!packaged)
        {
            wchar_t full[MAX_PATH]{};
            if (GetFullPathNameW(path.c_str(), MAX_PATH, full, nullptr)) path = full;
        }
        auto request = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" +
                       std::to_wstring(++m_requests);
        auto message = Link::Make(Link::Type::StartTest);
        message.Set(L"id", instance.Id);
        message.Set(L"request", request);
        message.Set(L"path", path);
        message.Set(L"args", Text(args, L"args"));
        if (!ToHost(message)) Fail(L"Multivy isn't running, or didn't answer.");

        // The host keeps the run in tests.json: once it has a process or a
        // reason, the start is done.
        Core::Instances::TestRun run;
        auto start = GetTickCount64();
        for (;;)
        {
            auto runs = Runs();
            if (auto found = runs.ForRequest(request); found && (found->Process || !found->Error.empty()))
            {
                run = *found;
                break;
            }
            if (GetTickCount64() - start > 30000) Fail(L"Multivy didn't start it within 30 s.");
            Sleep(200);
        }
        if (!run.Error.empty()) Fail(L"It didn't start: " + run.Error);

        // Its first window.
        auto wait = static_cast<ULONGLONG>(std::clamp(Number(args, L"wait").value_or(30), 0.0, 600.0) * 1000);
        std::vector<WindowInfo> windows;
        start = GetTickCount64();
        do
        {
            windows.clear();
            for (auto const& w : Windows())
                if (w.Run == run.Id) windows.push_back(w);
            if (!windows.empty() || !wait) break;
            auto runs = Runs();
            if (auto now = runs.Find(run.Id); now && now->Ended)
                Fail(L"Test run " + run.Id + L" ended before it showed a window (exit code " + std::to_wstring(now->ExitCode) + L").");
            Sleep(500);
        } while (GetTickCount64() - start < wait);

        std::wstring text = L"Test run " + run.Id + L": " + run.Name + L" (pid " + std::to_wstring(run.Process) +
                            L") on the instance's test desktop.";
        if (run.Port)
            text += L" A Unity player: its bridge is on 127.0.0.1:" + std::to_wstring(run.Port) +
                    L" - unity_game with run=\"" + run.Id + L"\".";
        text += L" End it with test_stop.\n";
        if (windows.empty())
            text += wait ? L"No window yet after " + std::to_wstring(wait / 1000) + L" s.\n" : L"";
        else
            for (auto const& w : windows)
                text += L"  " + std::to_wstring(reinterpret_cast<uintptr_t>(w.Hwnd)) + L"  " + w.Program + L"  \"" +
                        OneLine(w.Title, 100) + L"\"" + (w.Dialog ? L"  [dialog]" : L"") + L"\n";
        return ToolResult::Text(windows.empty() ? text : Core::Mcp::Untrusted(L"window titles", text));
    }

    ToolResult Tools::TestStop(Value const& args)
    {
        auto runId = Text(args, L"run");
        auto runs = Runs();
        if (!runId.empty() && !runs.Find(runId)) Fail(L"There's no test run " + runId + L". See instance_info.");
        auto message = Link::Make(Link::Type::StopTests);
        message.Set(L"id", m_instance.Id);
        if (!runId.empty()) message.Set(L"run", runId);
        if (!ToHost(message)) Fail(L"Multivy isn't running, or didn't answer.");
        auto start = GetTickCount64();
        while (GetTickCount64() - start < 10000)
        {
            runs = Runs();
            bool going = std::any_of(runs.Items.begin(), runs.Items.end(), [&](auto const& r)
            {
                return (runId.empty() || r.Id == runId) && !r.Ended && r.Error.empty() && r.Process;
            });
            if (!going) return ToolResult::Text(runId.empty() ? L"Every test run has ended." : L"Test run " + runId + L" has ended.");
            Sleep(200);
        }
        Fail(L"It's still running after 10 s.");
    }
    // ------------------------------------------------------------ agent cursors (DESIGN.md milestone M5.5)

    namespace
    {
        /// Windows that read the real pointer, not window messages: a posted
        /// click there does nothing, or half a thing (spike C1).
        bool TakesPostedClicks(std::wstring const& windowClass)
        {
            static constexpr wchar_t const* No[] = { L"Microsoft.UI.Content.DesktopChildSiteBridge", L"WinUIDesktopWin32WindowClass",
                                                     L"Windows.UI.Core.CoreWindow", L"Windows.UI.Input.InputSite.WindowClass",
                                                     L"Chrome_RenderWidgetHostHWND", L"Chrome_WidgetWin_1", L"UnityWndClass",
                                                     L"InputNonClientPointerSource" };
            for (auto no : No)
                if (windowClass == no) return false;
            return true;
        }

        /// A window of the Unity Editor itself (not a dialog of it, and not a
        /// game): its panes take the editor bridge's pointer.
        bool IsUnityEditorWindow(HWND hwnd)
        {
            auto program = Lower(W::ExecutableOf(W::ProcessOf(hwnd)));
            auto windowClass = W::ClassOf(hwnd);
            return program.ends_with(L"\\unity.exe") && windowClass.starts_with(L"Unity") && windowClass != L"UnityWndClass";
        }

        std::wstring DesktopName(HDESK desktop)
        {
            wchar_t name[256]{};
            if (desktop) GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr);
            return name;
        }

        /// The user is at this desktop (it is the one on screen).
        bool UserOnThisDesktop()
        {
            HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
            if (!input) return false;
            bool same = _wcsicmp(DesktopName(input).c_str(), DesktopName(GetThreadDesktop(GetCurrentThreadId())).c_str()) == 0;
            CloseDesktop(input);
            return same;
        }

        /// ms since the user last used the mouse or keyboard (real input only).
        ULONGLONG IdleMs()
        {
            LASTINPUTINFO info{ sizeof(info) };
            if (!GetLastInputInfo(&info)) return ULLONG_MAX;
            return static_cast<ULONGLONG>(GetTickCount() - info.dwTime);
        }

        /// The user works in this process now: its window has the foreground
        /// and they used the mouse or keyboard in the last 2 s.
        bool UserWorkingIn(DWORD processId)
        {
            if (!UserOnThisDesktop()) return false;
            HWND foreground = GetForegroundWindow();
            return foreground && W::ProcessOf(foreground) == processId && IdleMs() < 2000;
        }
    }

    Core::Mcp::Permissions Tools::Settings()
    {
        return Core::AppSettings::Load(m_data + L"\\settings.json").Mcp;
    }

    void Tools::WaitForUser(HWND window)
    {
        if (DesktopOf(window) || !Settings().WaitForUser) return;
        auto process = W::ProcessOf(window);
        auto start = GetTickCount64();
        while (UserWorkingIn(process))
        {
            if (GetTickCount64() - start > 20000)
                Fail(L"The user is working in " + OneLine(W::TitleOf(GetAncestor(window, GA_ROOT)), 60) +
                     L" right now, and you waited 20 s. Work on something else for a while, or ask the user.");
            Sleep(250);
        }
    }

    void Tools::ShowCursor(HWND window, POINT at, bool press)
    {
        constexpr int Glide = 250;
        auto client = ClientName ? ClientName() : std::wstring();
        auto who = Lower(client).find(L"claude") != std::wstring::npos ? std::wstring(L"Claude")
                   : client.empty()                                     ? std::wstring(L"AI")
                                                                        : client;
        auto message = Link::Make(Link::Type::Cursor);
        message.Set(L"id", m_instance.Id);
        message.Set(L"agent", std::to_wstring(GetCurrentProcessId()));
        message.Set(L"label", who + L" \u00B7 " + m_instance.Name);
        message.Set(L"hwnd", static_cast<double>(reinterpret_cast<uintptr_t>(GetAncestor(window, GA_ROOT))));
        message.Set(L"x", static_cast<double>(at.x));
        message.Set(L"y", static_cast<double>(at.y));
        message.Set(L"glide", press ? 0.0 : static_cast<double>(Glide));
        if (press) message.Set(L"press", true);
        if (ToHost(message) && !press) Sleep(Glide + 30);   // there before it acts
    }

    ToolResult Tools::Pointer(std::wstring const& tool, Value const& args)
    {
        RefuseIfPaused();
        HWND hwnd = WindowArg(args, L"window", true);
        auto desktop = DesktopOf(hwnd);
        auto x = Number(args, L"x"), y = Number(args, L"y");
        if (!x || !y) Fail(L"'x' and 'y' are required: a spot in the window's screenshot, in its pixels.");
        bool drag = tool == L"pointer_drag", move = tool == L"pointer_move", twice = Flag(args, L"double");
        auto x2 = Number(args, L"x2"), y2 = Number(args, L"y2");
        if (drag && (!x2 || !y2)) Fail(L"'x2' and 'y2' are required: where to drag to, in the screenshot's pixels.");
        double imageWidth = Number(args, L"image_width").value_or(0);

        // Where the spot is on the screen, and what is over it.
        struct Where
        {
            std::wstring Problem;
            POINT At{}, To{};
            bool Shown{ false };
            HWND CoveredBy{};
        } where;
        Native::TestDesktop::Run(desktop, [&]
        {
            RECT picture{}, screen{};
            auto previous = SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(hwnd));
            GetWindowRect(hwnd, &picture);   // what screenshot takes: the window in its own DPI mode
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            GetWindowRect(hwnd, &screen);
            double pw = picture.right - picture.left, ph = picture.bottom - picture.top;
            double scale = imageWidth > 0 && pw > 0 ? pw / imageWidth : 1.0;
            auto map = [&](double px, double py, POINT& out)
            {
                if (pw <= 0 || ph <= 0) return false;
                double fx = px * scale / pw, fy = py * scale / ph;
                if (fx < 0 || fy < 0 || fx >= 1 || fy >= 1) return false;
                out = { screen.left + static_cast<LONG>(std::lround(fx * (screen.right - screen.left))),
                        screen.top + static_cast<LONG>(std::lround(fy * (screen.bottom - screen.top))) };
                return true;
            };
            if (!map(*x, *y, where.At) || (drag && !map(*x2, *y2, where.To)))
                where.Problem = L"That spot is outside the window. x and y are pixels of its screenshot; pass "
                                L"image_width when the screenshot was scaled down.";
            else
            {
                where.Shown = IsWindowVisible(hwnd) && !IsIconic(hwnd);
                if (where.Shown)
                {
                    HWND hit = WindowFromPoint(where.At);
                    HWND root = hit ? GetAncestor(hit, GA_ROOT) : nullptr;
                    if (root != hwnd) where.CoveredBy = root;
                }
            }
            SetThreadDpiAwarenessContext(previous);
        });
        if (!where.Problem.empty()) Fail(where.Problem);

        bool editor = IsUnityEditorWindow(hwnd);
        if (W::ClassOf(hwnd) == L"UnityWndClass")
            Fail(L"That's a Unity game: click in it with unity_game click (args x, y), through its bridge.");
        if (!where.Shown && !editor)
            Fail(L"The window isn't on screen (the instance's view is closed, or the window is minimized), and pointing "
                 L"needs it shown. Use the ui_ tools, or ask the user to open the instance.");
        if (where.CoveredBy)
        {
            if (InInstance(W::ProcessOf(where.CoveredBy)))
                Fail(L"That spot is covered by \"" + OneLine(W::TitleOf(where.CoveredBy), 60) + L"\" (window " +
                     std::to_wstring(reinterpret_cast<uintptr_t>(where.CoveredBy)) + L") of the instance: point there instead.");
            Fail(L"That spot is covered by a window outside the instance (the user's). Nothing was clicked.");
        }

        if (!move) WaitForUser(hwnd);
        bool cursor = where.Shown && !desktop && Settings().ShowCursors;
        if (cursor) ShowCursor(hwnd, where.At, false);
        if (cursor && !move) ShowCursor(hwnd, where.At, true);
        std::wstring result;

        if (editor)
        {
            // The Unity Editor's panes: the editor bridge sends the events
            // into the pane at the point (spike C2).
            auto instance = Fresh();
            Bridge bridge(instance.EditorPort());
            auto a = Value::MakeObject();
            a.Set(L"x", static_cast<double>(where.At.x));
            a.Set(L"y", static_cast<double>(where.At.y));
            a.Set(L"mode", move ? L"move" : drag ? L"drag" : twice ? L"doubleclick" : L"click");
            if (drag)
            {
                a.Set(L"x2", static_cast<double>(where.To.x));
                a.Set(L"y2", static_cast<double>(where.To.y));
            }
            auto answer = bridge.Send(L"pointer", a, 15000);
            if (!answer)
                Fail(L"The Unity Editor's bridge doesn't answer on 127.0.0.1:" + std::to_wstring(instance.EditorPort()) +
                     L" (busy, compiling, or a dialog waits: see list_dialogs).");
            if (!Bool(*answer, L"ok"))
            {
                auto error = Text(*answer, L"error");
                if (error.find(L"unknown command") != std::wstring::npos)
                    Fail(L"This project's Multivy Bridge can't point into the editor's panes yet: update the package "
                         L"com.multivy.bridge to 0.3.0 or later.");
                Fail(Core::Mcp::Untrusted(L"editor", error));
            }
            auto selection = answer->Find(L"selection");
            result = L"In the editor's " + Text(*answer, L"window") + L" (" + Text(*answer, L"mode") + L"). Selected now: " +
                     (selection ? Core::Json::WriteCompact(*selection) : std::wstring(L"[]"));
            if (drag && cursor) ShowCursor(hwnd, where.To, false);
            return ToolResult::Text(Core::Mcp::Untrusted(L"editor", result));
        }

        // Anything else: UI Automation at the point, or window messages.
        auto processId = W::ProcessOf(hwnd);
        IUIAutomationElement* chosen = nullptr;
        int kind = 0;   // 1 invoke, 2 toggle, 3 select, 4 expand
        std::wstring what;
        if (!drag)
            WithUia(desktop, [&](IUIAutomation* uia)
            {
                IUIAutomationElement* element = nullptr;
                if (!uia || FAILED(uia->ElementFromPoint(where.At, &element)) || !element) return;
                auto describe = [](IUIAutomationElement* e)
                {
                    BSTR name = nullptr, type = nullptr, id = nullptr;
                    e->get_CurrentName(&name);
                    e->get_CurrentLocalizedControlType(&type);
                    e->get_CurrentAutomationId(&id);
                    auto n = Bstr(name), t = Bstr(type), i = Bstr(id);
                    return t + L" \"" + OneLine(n, 80) + L"\"" + (i.empty() ? L"" : L" #" + i);
                };
                what = describe(element);
                if (move)
                {
                    element->Release();
                    return;
                }
                IUIAutomationTreeWalker* walker = nullptr;
                uia->get_ControlViewWalker(&walker);
                IUIAutomationElement* current = element;
                for (int depth = 0; current && depth < 10 && !chosen; ++depth)
                {
                    int pid = 0;
                    current->get_CurrentProcessId(&pid);
                    if (static_cast<DWORD>(pid) != processId) break;
                    struct { PROPERTYID Property; int Kind; } const patterns[] = {
                        { UIA_IsInvokePatternAvailablePropertyId, 1 }, { UIA_IsTogglePatternAvailablePropertyId, 2 },
                        { UIA_IsSelectionItemPatternAvailablePropertyId, 3 },
                        { UIA_IsExpandCollapsePatternAvailablePropertyId, 4 } };
                    for (auto const& p : patterns)
                        if (Available(current, p.Property))
                        {
                            chosen = current;
                            chosen->AddRef();
                            kind = p.Kind;
                            what = describe(current);
                            break;
                        }
                    if (chosen) break;
                    // An HWND of its own: don't climb out into what its parent does.
                    UIA_HWND native = nullptr;
                    current->get_CurrentNativeWindowHandle(&native);
                    if (native) break;
                    IUIAutomationElement* parent = nullptr;
                    if (walker) walker->GetParentElement(current, &parent);
                    current->Release();
                    current = parent;
                }
                if (current) current->Release();
                if (walker) walker->Release();
            });

        if (move) return ToolResult::Text(Core::Mcp::Untrusted(L"ui", L"Your cursor is over: " + (what.empty() ? L"(nothing UI Automation knows)" : what)));

        if (chosen)
        {
            HRESULT hr = S_OK;
            bool finished = RunBriefly([chosen, kind, twice]() -> HRESULT
            {
                HRESULT hr = E_NOINTERFACE;
                if (kind == 1)
                {
                    hr = Native::Uia::Press(chosen);
                    if (twice && SUCCEEDED(hr)) hr = Native::Uia::Press(chosen);
                }
                else if (kind == 2)
                {
                    IUIAutomationTogglePattern* t = nullptr;
                    if (SUCCEEDED(chosen->GetCurrentPatternAs(UIA_TogglePatternId, IID_PPV_ARGS(&t))) && t)
                    {
                        hr = t->Toggle();
                        t->Release();
                    }
                }
                else if (kind == 3)
                {
                    IUIAutomationSelectionItemPattern* s = nullptr;
                    if (SUCCEEDED(chosen->GetCurrentPatternAs(UIA_SelectionItemPatternId, IID_PPV_ARGS(&s))) && s)
                    {
                        hr = s->Select();
                        s->Release();
                    }
                }
                else if (kind == 4)
                {
                    IUIAutomationExpandCollapsePattern* e = nullptr;
                    if (SUCCEEDED(chosen->GetCurrentPatternAs(UIA_ExpandCollapsePatternId, IID_PPV_ARGS(&e))) && e)
                    {
                        ExpandCollapseState state{};
                        e->get_CurrentExpandCollapseState(&state);
                        hr = state == ExpandCollapseState_Expanded ? e->Collapse() : e->Expand();
                        e->Release();
                    }
                }
                chosen->Release();
                return hr;
            }, hr, 5000, desktop);
            if (!finished)
                return ToolResult::Text(L"Clicked, and the app is still busy with it: what it opened may be waiting for "
                                        L"an answer - see list_dialogs.");
            if (FAILED(hr)) Fail(L"Clicking " + what + L" didn't work.");
            static constexpr wchar_t const* Verbs[] = { L"", L"Pressed", L"Toggled", L"Selected", L"Expanded or collapsed" };
            return ToolResult::Text(Core::Mcp::Untrusted(L"ui", std::wstring(Verbs[kind]) + L" " + what + L" (UI Automation)."));
        }

        // Window messages, for a plain Win32 window that draws its own
        // content (a canvas): as a click or drag would arrive.
        std::wstring problem, done;
        Native::TestDesktop::Run(desktop, [&]
        {
            auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            HWND target = WindowFromPoint(where.At);
            auto windowClass = target ? W::ClassOf(target) : std::wstring();
            if (!target || !TakesPostedClicks(windowClass))
                problem = L"Nothing at that spot takes a click without the real mouse (" +
                          (what.empty() ? windowClass : what) + L"). Look for it in ui_tree instead.";
            else
            {
                auto client = [&](POINT p)
                {
                    ScreenToClient(target, &p);
                    return static_cast<LPARAM>(MAKELPARAM(p.x, p.y));
                };
                PostMessageW(target, WM_MOUSEMOVE, 0, client(where.At));
                PostMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, client(where.At));
                if (drag)
                {
                    constexpr int Steps = 8;
                    for (int i = 1; i <= Steps; ++i)
                    {
                        POINT p{ where.At.x + (where.To.x - where.At.x) * i / Steps, where.At.y + (where.To.y - where.At.y) * i / Steps };
                        PostMessageW(target, WM_MOUSEMOVE, MK_LBUTTON, client(p));
                    }
                    PostMessageW(target, WM_LBUTTONUP, 0, client(where.To));
                }
                else
                {
                    PostMessageW(target, WM_LBUTTONUP, 0, client(where.At));
                    if (twice)
                    {
                        PostMessageW(target, WM_LBUTTONDBLCLK, MK_LBUTTON, client(where.At));
                        PostMessageW(target, WM_LBUTTONUP, 0, client(where.At));
                    }
                }
                done = std::wstring(drag ? L"Dragged" : twice ? L"Double-clicked" : L"Clicked") + L" in " + windowClass +
                       L" (window messages).";
            }
            SetThreadDpiAwarenessContext(previous);
        });
        if (!problem.empty()) Fail(problem);
        if (drag && cursor) ShowCursor(hwnd, where.To, false);
        return ToolResult::Text(done);
    }

    ToolResult Tools::UserActivity()
    {
        auto idle = IdleMs();
        std::wstring text = L"The user last used the mouse or keyboard " +
                            (idle == ULLONG_MAX ? std::wstring(L"(unknown)") : std::to_wstring(idle / 1000) + L" s") + L" ago.\n";
        if (!UserOnThisDesktop())
            text += L"They aren't at this desktop right now (another desktop is on screen).\n";
        else if (HWND foreground = GetForegroundWindow(); foreground && InInstance(W::ProcessOf(foreground)))
            text += L"They are in this instance: \"" + OneLine(W::TitleOf(GetAncestor(foreground, GA_ROOT)), 60) +
                    L"\" (window " + std::to_wstring(reinterpret_cast<uintptr_t>(GetAncestor(foreground, GA_ROOT))) + L").\n";
        else
            text += L"They are outside this instance.\n";
        auto settings = Settings();
        text += std::wstring(L"While the user works in an app, your actions in it ") +
                (settings.WaitForUser ? L"wait for them (up to 20 s)." : L"don't wait (the user turned that off).");
        return ToolResult::Text(text);
    }
}
