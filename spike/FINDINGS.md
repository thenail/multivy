# Spike: a hidden desktop for AI test runs (2026-11-12)

All of these were run while the user was working. The user's cursor and
foreground window were checked before and after each step, and no step
touched them.

| Test | WinUI 3 (FileSize, Debug, unpackaged) | Unity (WattStrada, `Builds/Windows`) |
| --- | --- | --- |
| Starts on the hidden desktop (`CreateProcess`, `lpDesktop`) | Yes | Yes (D3D11), started with `-screen-fullscreen 0` |
| `PrintWindow(PW_RENDERFULLCONTENT)` | Pixel-perfect, Mica included | Full 3D frame |
| UI Automation from a script on the same desktop | Full tree in 0.02 s; `SettingsItem` selected, page changed | Title bar only; nothing inside the game |
| Posted `WM_LBUTTONDOWN/UP` | (not needed) | Ignored |
| `SetCursorPos` / `SendInput` (pyautogui) | Fail (FALSE / 0 events) | Same |
| Full-screen `BitBlt` (`pyautogui.screenshot`) | Fails | Same |

## Conclusions

- WinUI 3: the hidden desktop plus UIA plus PrintWindow is enough. Address
  controls by `AutomationId`.
- Unity: rendering and capture work, but input needs a bridge inside the game,
  such as a localhost listener in development builds that presses UI elements
  by name. `runInBackground` must be on.
- Single-instance apps are blocked: Kabelpost's `Local\Kabelpost.Host` mutex
  is per session, so a second copy can't run while yours is running.
- Not tested: activating an installed MSIX package (shell activation might open
  it on the user's desktop) and audio (agent apps play through the user's
  speakers; Multivy should mute its own processes).

## Files

- `multivy.py`: `start <exe> [args]`, `run <command>` (runs on the hidden
  desktop), `list`, `stop`
- `driver.py`: UIA dump, invoke and capture
- `postclick.py`: click test with posted messages

# Spike 2: the Unity Editor on the hidden desktop (same user)

| Test | Result |
| --- | --- |
| `Unity.exe -projectPath …` started on the hidden desktop | Yes. It uses the user's own licence. The editor launched Unity Hub itself, and Hub stayed on the hidden desktop |
| Windows on the user's desktop | None |
| Compile, domain reload, `EditorApplication.update` | Yes |
| `EditorApplication.delayCall` | Never fired (no inspector repaints when the desktop isn't shown). Use `update` |
| Auto-refresh after files change | Not expected: it is triggered by focus, which a hidden editor never gets. An editor bridge must call `AssetDatabase.Refresh` |
| Enter Play mode, runtime bridge (`MULTIVY_PORT`), Game view screenshot | Yes |
| Capturing the editor's own panes from outside (`PrintWindow`) | No. The panes are D3D child swap chains, which come out blank on a desktop that isn't shown |
| Cost | About 1.3 GB RAM for an empty project. Play mode runs uncapped (about 250 fps), so it needs a frame cap |

# Spike 3: VS Code and the Unity Editor in one instance

- **VS Code** needs its own `--user-data-dir`, or it hands the window to the
  user's running VS Code. It must also start without the `ELECTRON_RUN_AS_NODE`
  and `VSCODE_*` variables (inherited when started from inside VS Code), or
  Code.exe runs as Node. Not tested to the end: a VS Code update waiting on the
  user's running copy holds the `vscode-updating` lock, and every new instance
  refuses to start until that is applied.
- **Unity modal dialogs** (for example "Recovering Scene Backups" after a hard
  kill) block the editor. They are standard `#32770` dialogs, and UIA answered
  one ("No").
- **Editor panes** stay blank even after `RedrawWindow` and per-child
  `PrintWindow`. Together with `delayCall` never firing, it looks like the editor
  doesn't paint its views while its desktop isn't shown. Compiling, Play mode and
  Game view screenshots still work.
- So **full window mode** (`SwitchDesktop` to the instance) is the way to see
  and use the editor and VS Code. **Small window mode** can only show what
  renders while the desktop is hidden: GDI and WinUI windows, the Unity player,
  dialogs, and Game view through the bridge.

# Spike 4: full window mode (`SwitchDesktop`)

- `SwitchDesktop` to "Multivy" and back works (10.0 s; a separate watchdog
  process was ready to switch back after 20 s). While the instance is shown,
  it renders natively: the Unity Editor paints fully, and a full-screen `BitBlt`
  from inside the instance works. There's no wallpaper or taskbar there (dark
  background), so Multivy has to add its own bar.
