using System;
using System.Collections;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using UnityEngine;
using UnityEngine.EventSystems;
using UnityEngine.SceneManagement;
using UnityEngine.UI;

namespace Multivy
{
    /// <summary>
    /// Lets an AI agent drive a running player without the real mouse or keyboard: it clicks uGUI elements through
    /// the EventSystem (so it works with the Input Manager and the Input System alike), takes screenshots inside the
    /// engine, reads the log and calls commands the game registers. The player can sit minimized, unfocused or on
    /// another desktop.
    ///
    /// Dormant unless the player is started with <c>-multivy</c> (port 47811) or <c>-multivy-port N</c>, or, in the
    /// editor, the MULTIVY_PORT environment variable is set. Then it listens on 127.0.0.1 only, keeps the game running
    /// in the background and mutes it (<c>-multivy-sound</c> keeps the sound). Define MULTIVY_BRIDGE_DISABLE to
    /// leave it out of a build entirely.
    ///
    /// Protocol: one JSON object per line in, one per line out, e.g. <c>{"id":"1","cmd":"click","target":"Play"}</c>.
    /// Screen coordinates are pixels from the top-left corner, the same as in a screenshot. Send <c>help</c> for the
    /// command list.
    /// </summary>
    public sealed class MultivyBridge : MonoBehaviour
    {
        public const int DefaultPort = 47811;

        /// <summary>True when the bridge is listening.</summary>
        public static bool Active => instance != null;

        /// <summary>
        /// Adds a game-specific command for <c>{"cmd":"call","target":name,"args":"..."}</c>. The handler runs on the
        /// main thread and its return value is sent back as <c>result</c>. Safe to call even when the bridge is dormant.
        /// </summary>
        public static void Register(string name, Func<string, string> handler)
        {
            lock (Custom) Custom[name] = handler;
        }

        static readonly Dictionary<string, Func<string, string>> Custom = new Dictionary<string, Func<string, string>>(StringComparer.OrdinalIgnoreCase);
        static MultivyBridge instance;
        static int port;
        static bool mute;

