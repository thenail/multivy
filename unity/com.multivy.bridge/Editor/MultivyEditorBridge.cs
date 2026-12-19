using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Text;
using System.Threading;
using UnityEditor;
using UnityEditor.Compilation;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Multivy
{
    /// <summary>
    /// The editor half of the Multivy Bridge: lets an AI agent work in an editor that it can't see or click (on
    /// Multivy's hidden desktop): import changes and compile, read compile errors and the Console, run tests, enter
    /// and leave Play mode, run menu items and static methods (builds), open and save scenes.
    ///
    /// Active when the editor is started with <c>-multivy</c> (port 47810) or <c>-multivy-editor-port N</c>, or the
    /// MULTIVY_EDITOR_PORT environment variable is set. With <c>-multivy</c> the runtime bridge also starts in Play
    /// mode (port 47811), so the game can be driven as well.
    ///
    /// Same protocol as the runtime bridge: one JSON object per line. Compiling and entering Play mode reload the
    /// domain, which closes the connection: clients reconnect and poll <c>status</c>, which keeps its answers
    /// (compile errors, test results) across reloads. <c>status</c> is answered off the main thread, so it also
    /// works while a modal dialog or a long operation blocks the editor; it then reports <c>stalledFor</c>.
    /// </summary>
    [InitializeOnLoad]
    static class MultivyEditorBridge
    {
        public const int DefaultPort = 47810;

        const string KeyErrors = "Multivy.compileErrors", KeyGeneration = "Multivy.compileGeneration", KeyAnnounced = "Multivy.announced",
                     KeyTestsRunning = "Multivy.testsRunning", KeyTests = "Multivy.testResult", KeyTestsId = "Multivy.testsId";

        static TcpListener listener;
        static volatile bool stopping;
        static int port;
        static double nextListenAttempt, nextSnapshot;
        static readonly ConcurrentQueue<Action> Work = new ConcurrentQueue<Action>();
        static readonly List<TcpClient> Clients = new List<TcpClient>();
        static readonly Stopwatch Clock = Stopwatch.StartNew();
        static long lastTickMs;
        static volatile string snapshot = "{}";

        static MultivyEditorBridge()
        {
            port = RequestedPort();
            if (port <= 0) return;

            CompilationPipeline.compilationStarted += _ => SessionState.SetString(KeyErrors, "");
            CompilationPipeline.assemblyCompilationFinished += (assembly, messages) =>
            {
                var errors = messages.Where(m => m.type == CompilerMessageType.Error).Select(m => m.message);    // already "file(line,col): error …"
                SessionState.SetString(KeyErrors, SessionState.GetString(KeyErrors, "") + string.Concat(errors.Select(e => e + "\n")));
            };
            CompilationPipeline.compilationFinished += _ => SessionState.SetInt(KeyGeneration, SessionState.GetInt(KeyGeneration, 0) + 1);
            AssemblyReloadEvents.beforeAssemblyReload += Stop;
            EditorApplication.quitting += Stop;
            EditorApplication.update += Tick;
            Application.logMessageReceivedThreaded += OnLog;
            ScriptableObject.CreateInstance<TestRunnerApi>().RegisterCallbacks(new TestCallbacks());

            Snapshot();
            Listen();
            if (!SessionState.GetBool(KeyAnnounced, false))
            {
                SessionState.SetBool(KeyAnnounced, true);
                Debug.Log($"[Multivy] editor bridge listening on 127.0.0.1:{port}");
            }
        }

        static int RequestedPort()
        {
            var args = Environment.GetCommandLineArgs();
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i] == "-multivy-editor-port" && i + 1 < args.Length && int.TryParse(args[i + 1], out int p)) return p;
                if (args[i] == "-multivy") return DefaultPort;
            }
            return int.TryParse(Environment.GetEnvironmentVariable("MULTIVY_EDITOR_PORT"), out int e) ? e : 0;
        }

        // ------------------------------------------------------------------ network

        static void Listen()
        {
            try
            {
                listener = new TcpListener(IPAddress.Loopback, port);
                listener.Start();
            }
            catch (Exception)
            {
                listener = null;      // the last domain's socket may not be gone yet: Tick tries again
                return;
            }
            stopping = false;
            new Thread(AcceptLoop) { IsBackground = true, Name = "Multivy editor accept" }.Start();
        }

        static void Stop()
        {
            stopping = true;
            try { listener?.Stop(); } catch { }
            listener = null;
            lock (Clients) { foreach (var c in Clients) c.Close(); Clients.Clear(); }
        }

        static void AcceptLoop()
        {
            var l = listener;
            while (!stopping && l != null)
            {
                TcpClient client;
                try { client = l.AcceptTcpClient(); }
                catch { return; }
                lock (Clients) Clients.Add(client);
                new Thread(() => ClientLoop(client)) { IsBackground = true, Name = "Multivy editor client" }.Start();
            }
        }

        static void ClientLoop(TcpClient client)
        {
            var gate = new object();
            try
            {
                using (var stream = client.GetStream())
                using (var reader = new StreamReader(stream, new UTF8Encoding(false)))
                using (var writer = new StreamWriter(stream, new UTF8Encoding(false)) { AutoFlush = true, NewLine = "\n" })
                {
                    void Reply(string s) { lock (gate) { try { writer.WriteLine(s); } catch { } } }
                    string line;
                    while (!stopping && (line = reader.ReadLine()) != null)
                    {
                        if (line.Trim().Length == 0) continue;
                        Request r;
                        try { r = JsonUtility.FromJson<Request>(line) ?? new Request(); }
                        catch (Exception e) { Reply(new Json().Add("ok", false).Add("error", "bad JSON: " + e.Message).ToString()); continue; }
                        if (r.cmd == "status") Reply(Status(r.id));       // answered here, so it works while the editor is blocked
                        else Work.Enqueue(() => Handle(r, Reply));
                    }
                }
            }
            catch { }
            finally
            {
                lock (Clients) Clients.Remove(client);
                client.Close();
            }
        }

        static void Tick()
        {
            Interlocked.Exchange(ref lastTickMs, Clock.ElapsedMilliseconds);
            if (listener == null && !stopping && EditorApplication.timeSinceStartup > nextListenAttempt)
            {
                nextListenAttempt = EditorApplication.timeSinceStartup + 1;
                Listen();
            }
            if (EditorApplication.timeSinceStartup >= nextSnapshot || !Work.IsEmpty)
            {
                nextSnapshot = EditorApplication.timeSinceStartup + 0.2;
                Snapshot();
            }
            bool worked = false;
            while (Work.TryDequeue(out var action)) { action(); worked = true; }
            if (worked) Snapshot();                 // so a status right after a command already sees what it started
        }

        // ------------------------------------------------------------------ requests

        [Serializable]
        sealed class Request
        {
            public string id = "", cmd = "", target = "", path = "", mode = "", filter = "", args = "";
            public long since;
            public int count = 50, button;
            public bool value;
            public float x = float.NaN, y = float.NaN, x2 = float.NaN, y2 = float.NaN;
        }

        static Json Ok(Request r) => new Json().Add("id", r.id).Add("ok", true);
        static string Fail(Request r, string error) => new Json().Add("id", r.id).Add("ok", false).Add("error", error).ToString();

        const string Help =
            "status | refresh | errors | log [since] [count] | play | stop | pause value=true|false | tests [mode=EditMode|PlayMode] [filter] | " +
            "testresult | menu target=\"Assets/Refresh\" | execute target=Namespace.Class.Method [args] | open path=Assets/Scenes/Main.unity | save | quit | " +
            "windows | pointer x y [mode=click|doubleclick|down|up|move|drag x2 y2|drop x2 y2] [button] | selection";

        static void Handle(Request r, Action<string> reply)
        {
            try
            {
                switch (r.cmd.ToLowerInvariant())
                {
                    case "help": reply(Ok(r).Add("commands", Help).ToString()); break;
                    case "refresh":
                        if (EditorApplication.isPlayingOrWillChangePlaymode) { reply(Fail(r, "in Play mode: stop first")); break; }
                        int before = SessionState.GetInt(KeyGeneration, 0);
                        AssetDatabase.Refresh();
                        reply(Ok(r).Add("compileGeneration", before).Add("compiling", EditorApplication.isCompiling).ToString());
                        break;
                    case "errors": reply(Ok(r).Raw("errors", ErrorsJson()).Add("failed", EditorUtility.scriptCompilationFailed).ToString()); break;
                    case "log": reply(Log(r)); break;
                    case "play":
                        if (EditorUtility.scriptCompilationFailed) { reply(Fail(r, "scripts don't compile: send errors")); break; }
                        EditorApplication.isPlaying = true;
                        reply(Ok(r).Add("entering", true).ToString());
                        break;
                    case "stop":
                        EditorApplication.isPlaying = false;
                        reply(Ok(r).Add("leaving", true).ToString());
                        break;
                    case "pause":
                        EditorApplication.isPaused = r.value;
                        reply(Ok(r).Add("paused", EditorApplication.isPaused).ToString());
                        break;
                    case "tests": reply(RunTests(r)); break;
                    case "testresult": reply(Ok(r).Add("running", SessionState.GetBool(KeyTestsRunning, false)).Raw("result", SessionState.GetString(KeyTests, "null")).ToString()); break;
                    case "menu":
                        reply(EditorApplication.ExecuteMenuItem(r.target) ? Ok(r).Add("ran", r.target).ToString() : Fail(r, $"no menu item '{r.target}'"));
                        break;
                    case "execute": reply(Execute(r)); break;
                    case "windows": reply(Ok(r).Raw("windows", WindowsJson()).Add("pixelsPerPoint", EditorGUIUtility.pixelsPerPoint).ToString()); break;
                    case "pointer": reply(Pointer(r)); break;
                    case "selection": reply(Ok(r).Raw("selection", SelectionJson()).ToString()); break;
                    case "open":
                        if (EditorApplication.isPlaying) { reply(Fail(r, "in Play mode: stop first")); break; }
                        var scene = EditorSceneManager.OpenScene(r.path, OpenSceneMode.Single);
                        reply(Ok(r).Add("scene", scene.path).ToString());
                        break;
                    case "save":
                        reply(Ok(r).Add("saved", EditorSceneManager.SaveOpenScenes()).Add("assets", true).ToString());
                        AssetDatabase.SaveAssets();
                        break;
                    case "quit":
                        reply(Ok(r).ToString());
                        EditorApplication.delayCall += () => EditorApplication.Exit(0);
                        EditorApplication.update += () => EditorApplication.Exit(0);          // delayCall may not run on a hidden desktop
                        break;
                    default: reply(Fail(r, $"unknown command '{r.cmd}'. {Help}")); break;
                }
            }
            catch (Exception e) { reply(Fail(r, e.GetType().Name + ": " + e.Message)); }
        }

        // ------------------------------------------------------------------ status

        static void Snapshot()
        {
            snapshot = new Json()
                .Add("unity", Application.unityVersion).Add("project", Path.GetFullPath(Path.Combine(Application.dataPath, "..")))
                .Add("compiling", EditorApplication.isCompiling).Add("updating", EditorApplication.isUpdating)
                .Add("compileFailed", EditorUtility.scriptCompilationFailed).Add("compileGeneration", SessionState.GetInt(KeyGeneration, 0))
                .Add("playing", EditorApplication.isPlaying).Add("paused", EditorApplication.isPaused)
                .Add("changingPlayMode", EditorApplication.isPlayingOrWillChangePlaymode != EditorApplication.isPlaying)
                .Add("testsRunning", SessionState.GetBool(KeyTestsRunning, false))
                .Add("scene", EditorSceneManager.GetActiveScene().path)
                .Add("runtimePort", EditorApplication.isPlaying && MultivyBridge.Active ? 47811 : 0)
                .Raw("errors", ErrorsJson()).ToString();
        }

        static string Status(string id)
        {
            long stalled = Clock.ElapsedMilliseconds - Interlocked.Read(ref lastTickMs);
            var s = snapshot;
            var head = new Json().Add("id", id).Add("ok", true).Add("stalledFor", stalled / 1000f).ToString();
            if (stalled > 3000)
                head = head.TrimEnd('}') + ",\"hint\":\"the editor's main thread is blocked: a modal dialog (multivy.py dialogs) or a long operation\"}";
            return head.TrimEnd('}') + "," + s.Substring(1);
        }

        static string ErrorsJson() =>
            Json.Array(SessionState.GetString(KeyErrors, "").Split('\n').Where(s => s.Length > 0).Distinct().Take(50).Select(Json.Quote));

        // ------------------------------------------------------------------ console

        static readonly object LogLock = new object();
        static readonly Queue<(long seq, LogType type, string text, string stack)> LogLines = new Queue<(long, LogType, string, string)>();
        static long logSeq;

        static void OnLog(string text, string stack, LogType type)
        {
            lock (LogLock)
            {
                LogLines.Enqueue((++logSeq, type, text, type == LogType.Error || type == LogType.Exception || type == LogType.Assert ? stack : ""));
                while (LogLines.Count > 1000) LogLines.Dequeue();
            }
        }

        static string Log(Request r)
        {
            lock (LogLock)
            {
                var items = LogLines.Where(l => l.seq > r.since).Reverse().Take(Mathf.Max(1, r.count)).Reverse()
                    .Select(l => new Json().Add("seq", l.seq).Add("type", l.type.ToString()).Add("text", Clip(l.text, 2000)).Add("stack", Clip(l.stack, 1000)).ToString());
                return Ok(r).Add("last", logSeq).Raw("lines", Json.Array(items)).ToString();
            }
        }

        static string Clip(string s, int max) => string.IsNullOrEmpty(s) || s.Length <= max ? s ?? "" : s.Substring(0, max) + "…";

        // ------------------------------------------------------------------ execute

        /// Runs a static method by its full name, like -executeMethod: no parameters, or one string (args).
        static string Execute(Request r)
        {
            int dot = r.target.LastIndexOf('.');
            if (dot <= 0) return Fail(r, "target is Namespace.Class.Method");
            string typeName = r.target.Substring(0, dot), methodName = r.target.Substring(dot + 1);
            var type = AppDomain.CurrentDomain.GetAssemblies().Select(a => a.GetType(typeName, false)).FirstOrDefault(t => t != null);
            if (type == null) return Fail(r, $"no type '{typeName}'");
            const BindingFlags flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
            var method = type.GetMethods(flags).FirstOrDefault(m => m.Name == methodName && m.GetParameters().Length == 0 && string.IsNullOrEmpty(r.args))
                      ?? type.GetMethods(flags).FirstOrDefault(m => m.Name == methodName && m.GetParameters().Length == 1 && m.GetParameters()[0].ParameterType == typeof(string));
            if (method == null) return Fail(r, $"no static method {methodName}() or {methodName}(string) on {typeName}");
            var watch = Stopwatch.StartNew();
            try
            {
                var result = method.Invoke(null, method.GetParameters().Length == 0 ? null : new object[] { r.args });
                return Ok(r).Add("result", result?.ToString() ?? "").Add("seconds", (float)watch.Elapsed.TotalSeconds).ToString();
            }
            catch (TargetInvocationException e)
            {
                return Fail(r, (e.InnerException ?? e).ToString());
            }
        }

        // ------------------------------------------------------------------ pointer

        // Mouse events sent into the editor window under a point, without the real mouse: what an agent's cursor in
        // Multivy clicks the editor's panes with (Scene view, Hierarchy, Project...). Points are screen pixels, as
        // Windows has them; the editor's own rects are in points (pixels / pixelsPerPoint).

        static readonly FieldInfo ParentField = typeof(EditorWindow).GetField("m_Parent", BindingFlags.Instance | BindingFlags.NonPublic);

        /// The window is the one its dock area shows (not a tab behind another one) and has a place on screen.
        static bool Shown(EditorWindow w)
        {
            if (w == null || w.position.width <= 0 || w.position.height <= 0) return false;
            var parent = ParentField?.GetValue(w);
            if (parent == null) return false;
            var actual = parent.GetType().GetProperty("actualView", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)?.GetValue(parent);
            return actual == null || ReferenceEquals(actual, w);
        }

        static IEnumerable<EditorWindow> ShownWindows() => Resources.FindObjectsOfTypeAll<EditorWindow>().Where(Shown);

        static string WindowsJson()
        {
            float ppp = EditorGUIUtility.pixelsPerPoint;
            return Json.Array(ShownWindows().Select(w => new Json()
                .Add("type", w.GetType().Name).Add("title", w.titleContent.text).Add("focused", EditorWindow.focusedWindow == w)
                .Add("x", w.position.x * ppp).Add("y", w.position.y * ppp).Add("width", w.position.width * ppp).Add("height", w.position.height * ppp)
                .ToString()));
        }

        static string SelectionJson() => Json.Array(Selection.objects.Where(o => o != null).Select(o => Json.Quote(o.name)));

        /// The shown window under a screen point: the smallest one that holds it (a floating window or popup over a
        /// docked one), and the point in its GUI coordinates.
        static EditorWindow WindowAt(float x, float y, out Vector2 local)
        {
            float ppp = EditorGUIUtility.pixelsPerPoint;
            var point = new Vector2(x / ppp, y / ppp);
            var window = ShownWindows().Where(w => w.position.Contains(point))
                                       .OrderBy(w => w.position.width * w.position.height).FirstOrDefault();
            local = window != null ? point - window.position.position : Vector2.zero;
            return window;
        }

        static bool Send(EditorWindow w, EventType type, Vector2 at, int button, int clicks, Vector2 delta = default)
        {
            var e = new Event { type = type, mousePosition = at, button = button, clickCount = clicks, delta = delta };
            return w.SendEvent(e);
        }

        // Panes whose items start a drag and drop of the system's on a mouse drag: DoDragDrop waits for the real mouse
        // button, which a sent event never releases, and the editor hangs (spike C2). A drag there is done as a drop.
        static readonly HashSet<string> SystemDragPanes = new HashSet<string> { "SceneHierarchyWindow", "ProjectBrowser" };

        /// Drops what a click at the start point selects onto the point x2, y2 (in any pane): Unity's own DragUpdated
        /// and DragPerform events, sent to the pane there, without the system's drag loop.
        static string Drop(Request r, EditorWindow from, Vector2 at, List<string> handled)
        {
            if (float.IsNaN(r.x2) || float.IsNaN(r.y2)) return "a drop needs x2 and y2";
            handled.Add("click " + (Send(from, EventType.MouseDown, at, 0, 1) & Send(from, EventType.MouseUp, at, 0, 1) ? "" : "(not used)"));
            var objects = Selection.objects.Where(o => o != null).ToArray();
            if (objects.Length == 0) return "nothing was selected at the start point";
            var target = WindowAt(r.x2, r.y2, out var to);
            if (target == null) return "no editor window at the drop point";
            DragAndDrop.PrepareStartDrag();
            DragAndDrop.objectReferences = objects;
            DragAndDrop.paths = objects.Select(AssetDatabase.GetAssetPath).Where(p => !string.IsNullOrEmpty(p)).ToArray();
            handled.Add("DragUpdated " + (Send(target, EventType.DragUpdated, to, 0, 0) ? "" : "(not used)") + " -> " + DragAndDrop.visualMode);
            if (DragAndDrop.visualMode == DragAndDropVisualMode.None || DragAndDrop.visualMode == DragAndDropVisualMode.Rejected)
            {
                Send(target, EventType.DragExited, to, 0, 0);
                return $"{target.GetType().Name} doesn't take that drop there";
            }
            handled.Add("DragPerform " + (Send(target, EventType.DragPerform, to, 0, 0) ? "" : "(not used)"));
            Send(target, EventType.DragExited, to, 0, 0);
            target.Repaint();
            return null;
        }

        static string Pointer(Request r)
        {
            if (float.IsNaN(r.x) || float.IsNaN(r.y)) return Fail(r, "x and y are required: a screen point in pixels");
            var window = WindowAt(r.x, r.y, out var at);
            if (window == null) return Fail(r, "no editor window at that point");
            string mode = string.IsNullOrEmpty(r.mode) ? "click" : r.mode.ToLowerInvariant();
            if (mode == "drag" && SystemDragPanes.Contains(window.GetType().Name)) mode = "drop";
            var handled = new List<string>();
            void Do(EventType type, Vector2 p, int clicks = 1, Vector2 delta = default) =>
                handled.Add(type + (Send(window, type, p, r.button, clicks, delta) ? "" : " (not used)"));
            switch (mode)
            {
                case "move": Do(EventType.MouseMove, at, 0); break;
                case "down": Do(EventType.MouseMove, at, 0); Do(EventType.MouseDown, at); break;
                case "up": Do(EventType.MouseUp, at); break;
                case "click": Do(EventType.MouseMove, at, 0); Do(EventType.MouseDown, at); Do(EventType.MouseUp, at); break;
                case "doubleclick":
                    Do(EventType.MouseMove, at, 0); Do(EventType.MouseDown, at); Do(EventType.MouseUp, at);
                    Do(EventType.MouseDown, at, 2); Do(EventType.MouseUp, at, 2);
                    break;
                case "drag":
                {
                    if (float.IsNaN(r.x2) || float.IsNaN(r.y2)) return Fail(r, "drag needs x2 and y2");
                    float ppp = EditorGUIUtility.pixelsPerPoint;
                    var to = new Vector2(r.x2 / ppp, r.y2 / ppp) - window.position.position;
                    Do(EventType.MouseMove, at, 0);
                    Do(EventType.MouseDown, at);
                    const int steps = 8;
                    var last = at;
                    for (int i = 1; i <= steps; i++)
                    {
                        var p = Vector2.Lerp(at, to, i / (float)steps);
                        Do(EventType.MouseDrag, p, 1, p - last);
                        last = p;
                    }
                    Do(EventType.MouseUp, to);
                    break;
                }
                case "drop":
                {
                    var problem = Drop(r, window, at, handled);
                    if (problem != null) return Fail(r, problem);
                    break;
                }
                default: return Fail(r, $"unknown mode '{r.mode}': click, doubleclick, down, up, move, drag or drop");
            }
            window.Repaint();
            return Ok(r).Add("window", window.GetType().Name).Add("title", window.titleContent.text).Add("mode", mode)
                        .Add("localX", at.x).Add("localY", at.y)
                        .Raw("events", Json.Array(handled.Select(Json.Quote)))
                        .Raw("selection", SelectionJson()).ToString();
        }

        // ------------------------------------------------------------------ tests

        static string RunTests(Request r)
        {
            if (SessionState.GetBool(KeyTestsRunning, false)) return Fail(r, "tests are already running: poll testresult");
            if (EditorApplication.isPlayingOrWillChangePlaymode) return Fail(r, "in Play mode: stop first");
            var mode = string.Equals(r.mode, "PlayMode", StringComparison.OrdinalIgnoreCase) ? TestMode.PlayMode : TestMode.EditMode;
            var filter = new Filter { testMode = mode };
            if (!string.IsNullOrEmpty(r.filter)) filter.groupNames = new[] { r.filter };
            SessionState.SetBool(KeyTestsRunning, true);
            SessionState.SetString(KeyTests, "null");
            SessionState.SetString(KeyTestsId, r.id);
            ScriptableObject.CreateInstance<TestRunnerApi>().Execute(new ExecutionSettings(filter));
            return Ok(r).Add("started", mode.ToString()).ToString();
        }

        sealed class TestCallbacks : ICallbacks
        {
            public void RunStarted(ITestAdaptor tests) { }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor result) { }

            public void RunFinished(ITestResultAdaptor r)
            {
                var failed = new List<string>();
                void Walk(ITestResultAdaptor x)
                {
                    if (!x.HasChildren && x.TestStatus == TestStatus.Failed)
                        failed.Add(new Json().Add("test", x.Test.FullName).Add("message", Clip(x.Message, 2000)).Add("stack", Clip(x.StackTrace, 2000)).ToString());
                    foreach (var child in x.Children) Walk(child);
                }
                Walk(r);
                SessionState.SetString(KeyTests, new Json()
                    .Add("id", SessionState.GetString(KeyTestsId, "")).Add("passed", r.PassCount).Add("failed", r.FailCount)
                    .Add("skipped", r.SkipCount).Add("inconclusive", r.InconclusiveCount).Add("seconds", (float)r.Duration)
                    .Raw("failures", Json.Array(failed.Take(50))).ToString());
                SessionState.SetBool(KeyTestsRunning, false);
            }
        }
    }
}