- After switching back, `PrintWindow` returns the editor's **last** frame.
  After a resize while hidden, the panes are black: the editor doesn't repaint
  while its desktop isn't shown (probably DXGI reports it occluded and Unity
  skips drawing).
- A small window can therefore show live: the Game view (bridge), Unity players,
  GDI/WinUI windows and dialogs. For the editor it can show only the last frame
  from when the instance was on screen. Possible later: an editor bridge command
  that renders an EditorWindow into a RenderTexture (internal `GUIView.GrabPixels`).

# Spike 5: the editor bridge (`com.multivy.bridge` 0.2, `Editor/`)

Tested on the probe project in a hidden editor, with nothing visible on the
user's desktop:

| | Result |
| --- | --- |
| `refresh` after the bridge's own code changed (domain reload) | Compiled and reconnected (3 s) |
| `refresh` with a broken script, then fixed | Error CS0029 with file and line, then compiled |
| `tests` (EditMode) | 1 passed, 1 failed, with message and file/line (needed a fresh snapshot after each command) |
| `execute ProbeTools.Hello` | `hello Multivy` |
| `play`, then runtime bridge ping and screenshot, then `stop` | Works. Play mode capped at about 33 fps (was about 250) |
| `DisplayDialog` from `execute` | `status` reports `stalledFor` with a hint; `multivy.py dialogs` lists it; `answer … Yes` returned `True` |
| Dialog before scripts load ("Recovering Scene Backups" after a kill) | Bridge never starts. `multivy_editor.py` finds the dialog while waiting and says how to answer |
| `multivy.py stop` | Sends `quit` to the bridge (retrying through reloads) and waits for the process. The next start has no recovery dialog |
| WattStrada with 0.2 | Compiles (batch mode) |

Notes: UIA's top-level window list missed a dialog whose owner thread was busy,
so dialogs are found with `EnumWindows` and only their buttons through UIA. A
process started on a desktop that doesn't exist fails in user32's DLL init, so
`run` checks the desktop first. Apps are started with the `ELECTRON_*` and
`VSCODE_*` variables removed.

# Spike 6: VS Code and the Unity Editor in one instance (after the VS Code update)

- VS Code (`--user-data-dir` of its own, environment cleaned) opened inside the
  instance. Nothing appeared on the user's desktop, and the user's own VS Code
  windows weren't affected.
- The editor was started in the same instance; its bridge answered.
- **VS Code renders while hidden**, unlike the Unity Editor. `PrintWindow`
  captured it live, and UIA drove it: "Continue without Signing In" moved the
  onboarding to its next page. So VS Code works in small window mode.
- The isolated profile shares the user's extensions folder. A first start
  shows each extension's sign-in prompt as a native `#32770` dialog
  ("Power Platform Tools wants to sign in"), which `dialogs` / `answer` handle.
  The profile also starts with VS Code's first-run onboarding.
- `stop` now sends WM_CLOSE to the remaining apps' windows before ending them.

# Spike 7: the doorway (full interaction in a window-sized area)

`doorway.py`: a test window on the user's desktop shows the instance live (a
PrintWindow composite every 250 ms). A click in it captures the user's screen
(143 ms at 3840x2160), paints that as a background window at the bottom of the
instance desktop, and switches to the instance (`SwitchDesktop` 34 ms). The
instance's real windows sit in the test window's area, so input and rendering
are native. A click outside the area switches back (29 ms) and replays the
click on the user's desktop with `SendInput`.

- The snapshot taken while inside (`out/doorway/inside.png`) looks like the
  user's normal screen, with the instance's File Explorer in the window's area.
- A maximized instance window is kept to the area: it's moved to the area plus
  its invisible borders, and needed two passes (the first was 11 px off).
- A thread switched with `SetThreadDesktop` handles the instance side in the
  same process. `RegisterHotKey` works there (Ctrl+Alt+Home to leave).
- `SetForegroundWindow` on the instance's app after the switch works.
- Not yet confirmed by the user: whether the switch flickers, and how the
  interactive part (clicks in and out, typing, menus) feels.

# Spike 8: the instance on the user's own desktop, kept in its area (`contained.py`)