        TcpListener listener;
        volatile bool stopping;
        readonly ConcurrentQueue<Action> work = new ConcurrentQueue<Action>();
        readonly List<TcpClient> clients = new List<TcpClient>();

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.AfterSceneLoad)]
        static void Boot()
        {
            int requested = RequestedPort();
            if (requested <= 0 || instance != null) return;
            var go = new GameObject("Multivy Bridge") { hideFlags = HideFlags.HideInHierarchy };
            DontDestroyOnLoad(go);
            instance = go.AddComponent<MultivyBridge>();
            if (!instance.Listen(requested)) { Destroy(go); instance = null; return; }
            port = requested;
            mute = !Environment.GetCommandLineArgs().Contains("-multivy-sound");
            Application.runInBackground = true;
            // Hidden, nothing needs more than this, and an uncapped player or Play mode burns a core (-multivy-fps N to change).
            if (Application.targetFrameRate <= 0 || Application.targetFrameRate > 60) Application.targetFrameRate = FrameCap();
            Application.logMessageReceivedThreaded += OnLog;
            Debug.Log($"[Multivy] bridge listening on 127.0.0.1:{port}");
        }

        static int RequestedPort()
        {
            var args = Environment.GetCommandLineArgs();
            // A port given wins, wherever it is: -multivy before it must not mean the default port.
            for (int i = 0; i + 1 < args.Length; i++)
                if (args[i] == "-multivy-port" && int.TryParse(args[i + 1], out int p)) return p;
            if (Array.IndexOf(args, "-multivy") >= 0) return DefaultPort;
            if (Application.isEditor && int.TryParse(Environment.GetEnvironmentVariable("MULTIVY_PORT"), out int e)) return e;
            return 0;
        }

        static int FrameCap()
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, "-multivy-fps");
            if (i >= 0 && i + 1 < args.Length && int.TryParse(args[i + 1], out int fps)) return fps;
            return int.TryParse(Environment.GetEnvironmentVariable("MULTIVY_FPS"), out fps) ? fps : 30;
        }

        bool Listen(int p)
        {
            try
            {
                listener = new TcpListener(IPAddress.Loopback, p);
                listener.Start();
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[Multivy] can't listen on 127.0.0.1:{p}: {e.Message}");
                return false;
            }
            new Thread(AcceptLoop) { IsBackground = true, Name = "Multivy accept" }.Start();
            return true;
        }

        void AcceptLoop()
        {
            while (!stopping)
            {
                TcpClient client;
                try { client = listener.AcceptTcpClient(); }
                catch { return; }
                lock (clients) clients.Add(client);
                new Thread(() => ClientLoop(client)) { IsBackground = true, Name = "Multivy client" }.Start();
            }
        }

        void ClientLoop(TcpClient client)
        {
            var gate = new object();
            try
            {
                using (var stream = client.GetStream())
                using (var reader = new StreamReader(stream, new UTF8Encoding(false)))
                using (var writer = new StreamWriter(stream, new UTF8Encoding(false)) { AutoFlush = true, NewLine = "\n" })
                {
                    string line;
                    while (!stopping && (line = reader.ReadLine()) != null)
                    {
                        if (line.Trim().Length == 0) continue;
                        var request = line;
                        work.Enqueue(() => Handle(request, reply =>
                        {
                            lock (gate) { try { writer.WriteLine(reply); } catch { } }
                        }));
                    }
                }
            }
            catch { }
            finally
            {
                lock (clients) clients.Remove(client);
                client.Close();
            }
        }

        void Update()
        {
            if (mute) AudioListener.volume = 0f;
            if (!Application.runInBackground) Application.runInBackground = true;
            while (work.TryDequeue(out var action)) action();
        }

        void OnDestroy()
        {
            stopping = true;
            Application.logMessageReceivedThreaded -= OnLog;
            try { listener?.Stop(); } catch { }
            lock (clients) foreach (var c in clients) c.Close();
            if (instance == this) instance = null;
        }

        // ------------------------------------------------------------------ requests

        [Serializable]
        sealed class Request
        {
            public string id = "", cmd = "", target = "", text = "", path = "", key = "", args = "";
            public float x = float.NaN, y = float.NaN, value = float.NaN, seconds = float.NaN, delta = float.NaN;
            public int frames = -1, count = 50;
            public long since;
            public bool submit, force, all;
        }

        void Handle(string line, Action<string> reply)
        {
            var r = new Request();
            try { JsonUtility.FromJsonOverwrite(line, r); }
            catch (Exception e) { reply(new Json().Add("ok", false).Add("error", "bad JSON: " + e.Message).ToString()); return; }
            try { Dispatch(r, reply); }
            catch (Exception e) { reply(Fail(r, e.GetType().Name + ": " + e.Message)); }
        }

        static Json Ok(Request r) => new Json().Add("id", r.id).Add("ok", true);
        static string Fail(Request r, string error) => new Json().Add("id", r.id).Add("ok", false).Add("error", error).ToString();

        const string Help =
            "ping | ui [all] | click target|x,y [force] | type text [target] [submit] | key key=submit|cancel|up|down|left|right [target] | " +
            "scroll target|x,y delta | screenshot [path] | wait seconds|frames|target [seconds=timeout] | log [since] [count] | " +
            "scene | load target | find target | timescale value | call target [args] | commands | quit";

        void Dispatch(Request r, Action<string> reply)
        {
            switch (r.cmd.ToLowerInvariant())
            {
                case "help": reply(Ok(r).Add("commands", Help).ToString()); break;
                case "ping": reply(Ping(r)); break;
                case "ui": reply(Ui(r)); break;
                case "click": reply(Click(r)); break;
                case "type": reply(Type(r)); break;
                case "key": reply(Key(r)); break;
                case "scroll": reply(Scroll(r)); break;
                case "screenshot": StartCoroutine(Screenshot(r, reply)); break;
                case "wait": StartCoroutine(Wait(r, reply)); break;
                case "log": reply(Log(r)); break;
                case "scene": reply(Scenes(r)); break;
                case "load": StartCoroutine(Load(r, reply)); break;
                case "find": reply(Find(r)); break;
                case "timescale":
                    if (!float.IsNaN(r.value)) Time.timeScale = r.value;
                    reply(Ok(r).Add("timeScale", Time.timeScale).ToString());
                    break;
                case "call": reply(Call(r)); break;
                case "commands":
                    lock (Custom) reply(Ok(r).Raw("commands", Json.Array(Custom.Keys.OrderBy(k => k).Select(Json.Quote))).ToString());
                    break;
                case "quit":
                    reply(Ok(r).ToString());
                    Application.Quit();
                    break;
                default: reply(Fail(r, $"unknown command '{r.cmd}'. {Help}")); break;
            }
        }

        string Ping(Request r) => Ok(r)
            .Add("product", Application.productName).Add("version", Application.version).Add("unity", Application.unityVersion)
            .Add("scene", SceneManager.GetActiveScene().name).Add("frame", Time.frameCount).Add("time", Time.realtimeSinceStartup)
            .Add("timeScale", Time.timeScale).Add("width", Screen.width).Add("height", Screen.height)
            .Add("eventSystem", EventSystem.current != null).Add("selected", EventSystem.current && EventSystem.current.currentSelectedGameObject
                ? PathOf(EventSystem.current.currentSelectedGameObject.transform) : "")
            .Add("port", port).ToString();

        // ------------------------------------------------------------------ UI elements

        sealed class Element
        {
            public GameObject Go;
            public string Kind, Label, Path;
            public Rect Screen;          // top-left origin, pixels
            public bool Interactable, Reachable;
            public Vector2 Center => new Vector2(Screen.center.x, UnityEngine.Screen.height - Screen.center.y);   // Unity's bottom-left origin
        }

        /// Everything a user could click: Selectables, and other UI that handles clicks.
        List<Element> Elements(bool includeHidden)
        {
            var seen = new HashSet<GameObject>();
            var list = new List<Element>();
            void Consider(Component c, string kind, bool interactable)
            {
                if (!(c.transform is RectTransform rt) || !c.gameObject.activeInHierarchy || !seen.Add(c.gameObject)) return;
                var canvas = c.GetComponentInParent<Canvas>();
                if (canvas == null || !canvas.isActiveAndEnabled) return;

                float alpha = 1f;
                bool blocks = true, groupInteractable = true;
                for (var t = rt.transform; t != null; t = t.parent)
                {
                    bool stop = false;
                    foreach (var g in t.GetComponents<CanvasGroup>())
                    {
                        if (!g.enabled) continue;
                        alpha *= g.alpha; blocks &= g.blocksRaycasts; groupInteractable &= g.interactable;
                        stop |= g.ignoreParentGroups;
                    }
                    if (stop) break;
                }

                var cam = canvas.renderMode == RenderMode.ScreenSpaceOverlay ? null : canvas.worldCamera;
                var corners = new Vector3[4];
                rt.GetWorldCorners(corners);
                float minX = float.MaxValue, minY = float.MaxValue, maxX = float.MinValue, maxY = float.MinValue;
                foreach (var w in corners)
                {
                    var s = RectTransformUtility.WorldToScreenPoint(cam, w);
                    minX = Mathf.Min(minX, s.x); maxX = Mathf.Max(maxX, s.x); minY = Mathf.Min(minY, s.y); maxY = Mathf.Max(maxY, s.y);
                }
                var rect = Rect.MinMaxRect(minX, Screen.height - maxY, maxX, Screen.height - minY);
                bool onScreen = rect.xMax > 0 && rect.yMax > 0 && rect.xMin < Screen.width && rect.yMin < Screen.height && rect.width > 1 && rect.height > 1;
                bool visible = onScreen && alpha > 0.01f && blocks;
                if (!visible && !includeHidden) return;

                var e = new Element
                {
                    Go = c.gameObject, Kind = kind, Label = LabelOf(c.gameObject), Path = PathOf(c.transform), Screen = rect,
                    Interactable = interactable && groupInteractable,
                };
                e.Reachable = visible && HitAt(e.Center, out var hit) && hit.transform.IsChildOf(e.Go.transform);
                list.Add(e);
            }

            foreach (var s in Selectable.allSelectablesArray) Consider(s, s.GetType().Name, s.IsInteractable());
            foreach (var b in FindObjectsByType<MonoBehaviour>(FindObjectsSortMode.None))
                if (b is IPointerClickHandler && !(b is Selectable) && b.isActiveAndEnabled) Consider(b, b.GetType().Name, true);

            return list.OrderBy(e => Mathf.Round(e.Screen.y / 4)).ThenBy(e => e.Screen.x).ToList();
        }

        string Ui(Request r)
        {
            var items = Elements(r.all).Select(ElementJson);
            return Ok(r).Add("width", Screen.width).Add("height", Screen.height).Raw("elements", Json.Array(items)).ToString();
        }

        static string ElementJson(Element e) => new Json()
            .Add("id", e.Go.GetInstanceID()).Add("label", e.Label).Add("name", e.Go.name).Add("kind", e.Kind)
            .Add("x", Mathf.RoundToInt(e.Screen.x)).Add("y", Mathf.RoundToInt(e.Screen.y))
            .Add("w", Mathf.RoundToInt(e.Screen.width)).Add("h", Mathf.RoundToInt(e.Screen.height))
            .Add("interactable", e.Interactable).Add("reachable", e.Reachable).Add("path", e.Path).ToString();

        /// Finds the element a target names: "#id", the exact label or name, a path suffix, then the label containing
        /// the target as a whole word (case-sensitive, then not). Ties prefer what a click would actually reach.
        Element Resolve(string target, out List<Element> others)
        {
            others = new List<Element>();
            if (string.IsNullOrEmpty(target)) return null;
            var all = Elements(false);
            if (target.StartsWith("#") && int.TryParse(target.Substring(1), out int id))
                return all.FirstOrDefault(e => e.Go.GetInstanceID() == id);

            var word = new Regex(@"(^|\W)" + Regex.Escape(target) + @"($|\W)");
            var wordAnyCase = new Regex(word.ToString(), RegexOptions.IgnoreCase);
            var tiers = new Func<Element, bool>[]
            {
                e => string.Equals(e.Label, target, StringComparison.OrdinalIgnoreCase),
                e => string.Equals(e.Go.name, target, StringComparison.OrdinalIgnoreCase),
                e => e.Path.EndsWith("/" + target, StringComparison.OrdinalIgnoreCase),
                e => word.IsMatch(e.Label),
                e => wordAnyCase.IsMatch(e.Label),
                e => e.Go.name.IndexOf(target, StringComparison.OrdinalIgnoreCase) >= 0,
            };
            foreach (var tier in tiers)
            {
                var match = all.Where(tier).OrderByDescending(e => e.Reachable).ThenByDescending(e => e.Interactable).ToList();
                if (match.Count == 0) continue;
                others = match.Skip(1).ToList();
                return match[0];
            }
            return null;
        }

        // ------------------------------------------------------------------ pointer

        static bool HitAt(Vector2 unityPoint, out GameObject hit)
        {
            hit = null;
            var es = EventSystem.current;
            if (es == null) return false;
            var hits = new List<RaycastResult>();
            es.RaycastAll(new PointerEventData(es) { position = unityPoint }, hits);
            if (hits.Count == 0) return false;
            hit = hits[0].gameObject;
            return true;
        }

        /// What the input module does for a left click, minus the device: raycast, enter, down, up, click, exit.
        static GameObject ClickAt(Vector2 p, GameObject direct, out string error)
        {
            error = null;
            var es = EventSystem.current;
            if (es == null) { error = "no EventSystem in the scene"; return null; }
            var data = new PointerEventData(es) { position = p, pressPosition = p, button = PointerEventData.InputButton.Left, clickCount = 1, eligibleForClick = true };

            GameObject go = direct;
            if (go == null)
            {
                var hits = new List<RaycastResult>();
                es.RaycastAll(data, hits);
                if (hits.Count == 0) { error = $"nothing to click at {p.x:0},{Screen.height - p.y:0}"; return null; }
                data.pointerCurrentRaycast = data.pointerPressRaycast = hits[0];
                go = hits[0].gameObject;
            }

            ExecuteEvents.ExecuteHierarchy(go, data, ExecuteEvents.pointerEnterHandler);
            var press = ExecuteEvents.ExecuteHierarchy(go, data, ExecuteEvents.pointerDownHandler);
            var click = ExecuteEvents.GetEventHandler<IPointerClickHandler>(go);
            if (press == null) press = click;
            data.pointerPress = press;
            data.rawPointerPress = go;
            if (press != null) ExecuteEvents.Execute(press, data, ExecuteEvents.pointerUpHandler);
            if (click != null) ExecuteEvents.Execute(click, data, ExecuteEvents.pointerClickHandler);
            ExecuteEvents.ExecuteHierarchy(go, data, ExecuteEvents.pointerExitHandler);
            return click != null ? click : press != null ? press : go;
        }

        bool PointFor(Request r, out Vector2 p, out Element target, out List<Element> others, out string error)
        {
            p = default; target = null; others = null; error = null;
            if (!string.IsNullOrEmpty(r.target))
            {
                target = Resolve(r.target, out others);
                if (target == null) { error = $"no visible element matches '{r.target}' (send ui to list them)"; return false; }
                p = target.Center;
                return true;
            }
            if (float.IsNaN(r.x) || float.IsNaN(r.y)) { error = "give target, or x and y"; return false; }
            p = new Vector2(r.x, Screen.height - r.y);
            return true;
        }

        string Click(Request r)
        {
            if (!PointFor(r, out var p, out var target, out var others, out var error)) return Fail(r, error);
            var handled = ClickAt(p, r.force && target != null ? target.Go : null, out error);
            if (handled == null) return Fail(r, error);
            var json = Ok(r).Add("x", Mathf.RoundToInt(p.x)).Add("y", Mathf.RoundToInt(Screen.height - p.y))
                .Add("clicked", PathOf(handled.transform)).Add("label", LabelOf(handled));
            if (target != null)
            {
                json.Raw("target", ElementJson(target));
                if (!handled.transform.IsChildOf(target.Go.transform) && !target.Go.transform.IsChildOf(handled.transform))
                    json.Add("warning", "something else is on top of the target; it got the click (force=true clicks the target itself)");
                if (others.Count > 0) json.Raw("alsoMatched", Json.Array(others.Take(5).Select(o => Json.Quote($"#{o.Go.GetInstanceID()} {o.Label}"))));
            }
            return json.ToString();
        }

        string Scroll(Request r)
        {
            if (!PointFor(r, out var p, out _, out _, out var error)) return Fail(r, error);
            var es = EventSystem.current;
            if (!HitAt(p, out var hit)) return Fail(r, "nothing to scroll there");
            var data = new PointerEventData(es) { position = p, scrollDelta = new Vector2(0, float.IsNaN(r.delta) ? -1 : r.delta) };
            var handler = ExecuteEvents.ExecuteHierarchy(hit, data, ExecuteEvents.scrollHandler);
            return handler == null ? Fail(r, "nothing there scrolls") : Ok(r).Add("scrolled", PathOf(handler.transform)).ToString();
        }

        // ------------------------------------------------------------------ keyboard-ish

        string Type(Request r)
        {
            var es = EventSystem.current;
            GameObject go = null;
            if (!string.IsNullOrEmpty(r.target))
            {
                var e = Resolve(r.target, out _);
                if (e == null) return Fail(r, $"no visible element matches '{r.target}'");
                go = e.Go;
                if (es) es.SetSelectedGameObject(go);
            }
            else if (es) go = es.currentSelectedGameObject;
            if (go == null) return Fail(r, "nothing selected; give a target");

            var field = go.GetComponents<Component>().FirstOrDefault(c => c && c.GetType().Name.Contains("InputField"));
            var textProp = field?.GetType().GetProperty("text", BindingFlags.Public | BindingFlags.Instance);
            if (textProp == null) return Fail(r, $"{PathOf(go.transform)} isn't an input field");
            textProp.SetValue(field, r.text);
            if (r.submit)
                foreach (var name in new[] { "onEndEdit", "onSubmit" })
                    InvokeEvent(field, name, r.text);
            return Ok(r).Add("field", PathOf(go.transform)).Add("text", textProp.GetValue(field) as string).ToString();
        }

        static void InvokeEvent(object owner, string name, string arg)
        {
            var t = owner.GetType();
            var ev = t.GetProperty(name, BindingFlags.Public | BindingFlags.Instance)?.GetValue(owner)
                  ?? t.GetField(name, BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(owner);
            ev?.GetType().GetMethod("Invoke", new[] { typeof(string) })?.Invoke(ev, new object[] { arg });
        }

        string Key(Request r)
        {
            var es = EventSystem.current;
            if (es == null) return Fail(r, "no EventSystem in the scene");
            if (!string.IsNullOrEmpty(r.target))
            {
                var e = Resolve(r.target, out _);
                if (e == null) return Fail(r, $"no visible element matches '{r.target}'");
                es.SetSelectedGameObject(e.Go);
            }
            var go = es.currentSelectedGameObject;
            if (go == null) return Fail(r, "nothing selected; give a target");
            GameObject handler;
            switch (r.key.ToLowerInvariant())
            {
                case "submit": case "enter": handler = ExecuteEvents.ExecuteHierarchy(go, new BaseEventData(es), ExecuteEvents.submitHandler); break;
                case "cancel": case "escape": handler = ExecuteEvents.ExecuteHierarchy(go, new BaseEventData(es), ExecuteEvents.cancelHandler); break;
                case "up": case "down": case "left": case "right":
                    var dir = (MoveDirection)Enum.Parse(typeof(MoveDirection), r.key, true);
                    handler = ExecuteEvents.ExecuteHierarchy(go, new AxisEventData(es) { moveDir = dir }, ExecuteEvents.moveHandler);
                    break;
                default: return Fail(r, "key is submit, cancel, up, down, left or right; game keys need a registered command (call)");
            }
            var now = es.currentSelectedGameObject;
            return Ok(r).Add("handled", handler ? PathOf(handler.transform) : "").Add("selected", now ? PathOf(now.transform) : "").ToString();
        }

        // ------------------------------------------------------------------ screenshot, wait, log, scenes

        IEnumerator Screenshot(Request r, Action<string> reply)
        {
            yield return new WaitForEndOfFrame();
            Texture2D tex = null;
            try
            {
                tex = ScreenCapture.CaptureScreenshotAsTexture();
                var path = string.IsNullOrEmpty(r.path)
                    ? Path.Combine(Path.GetTempPath(), $"multivy-{Sanitize(Application.productName)}-{Time.frameCount}.png")
                    : Path.GetFullPath(r.path);
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                File.WriteAllBytes(path, tex.EncodeToPNG());
                reply(Ok(r).Add("path", path).Add("width", tex.width).Add("height", tex.height).ToString());
            }
            catch (Exception e) { reply(Fail(r, e.Message)); }
            finally { if (tex) Destroy(tex); }
        }

        IEnumerator Wait(Request r, Action<string> reply)
        {
            float start = Time.realtimeSinceStartup;
            if (!string.IsNullOrEmpty(r.target))
            {
                float timeout = float.IsNaN(r.seconds) ? 10f : r.seconds;
                while (Time.realtimeSinceStartup - start < timeout)
                {
                    var e = Resolve(r.target, out _);
                    if (e != null) { reply(Ok(r).Add("found", true).Raw("element", ElementJson(e)).Add("waited", Time.realtimeSinceStartup - start).ToString()); yield break; }
                    yield return null;
                }
                reply(Ok(r).Add("found", false).Add("waited", Time.realtimeSinceStartup - start).ToString());
                yield break;
            }
            if (r.frames > 0) for (int i = 0; i < r.frames; i++) yield return null;
            else yield return new WaitForSecondsRealtime(float.IsNaN(r.seconds) ? 1f : r.seconds);
            reply(Ok(r).Add("waited", Time.realtimeSinceStartup - start).Add("frame", Time.frameCount).ToString());
        }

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

        string Log(Request r)
        {
            List<string> items;
            long last;
            lock (LogLock)
            {
                last = logSeq;
                items = LogLines.Where(l => l.seq > r.since).Reverse().Take(Mathf.Max(1, r.count)).Reverse()
                    .Select(l => new Json().Add("seq", l.seq).Add("type", l.type.ToString()).Add("text", Clip(l.text, 2000)).Add("stack", Clip(l.stack, 1000)).ToString())
                    .ToList();
            }
            return Ok(r).Add("last", last).Raw("lines", Json.Array(items)).ToString();
        }

        string Scenes(Request r)
        {
            var scenes = Enumerable.Range(0, SceneManager.sceneCount).Select(SceneManager.GetSceneAt)
                .Select(s => new Json().Add("name", s.name).Add("path", s.path).Add("loaded", s.isLoaded).Add("active", s == SceneManager.GetActiveScene()).ToString());
            var inBuild = Enumerable.Range(0, SceneManager.sceneCountInBuildSettings).Select(i => Json.Quote(Path.GetFileNameWithoutExtension(SceneUtility.GetScenePathByBuildIndex(i))));
            return Ok(r).Raw("loaded", Json.Array(scenes)).Raw("inBuild", Json.Array(inBuild)).ToString();
        }

        IEnumerator Load(Request r, Action<string> reply)
        {
            AsyncOperation op = null;
            try { op = SceneManager.LoadSceneAsync(r.target); }
            catch (Exception e) { reply(Fail(r, e.Message)); yield break; }
            if (op == null) { reply(Fail(r, $"no scene '{r.target}' in the build")); yield break; }
            while (!op.isDone) yield return null;
            reply(Ok(r).Add("scene", SceneManager.GetActiveScene().name).ToString());
        }

        string Find(Request r)
        {
            if (string.IsNullOrEmpty(r.target)) return Fail(r, "give a target (part of a GameObject name)");
            var found = FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                .Where(t => t.name.IndexOf(r.target, StringComparison.OrdinalIgnoreCase) >= 0 && t.gameObject.hideFlags == HideFlags.None)
                .Take(Mathf.Max(1, r.count))
                .Select(t => new Json().Add("id", t.gameObject.GetInstanceID()).Add("path", PathOf(t)).Add("active", t.gameObject.activeInHierarchy)
                    .Raw("position", Json.Array(new[] { t.position.x, t.position.y, t.position.z }.Select(v => v.ToString("0.###", CultureInfo.InvariantCulture))))
                    .Raw("components", Json.Array(t.GetComponents<Component>().Where(c => c).Select(c => Json.Quote(c.GetType().Name)))).ToString());
            return Ok(r).Raw("objects", Json.Array(found)).ToString();
        }

        string Call(Request r)
        {
            Func<string, string> handler;
            lock (Custom) Custom.TryGetValue(r.target ?? "", out handler);
            if (handler == null)
            {
                lock (Custom) return Fail(r, $"no command '{r.target}'. Registered: {string.Join(", ", Custom.Keys.OrderBy(k => k))}");
            }
            return Ok(r).Add("result", handler(r.args) ?? "").ToString();
        }

        // ------------------------------------------------------------------ helpers

        static readonly Dictionary<System.Type, PropertyInfo> TextProps = new Dictionary<System.Type, PropertyInfo>();
        // Rich-text tags; icon-font glyphs (private use area), which say nothing to an agent; runs of whitespace.
        static readonly Regex Tags = new Regex("<[^>]+>|[-]"), Space = new Regex(@"\s+");

        /// The visible text on and under an element: any UI component with a string "text" (Text, TMP_Text, input fields).
        static string LabelOf(GameObject go)
        {
            var parts = new List<string>();
            foreach (var c in go.GetComponentsInChildren<Component>(false))
            {
                if (c == null || (c is Behaviour b && !b.enabled)) continue;
                var prop = TextProp(c.GetType());
                if (prop == null) continue;
                var s = prop.GetValue(c) as string;
                if (!string.IsNullOrWhiteSpace(s)) parts.Add(s);
                if (parts.Count >= 6) break;
            }
            return Clip(Space.Replace(Tags.Replace(string.Join(" ", parts), ""), " ").Trim(), 120);
        }

        static PropertyInfo TextProp(System.Type t)
        {
            if (TextProps.TryGetValue(t, out var p)) return p;
            if (typeof(Graphic).IsAssignableFrom(t) || t.Name.Contains("InputField"))
            {
                p = t.GetProperty("text", BindingFlags.Public | BindingFlags.Instance);
                if (p != null && p.PropertyType != typeof(string)) p = null;
            }
            return TextProps[t] = p;
        }

        static string PathOf(Transform t)
        {
            var sb = new StringBuilder(t.name);
            for (var p = t.parent; p != null; p = p.parent) sb.Insert(0, p.name + "/");
            return sb.ToString();
        }

        static string Clip(string s, int max) => string.IsNullOrEmpty(s) || s.Length <= max ? s ?? "" : s.Substring(0, max) + "…";
        static string Sanitize(string s) => Regex.Replace(s ?? "player", @"[^\w\-]+", "_");
    }
}