The instance's apps run on the user's desktop in a job object, in the left half
of the screen. `provoke.py`, running inside the instance, opens dialogs, steals
focus (plain, `AttachThreadInput`, UIA `SetFocus`), opens new windows and opens
a file through the `code` CLI. The test was started from a scheduled task, a
background process like Multivy's tray process.

- **Ownership:** VS Code and all its child processes stay in the job.
  `explorer.exe /separate` does not: on the user's desktop, folder windows open
  in a shared COM process (`explorer /factory`). File Explorer in an instance
  therefore has to be Multivy's own folder view (the `IExplorerBrowser` control).
- **New windows** from the instance that open outside the area (VS Code
  windows, dialogs centred on the screen) were moved into it every time, within
  0.02–0.5 s.
- **Focus theft** happens a lot, mostly from VS Code itself: startup, extension
  sign-in dialogs, `code --reuse-window`. Windows blocked some deliberate steals
  but not consistently, so a guard is needed.
- **The guard** (a foreground WinEvent hook): a steal is seen within 0–110 ms
  and given back in 5–150 ms, using `AttachThreadInput` + `SetForegroundWindow`.
  If that fails, Multivy presses its own F24 hotkey, which earns it the right
  to set the foreground, and finally falls back to `SwitchToThisWindow`. In the
  last run both steals were given back, and 300 ms later the user's window
  still had the foreground.
- **Intent:** a low-level mouse hook records which window the user last pressed
  a button on. Clicking an instance window, or using Alt/Win (Alt+Tab, Start),
  lets the instance have the foreground; anything else is a steal. A rule based
  on "pointer in the area" was wrong: the user often has the pointer there
  without meaning the instance.
- **Bugs fixed on the way:** the arguments to `AssignProcessToJobObject` were in
  the wrong order; `GetModuleHandleW` needs a pointer-sized return type for the
  hook; when the user's last window was gone or hidden, there was nowhere to
  give focus back to, so it now falls back to the user's top window outside the
  area.
- **Still open:** the user watching a video on the other half (what a steal of
  5–150 ms feels like, whether a keypress can leak). Exclude cloaked windows
  when choosing where to give focus back.
- **The 50/50 test with the user present** (YouTube on the right half): from a
  background launcher, Windows blocked both deliberate steals. Four brief
  foreground changes were back with the user within milliseconds, and every
  pop-up was moved into the area. The user: "I wasn't annoyed by anything".
  Decision: the user's working tools run on the user's desktop, managed by
  Multivy. The hidden desktop is for unattended test runs.

# Spike 9: the M0 risks (R1, R3, R4)

- **R4, the Store build.** `build.ps1 -Store -Register` registers the layout
  without signing (Developer Mode); `multivy-mcp.exe --probe-package` runs the
  packaged probe. Every process the packaged exe started ran **inside the
  package**, and so did its children, with or without
  `PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY` (`ENABLE_PROCESS_TREE`). Their
  writes to `%LOCALAPPDATA%` landed in the package's `LocalCache\Local`.
  Started through **WMI** (`Win32_Process.Create`) from inside the package,
  they ran outside it: no package identity, the real AppData, the user's
  session, a visible window, no foreground. With `CreateFlags = 4` they start
  suspended. A job object, a `WH_MOUSE_LL` hook and the F24 hotkey
  (`SendInput`, then `WM_HOTKEY`) all work from the package.
- **R3, jobs across a host restart** (`r3_jobs.py`). A named job's name goes when
  its creator exits, even with processes inside. With a copy of the handle
  duplicated into the app's process, a second host opened it by name, listed
  its processes (the app and its child) and `TerminateJobObject` ended them.
  WMI-started processes are in no job and join one fine (with
  `PROCESS_SET_QUOTA | PROCESS_TERMINATE`).
- **R1, gluing** (`r1_glue.py`). A view window in its own process, and a keeper
  using `EVENT_OBJECT_LOCATIONCHANGE` and one `DeferWindowPos` batch: VS Code
  followed 59 of 60 programmatic drag steps, median 4 ms, worst 22 ms. Hiding
  on minimize worked. The rest was muddled by **Ember Pane**, the user's own
  window manager, which tiled the view to one zone and VS Code to another. It
  also explains the test windows that moved to the right half in spike 7.
- A window property set with `SetPropW` on another process's window can be read
  by a third process. `Multivy.Instance` is how a window manager could tell
  Multivy's windows apart from the user's own windows of the same app.
- **R9, window managers, without any coupling** (`r1_glue.py` again). The
  keeper adds `WS_EX_TOOLWINDOW` to each instance window as it appears. Ember
  Pane, running as usual, then left VS Code and Character Map where the keeper
  put them, and kept tiling the view window itself. VS Code, which draws its
  own title bar, looks unchanged. Drags again followed within 4 ms (worst
  13 ms). A smaller view, minimize and restore all kept the apps in the view.
  Not covered: stacking when the user activates the view (the test process
  couldn't take the foreground), and a real drag by the user.
- **R2, hiding and showing** (`r2_hide.py`). The Unity Editor (probe project,
  bridge on), VS Code and a dialog, all in a job and marked as tool windows:
  50 cycles of `SW_HIDE`, then `SW_SHOWNA` bottom-first. No problems: all
  visible, in place, not hung, the bridge answering with no stall. Showing took
  about 12 ms. Afterwards the editor drew fully, compiled on `refresh` and quit
  through the bridge. As a tool window, the editor's title bar is the thin
  kind, with only a close button.

# M3: launch rules, as built (`m3_*.py`)

- **Z-order from a background process.** Windows ignores `SetWindowPos(...,
  HWND_TOP, SWP_NOACTIVATE)` from a process that isn't the foreground when the
  window would go over the foreground window. The call succeeds, but nothing
  moves (`m3_raise.py`). Inserting the window right after the window above the
  foreground window works, and so does moving the foreground window itself
  down under another window: it keeps the foreground.
- **New windows open under the view.** An app the host starts without the
  foreground (WMI) opens its window behind the foreground window, often
  Multivy's. The folder view even took the foreground for a moment, and then
  Multivy's window was on top again with no foreground event seen
  (`m3_foreground.py`). Ember Pane's frame layer, kept directly above the
  window it tiles, came back over the instance window after each insert.
  Generic fix in the keeper: the order is checked on every foreground change
  and twice a second. While the user is in the view, the view's window steps
  down under the instance's windows (`m3_zorder.py`: the folder view stayed
  above, the Unity menu's popups above both).
- **The Unity Editor and `WM_CLOSE`.** Idle, it closes in 4–10 s
  (`m3_unity_stop.py`). About 27 s after starting, still loading, it let the
  request go by. After 60 s it was ended, and the next start showed a dialog.
  Repeating `WM_CLOSE` every 10 s, then the bridge's `quit`, fixed it: later
  stops took 2–6 s.
- **A dead process can still look alive.** `OpenProcess` by id still succeeds,
  with the same start time, while anyone holds a handle to an exited process
  (the editor's helpers do). "Still running" needs a wait on the handle too.
- **UI Automation and a modal picker.** While `IFileOpenDialog::Show` runs
  inside a WinUI click handler, UI Automation can't reach the UI process at
  all (timeouts, even for the dialog's own controls). The test drives the
  picker with window messages instead. Users are unaffected.
- **The editor's ports on the command line** (`-multivy-editor-port`,
  `-multivy-port`) work for the editor bridge, and are read by Play mode's
  bridge in the editor too. No environment variables needed, which through WMI
  would mean building the whole environment block.
- **Hub's own background start** is `"Unity Hub.exe" -- --silent` (seen in the
  Hub process an editor started in spike 9). That is what Multivy uses to start
  Hub outside an instance before an editor.

# M3.5: every program (`m35_*.py`)

- **Packaged apps through `IPackageDebugSettings`.** With debugging enabled for
  the package, `ActivateApplication` makes Windows start the app suspended and
  run the "debugger" command with `-p <pid> -tid <thread>` appended. Multivy's
  `--adopt` put Paint in a job and resumed it. Paint ran normally, in the job,
  with its window kept in the view.
- **A process in a job joins another only if that one is empty.** Windows puts
  packaged apps in a job of its own. `AssignProcessToJobObject` into an
  instance job that already held processes failed with error 5. Into a fresh,
  empty job it works, so each packaged app gets one (`<id>.<n>`).
- **`ActivateApplication` returns before the debugger has run.** The host saw
  an empty new job, released it, and the debugger then found no job. The start
  now waits (up to 10 s) until the process is in.
- **Classic UWP apps** (Calculator) fail activation with a debugger set:
  `0x80073D07`, `ERROR_SYSTEM_NEEDS_REMEDIATION` ("an error in a system
  binary"). They start normally and are reported. Their window is
  `ApplicationFrameHost`'s anyway.
- **Console programs:** `conhost.exe cmd.exe` gives the classic console window,
  owned by conhost in the job. No Windows Terminal window appeared.
- **Edge with `--user-data-dir`** ran in the instance as a separate browser
  while the user's Edge ran.
- **`explorer.exe` started in an instance** hands its window to the shell's
  explorer and quits: reported as an escape, brought in, followed the view,
  given back when the instance stopped.
- **Dragging in:** `EVENT_SYSTEM_MOVESIZESTART/END` arrive for every window. A
  move (size unchanged) ending with the pointer over a shown view is a drop
  there. The test raised the events with `NotifyWinEvent` and parked the
  pointer briefly, as a real drag would leave it. Ember Pane tiles a new window
  into the zone it opens in, and a window dropped on the view is a tool window
  from then on, so Ember Pane leaves it.
- **An editor stopped while still busy** (27 s after it started, loading)
  ignored `WM_CLOSE` for 60 s and didn't answer `quit` on its bridge; it was
  ended after 80 s. The next start and stop were normal.

# M3.6: saving and restoring (`m36_*.py`)

- **Freezing an instance (`NtSuspendProcess`) is unsafe.** Even with all its
  windows hidden, UI Automation's walk of the desktop waited for ever on the
  frozen apps, and asking a frozen window about itself waited too. A tooltip
  that was up when the app froze stayed on screen, frozen. Programs that send a
  message to every window and wait for answers would hang the same way. *Pause*
  now caps the instance's jobs at 1% of the processor instead: a paused app
  answered a message in 0.5–1.7 s, and desktop-wide UI Automation took 12–16 s
  instead of hanging.
- **A window manager snaps a dropped window into its zone**, tool window or
  not. Ember Pane moved a just-placed instance window three times within 1.5 s.
  The keeper now holds a place just given (a drag's end, a restored place) for
  2–3 s, and puts the window back there rather than only inside the view. After
  three tries it was left where it belonged.
- **`EditorSceneManager.SaveOpenScenes` on an untitled scene** opens Unity's
  Save Scene dialog and waits. *Stop* used to close every window of the
  instance, dialogs included, which cancels them. It now leaves dialogs to the
  user.
- **Test hygiene:** the end-to-end scripts drive Multivy on the user's own
  desktop and take the foreground and the keyboard focus. The user noticed
  ("taking over the text cursor focus all the time"). UI tests need a desktop
  of their own.

# The test harness (`spike/harness.py`)

- **The suite runs on a hidden desktop of its own.** Test scripts started there
  (`STARTUPINFO.lpDesktop`) pass the desktop on to Multivy's host and UI, and
  UI Automation works there (its root is the calling thread's desktop). A
  desktop nobody sees has no foreground, keyboard focus or mouse, so nothing
  reached the user's. All nine end-to-end tests pass there, the Unity Editor
  included.
- **WMI ignores `Win32_ProcessStartup.WinstationDesktop`.** With it set to the
  hidden desktop (`Put` returned S_OK), the started app still landed on
  `Default`. Off the user's desktop, Multivy now starts apps with
  `CreateProcess` on its own desktop instead.
- **`AppWindow.IsShownInSwitchers` throws** (`E_NOTIMPL`) where there is no
  shell taskbar. The flyout set it unguarded, which ended the UI on the hidden
  desktop. It would have done the same while Explorer restarts. Now guarded,
  and the UI writes any exception nothing caught to the trace before ending.
- **NavigationView, selection through UI Automation:** `args.SelectedItem()`
  wasn't the `NavigationViewItem`, so *New instance* showed the empty page. A
  screen reader's selection would have hit the same. `SelectedItemContainer()`
  is reliable.
- **Hand-off detection** counted any new process in the instance as "the start
  left something behind". Edge starting helpers at that moment hid a
  single-instance hand-off. Only the started process's own children count now.
- **Edge started with `CreateProcess`** hands over to a child process and
  quits. The reopen list now follows that child instead of forgetting Edge.
- **On a hidden desktop** the Unity Editor closes only through the bridge's
  `quit`: *Stop* took about 80 s.

# M4: the MCP server (`m4_*.py`)

- **A real MCP session from inside an instance works.** A client started from
  the instance's taskbar starts `Multivy.exe --mcp`, which lands in the
  instance's job and finds its instance by that. Everything was driven through
  JSON-RPC on stdio, Unity included: `refresh`, `play`, the game's `ui`, a
  picture from the game's camera, `stop`.
- **UI Automation `Invoke` on a button that opens a modal dialog** doesn't
  return until the dialog closes. The tools act from a thread of their own,
  with a time limit.
- **A dialog closes a moment after its button is pressed:** `answer_dialog`
  waits up to 2 s before saying whether it went.
- **Test runs clashed with the user's on Unity bridge ports:** both started at
  47810. A test run (`MULTIVY_DATA`) now starts at 48810. Only then can the
  harness ask leftover test editors to quit through their bridges (never the
  user's), instead of ending them, which made the next start ask about scene
  backups.
- **Settings > AI wrote the switch back:** it read `settings.json` before the
  host had written it, which flipped the switch back. Now it doesn't read the
  file back.
- **pywinauto's direct search** (`child_window(auto_id=...)`) misses WinUI
  elements scrolled out of a ScrollViewer, while `descendants()` finds them.
  The tests use the latter on long pages.

# M5: the test desktop (`m5_tests.py`)

- **A test desktop per instance works end to end.** Through a real MCP client
  in an instance, Character Map, a message box and the probe project's Unity
  player ran on `Multivy.Test.i1.Test`. None of them reached the harness's
  desktop or the user's. Each was in the instance's job, and was seen,
  captured, read through UI Automation, answered and closed there.
- **Window handles of another desktop need that desktop open.** A process with
  no open handle to the desktop gets `ERROR_INVALID_WINDOW_HANDLE` (1400) from
  `GetWindowThreadProcessId` for its windows, even though listing them worked
  while the handle was open. With a handle held, any thread can use them.
  Multivy's host, server and UI each keep one open.
- **Messages, `PrintWindow` and UI Automation** reach another desktop's windows
  from a thread put there (`SetThreadDesktop`, on a new thread with no windows
  yet). A UI Automation object made on that thread kept working from later
  threads on the same desktop.
- **DPI:** a window Windows scales up (pythonw's message box at 150%) reports
  its scaled size to a DPI-aware caller, but `PrintWindow` draws it unscaled,
  so two thirds of the picture were black. Captured in the window's own DPI
  mode, it fits.
- **The bridge's port:** `-multivy -multivy-port 48900` made a player listen on
  47811, the default and the first instance's Play-mode port, because the
  bridge took whichever of the two it met first. The bridge now prefers
  `-multivy-port` (0.2.1), and Multivy puts the port first for older builds.
- **Take over in a test run** only logs the switch. The bar appeared on the
  test desktop with *Back*. The watchdog ended it when the instance stopped.

# Hands-on, on the user's desktop (2026-11-13)

- **Windows 11's File Explorer starts apps in a job object.** Multivy started
  from File Explorer (or from a tool's terminal) runs inside one, and so does
  everything it starts with `CreateProcess`. A process in a job can't then join
  the instance's job, which already holds processes ("access denied"), so
  every test run failed. The harness never showed this. Test runs are now
  started with `CREATE_BREAKAWAY_FROM_JOB` when Multivy is in a job.
- **Windows' sign-in ("Pick an account", "Work or school account")** is
  `Microsoft.AAD.BrokerPlugin.exe` inside an `ApplicationFrameWindow` that
  File Explorer hosts. The frame is created, shown, given the foreground, then
  uncloaked. Its content arrives about 0.15 s later. It is brought in by the
  general rule: a new window from outside, given the foreground after a click
  in an instance.
- **The click must be read when it happens.** The click that starts a
  sign-in is on a button in VS Code's dialog, and that dialog closes at once.
  Looked up later, the window was gone, the click counted as "elsewhere", and
  the sign-in stayed outside. The input hook now records the clicked process
  at the press. The focus guard and the escape check had the same weakness.
- **Dropping a window on the view needs Shift held.** A plain move across the
  view took the user's Snipping Tool into the instance.
- **Following a drag:** `DeferWindowPos` waited for each app (VS Code) to
  handle its move, and the instance's windows were stacked again on every
  step. Moves are now asynchronous (`SWP_ASYNCWINDOWPOS`, `SWP_NOSIZE` for a
  pure move), and stacking is left to the foreground event and the 500 ms check.

# R10: owned windows in place of tool windows (`r10_owned.py`)

Tool windows left apps with a standard caption with only a small close
button, and the user wants apps to look the same in Multivy. An owner does what
the tool-window flag did: Windows' taskbar and Alt+Tab skip owned windows, and
so do window managers (Ember Pane's own rule: a window with an owner is
ignored, just like a tool window). On the hidden desktop, System Information and
Character Map were each owned by a hidden window in another process:

- `SetWindowLongPtr(GWLP_HWNDPARENT)` from another process works (error 0), and
  `GW_OWNER` reads it back. The style is untouched and the caption is the
  ordinary one, with minimize, maximize and close.
- The apps answer. Their own maximize (to the monitor) and minimize (to a stub
  at the bottom-left, as a window off the taskbar does) work, as does restore.
- **The owner window closed, or its process killed: the app's window stays**,
  visible and answering, with no owner. A Multivy crash doesn't take the apps
  with it.
- Owned again, and given back (owner 0), both work.

Multivy gives each instance window an owner of its own, on a thread of its own,
because an owner in another process joins the owned window's thread to its
input. In `m2_fullscreen.py`, VS Code is owned by a `Multivy.Owner` window and
is not a tool window.

# Spike C1: agent cursors (`c1_cursors.py`, `c1_target.py`, `c1_probe.py`, 2026-12-19)

Each AI agent gets a visible cursor of its own over its instance's view, and
clicks at a point without the real mouse. Run on the harness's hidden desktop:
`python harness.py c1_cursors.py` (21 of 21 checks pass). Screenshots are in
`out/c1/` (put together from each window's PrintWindow, with the cursors
blended in at their real place and z-order).

- **The cursor is a small window per agent:** `WS_EX_LAYERED | TRANSPARENT |
  NOACTIVATE | TOOLWINDOW`, `WS_POPUP`, drawn with per-pixel alpha
  (`UpdateLayeredWindow`): an arrow in the instance's colour and a name tag
  ("Claude · Ashen Souls"), and a ring while it presses. A small window per
  cursor, not an overlay over the whole view: moving it is a `SetWindowPos`
  (median 1.6–2 ms a frame, max ~11 ms; a 260 ms glide is 16 frames).
- **Z-order:** placed with `SetWindowPos` just below the window directly above
  the view (stepping over other cursors), so it is above its view and below
  every other window above it: the user's window covered it, and covered it
  while it moved over the overlap. Two agents' cursors both stayed just above
  their own views. Kept by placing again on every move; Multivy's keeper should
  do it on its z-order events too.
- **Hit tests go through it:** `WindowFromPoint` and UI Automation's
  `ElementFromPoint`, at a point under the cursor's name tag, found the app
  (`C1Canvas`), not the cursor.
- **No focus taken:** the foreground and every app's active window were the
  same before and after. **But a UI Automation action moves keyboard focus
  inside the app it acts on** (the clicked button got the focus, as with a real
  click). The user's window, never acted on, kept its focus. So "an agent waits
  while the user works in that app" is needed for every action, not only for
  typing.
- **`pointer_click(x, y)`:** the cursor glides there; the point must be in the
  view, and `WindowFromPoint`'s root must be the view's window (a point covered
  by the user's window was refused, and the user's window got nothing); then
  `ElementFromPoint` and the first of Invoke / Toggle / SelectionItem /
  ExpandCollapse on the element or its windowless ancestors (never climbing
  past an element with an HWND of its own); else posted
  `WM_MOUSEMOVE/LBUTTONDOWN/UP` to the window at the point; else, for windows
  that read the real pointer (WinUI's `DesktopChildSiteBridge`, Chromium,
  Unity), a refusal that says so.
  - Win32 buttons and a checkbox: through UI Automation. A custom-drawn canvas:
    posted messages, received at the right client point.
  - WinUI 3 (Multivy's own window): a nav item was selected
    (`SelectionItem`) and its page opened. A text box was refused (no posted
    clicks into WinUI); focusing text is `ui_set_value`'s job.
  - ElementFromPoint: median 3–5 ms, max 13 ms.
- **Two agents at once,** each in its own thread and view, 10 clicks
  interleaved: each view got exactly its own agent's clicks, in order.
- **A window dies with the thread that made it:** agent B's cursor vanished
  when its thread ended. Multivy needs one long-lived cursor thread (in the
  host), not one per MCP request.
- **UI Automation's Invoke on a Win32 button makes the app wait 2 s**
  (`c1_probe.py`, hidden desktop): the app saw the click 2025 ms after the
  call. `LegacyIAccessible.DoDefaultAction` on the same kind of button: 7 ms;
  posted `BM_CLICK`: 7 ms; posted mouse down/up: 13 ms. Multivy's own
  `ui_invoke` and `answer_dialog` (`Mcp/Tools.cpp`) try Invoke first, so a
  `#32770` dialog's buttons most likely take 2 s each today. Not yet measured
  on the user's desktop.

Not tried yet: the editor bridge sending pointer events to Unity Editor panes
(Scene view, Hierarchy); the cursor over a view on the real screen while the
user drags, snaps and moves the view (desktop-only, ask first); DPI changes
between monitors; fading an idle cursor.

# Spike C2: an agent's cursor in the Unity Editor's panes (`c2_editor.py`, `c2_PointerProbe.cs`, 2026-12-19)

The editor bridge (0.3.0) got `windows`, `pointer` and `selection`: mouse events
built as `Event`s and sent with `EditorWindow.SendEvent` to the pane under a
screen point, never the real mouse. A throwaway project (scratchpad,
`MultivyPointerProbe`, created in batch mode in 4 min) with three cubes and the
Scene view looking straight at them, the editor on the harness's hidden
desktop: 6 of 6 checks pass. **The panes take the events although the editor
doesn't draw while hidden.**

- **`windows`:** the panes that are showing (a tab behind another one, as the
  Scene view behind the Game view in the default layout, is left out: its dock
  area's `actualView` is another window), rects in points × `pixelsPerPoint`
  (1.5 here) = screen pixels. A point's local GUI coordinate is the point minus
  `EditorWindow.position`: right in both panes tried.
- **Hierarchy:** clicks selected the row under them (rows 18 pt; the row's
  objects Probe A, B, C at +64, +82, +94 pt).
- **Scene view:** a click on each cube picked that cube (SendEvent reports the
  events as not used, but picking happens), and a mouse drag drew a selection
  rectangle that selected the two cubes inside it.
- **A mouse drag in the Hierarchy hangs the editor.** The tree starts the
  system's drag and drop (DoDragDrop), which waits for the real mouse button;
  the editor's main thread stopped and the log with it. So the bridge never
  sends a mouse drag to the Hierarchy or the Project window: `drag` there runs
  as `drop`: a click selects at the start point, then Unity's own
  `DragUpdated` / `DragPerform` / `DragExited` go to the pane at the end point,
  with `DragAndDrop.objectReferences` set. Probe C dropped on the middle of
  Probe A's row was parented to it. Near a row's top or bottom edge a drop
  inserts above or below instead (the first try dropped at the top edge, and C
  stayed at the root).
- Not tried: the editor on the user's desktop (where working editors run: it
  should behave the same, and it draws), floating windows and popups over a
  dock area, the Inspector's fields, the Project window, monitors with
  different scales (the bridge uses the editor's one `pixelsPerPoint`).

Also on 2026-12-19, the suite (`harness.py --all`) after the `Native/Uia.h`
change: 8 passed. 5 failed on the environment, not the change: VS Code didn't
start in `m2_e2e`, `m2_fullscreen` and `m36_e2e` (an update waiting for the
user's running VS Code to close: `new_Code.exe` and `updating_version` in its
folder, as in spike 3), and `m3_e2e` and `m3_new` need spike 9's
`MultivyProbe` project, deleted with that session's scratchpad.

### M5.5 in the app (`m55_cursors.py`)

All checks pass on the hidden desktop: UI Automation clicks with the cursor
over the button, a scaled screenshot point (`image_width`), posted messages
on a custom-drawn canvas (click and drag land on the exact pixel), `pointer_move`,
a refused spot outside the window, `ui_invoke` moving the cursor,
`user_activity`, and no cursor once the switch is off.

Two test-side lessons:

- When the shell that runs the harness is itself in a job (an editor's
  terminal), a test's child inherits that job, and `AssignProcessToJobObject`
  into an instance's job fails with access denied. The instance's jobs are
  outside that tree because the launcher starts apps with
  `CREATE_BREAKAWAY_FROM_JOB`. Tests now start such helpers through
  `h.popen_for_job` (suspended, breaking away when allowed). `m55_cursors.py`
  starts its target app as a pin instead, as a user would.
- `c1_target.py`'s canvas has a border, so its client area starts one
  pixel inside it. Aim through the canvas's own client origin.

The UI's startup crash seen while writing this test (0xc0000374, heap
corruption in ntdll) didn't come back after a clean rebuild of Multivy and
Multivy.Core (three harness runs since). It looks like stale objects from an
incremental build after the header changes.
