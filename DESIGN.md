# Multivy — design

Multivy (Swedish *vy*, "view") gives AI agents their own place to work on the
user's PC, so that the windows they open and the focus they take don't
interrupt the user. Each **instance** is a development environment, for example
one per game: the Unity Editor and VS Code with Claude Code, plus the games and
apps the AI runs to test its work. It runs as the user, needs no extra Windows
account and no virtual machine, and costs almost nothing beyond the apps
themselves.

Multivy looks like Windows Settings and lives on the taskbar like Kabelpost and
Astro Dimmer. Its instances appear in the left-side navigation. Each one can be
used in the main window, in a window of its own, or full screen.

How the approach was chosen, and what each experiment showed, is in
[spike/FINDINGS.md](spike/FINDINGS.md). This document records what was decided
and how it will be built.

## Contents

1. [Goals and non-goals](#1-goals-and-non-goals)
2. [How an instance keeps out of the way](#2-how-an-instance-keeps-out-of-the-way)
3. [The user's workflow](#3-the-users-workflow)
4. [Technology](#4-technology)
5. [Processes](#5-processes)
6. [Solution layout](#6-solution-layout)
7. [Instances](#7-instances)
8. [User interface](#8-user-interface)
9. [The window keeper](#9-the-window-keeper)
10. [The focus guard](#10-the-focus-guard)
11. [Launching apps](#11-launching-apps)
12. [The test desktop](#12-the-test-desktop)
13. [Unity bridge](#13-unity-bridge)
14. [MCP server](#14-mcp-server)
15. [Settings and storage](#15-settings-and-storage)
16. [Security and privacy](#16-security-and-privacy)
17. [Packaging and distribution](#17-packaging-and-distribution)
18. [Milestones](#18-milestones)
19. [Risks to prove early](#19-risks-to-prove-early)

---

## 1. Goals and non-goals

**Goals for v1**

- Any number of named **instances**, each listed in the main window's left-side
  navigation and in the tray flyout.
- An instance can be shown in the main window's content area, in a window of
  its own, or full screen. In every mode, the user can **use its apps fully and
  live**, including the Unity Editor. The user can keep a video playing beside
  it and nothing in the instance gets in the way.
- A new instance shows only a **taskbar** with the user's pinned apps (Unity,
  VS Code, File Explorer and so on). Anything started from it opens in that
  instance, and so does anything those apps start.
- Windows from an instance never land on the user's side of the screen, and
  never take the keyboard focus from the user's own windows.
- The AI never uses the real mouse or keyboard. It works through UI Automation,
  window capture and the Unity bridges, all offered by Multivy's MCP server.
- Games and apps the AI runs to test its work run on a hidden **test desktop**
  where they can't be seen or heard unless the user looks.
- Ships in the Microsoft Store (MSIX), and as a per-user installer and a winget
  package.

**Not in v1**

- A security boundary. Instances run as the user, with the user's files and
  network. Multivy keeps the AI *out of the way*, not *out of reach* (§16).
- Extra Windows accounts, virtual machines and Windows Sandbox. All were ruled
  out because of cost and setup.
- A second Windows session. The only way on Windows 11 Pro is patching
  `termsrv.dll` (RDP Wrapper), which breaks the licence terms, is flagged by
  antivirus and breaks with Windows updates.
- Instances that span several monitors. An instance's view is on one monitor at
  a time.
- Other operating systems.

## 2. How an instance keeps out of the way

The experiments found one rule that decides everything: **in a Windows
session, only the desktop on screen gets real input, and the Unity Editor only
draws while its desktop is on screen.** A window can't be a live, usable view
of a hidden desktop (spikes 2–4). Switching the whole screen to the instance
when the user clicks into it works (spike 7), but then the rest of the screen
freezes, which fails the "video beside it" test.

So an instance's apps live in two different places, depending on who uses them:

| | **Working apps** | **Test runs** |
| --- | --- | --- |
| What | Unity Editor, VS Code, a terminal, the user's tools | Built game players, the user's Store apps under test, anything the AI starts only to check its work |
| Where | The user's own desktop, inside Multivy's window area | A hidden desktop per instance (§12) |
| Used by | The user and the AI | The AI. The user can watch, or take over full screen |
| How the AI drives them | UI Automation and the editor bridge | UI Automation, the runtime bridge, window capture |
| Why it doesn't disturb | The window keeper (§9) and the focus guard (§10) | It's not on screen at all |

The working apps are ordinary windows on the user's desktop, so they draw and
take input normally. Multivy does four things to keep them in their place,
all proven in spike 8 (the user watched YouTube on the other half of the screen
and "wasn't annoyed by anything"):

1. **Ownership.** Everything an instance starts is in the instance's **job
   object**, and so is everything those processes start.
2. **Placement.** Instance windows are kept inside the instance's view, and a
   new window or dialog that opens elsewhere is moved into it.
3. **Focus.** When an instance window takes the foreground without the user
   having clicked it, the foreground goes straight back.
4. **Taskbar.** Instance windows are owned by a hidden window of Multivy's:
   off the user's taskbar and Alt+Tab, and left alone by window managers, while
   looking as they do outside. The instance has its own taskbar.

## 3. The user's workflow

1. **Create an instance.** In the main window, choose *New instance*, name it
   ("Ashen Souls"), and optionally pick a Unity project or a folder. The
   instance appears in the left-side navigation. It is empty apart from its
   taskbar.
2. **Open the tools.** Click Unity on the instance's taskbar and pick the
   project, then click VS Code. Both open inside the view. VS Code has its own
   profile in each instance, so it doesn't mix with the user's own VS Code.
3. **Hand over to the AI.** Start Claude Code in the instance's VS Code. It
   finds Multivy's MCP server, and Multivy's section in the project's
   `CLAUDE.md` tells it how to work: refresh and compile through the editor
   bridge, run tests, play the game on the test desktop, never touch the real
   mouse.
4. **Do something else.** Move the main window aside, open the instance in its
   own window on half the screen, or close the view. The instance keeps running.
   Dialogs and new windows stay inside it, and nothing takes the focus.
5. **Look in.** The tray flyout shows every instance, with a mark on any that
   has a dialog waiting. Click one to open it in its own window. Use it
   directly: click in the editor, type in VS Code. Click *Full screen* for more
   room.
6. **Finish.** *Stop instance* closes its apps cleanly (the Unity Editor is
   asked to quit first, so it won't offer to recover scene backups next time).
   The instance stays in the list and can be started again later, reopening the
   same project and folder.

## 4. Technology

Multivy follows Kabelpost: **C++/WinRT on WinUI 3** (Windows App SDK), the
hybrid CRT from `Directory.Build.props`, an MSBuild solution (`.slnx`) and a
`build.ps1` driver. Minimum OS: Windows 10 1809. The Unity bridge is a C#
package for Unity 6.

| Need | Choice | Why |
| --- | --- | --- |
| Which processes belong to an instance | **Job objects**, one per instance, named so they survive a host restart | Children join automatically (VS Code's helpers, Unity Hub, an agent's terminal commands) |
| Noticing new windows and focus changes | `SetWinEventHook` (out of context): `EVENT_SYSTEM_FOREGROUND`, `EVENT_OBJECT_SHOW` | No DLL injection into other apps |
| Knowing what the user clicked | A low-level mouse hook (`WH_MOUSE_LL`) on its own thread | Needed to tell the user's clicks from focus theft (spike 8) |
| Giving focus back | `AttachThreadInput` + `SetForegroundWindow`, then a self-pressed F24 hotkey, then `SwitchToThisWindow` | Measured in spike 8 |
| Taking windows off the taskbar and out of window managers' hands | An owner (`GWLP_HWNDPARENT`): a hidden window of Multivy's, one per instance window, each on its own thread | Respected by Windows and by tiling tools alike, and the window keeps its own title bar (spike R10; tool windows before, spike 9) |
| Capturing windows | `PrintWindow(PW_RENDERFULLCONTENT)` | Works on hidden desktops too (spikes 1, 3, 6) |
| Driving apps | **UI Automation** (COM, `IUIAutomation`) | Works for WinUI 3, Win32 and VS Code; no real input |
| Hidden test desktops | `CreateDesktop`, `STARTUPINFO.lpDesktop`, `SetThreadDesktop`, `SwitchDesktop` | Spikes 1–7 |
| File Explorer inside an instance | **`IExplorerBrowser`** hosted in Multivy's window | Folder windows of `explorer.exe` escape the job (spike 8) |
| Unity | **`com.multivy.bridge`** (built, 0.3.0), loopback TCP, line-delimited JSON | Spike 5 |
| JSON, settings, `Link`, flyout placement | Kabelpost's / Astro Dimmer's own code | Already exists |
| MCP | **Own minimal JSON-RPC over stdio**, as in Kabelpost | Same reasons as Kabelpost |

## 5. Processes

Kabelpost's split: a small Win32 host that is always running, and a WinUI
process that exists only while a window is open. Both are the same
`Multivy.exe`, started with different switches.

```
              ┌───────────────────────────────────────────────┐
              │ Host  (Multivy.exe)       plain Win32          │
              │  • tray icon + attention badge                 │
              │  • instances: jobs, launching, stopping        │
              │  • window keeper + focus guard (hook thread)   │
              │  • test desktops                               │
              │  • the only writer of settings and instances   │
              └────▲─────────────────────────────▲─────────────┘
       Link (WM_COPYDATA, JSON)                  │ Link
                   │                             │
   ┌───────────────┴───────────┐      ┌──────────┴──────────────────────┐
   │ UI  --ui      WinUI 3     │      │ MCP  --mcp   (multivy-mcp.exe)  │
   │ main window, instance     │      │ stdio JSON-RPC, started by the  │
   │ windows, tray flyout      │      │ AI's client inside an instance; │
   │                           │      │ UIA, capture, Unity bridges     │
   └───────────────────────────┘      └─────────────────────────────────┘
```

- **Host** starts with Windows. It owns the instances' jobs, launches every app
  (so that, being a background process, it passes no foreground rights on to
  them; spike 8), runs the window keeper and the focus guard, and owns the test
  desktops. All window placement is done here, so only one process ever moves
  an instance's windows. The low-level mouse hook gets a thread of its own, so a
  busy host can't make the user's mouse lag.
- **UI** (`--ui`) starts when the user opens the main window, an instance window
  or the flyout, and exits when they all close. It never moves instance windows
  itself. It tells the host where each instance's view is (its screen rectangle,
  the window it belongs to, and whether it's visible). The host places the
  instance's windows there and keeps them in step.
- **MCP** (`--mcp`) is started by the AI's MCP client (Claude Code in the
  instance's VS Code) through the app execution alias `multivy-mcp.exe`.
  Because that client runs inside the instance, the MCP process is in the
  instance's job, and the host uses that to know which instance is asking.
  Window capture, UI Automation and the Unity bridges run in the MCP process
  itself. For the test desktop it uses a thread attached there with
  `SetThreadDesktop` (as in spike 7). Launching, stopping and anything that
  changes an instance go through the host.

Closing the UI or a view never stops an instance. If the host itself stops or
crashes, the instances' apps keep running. The jobs are named per instance,
and the host reopens them when it starts again. Windows drops a job's name once
no process holds a handle to it, even with processes still inside, so the host
puts a copy of the job's handle into each process it starts (`DuplicateHandle`);
the name then lasts as long as any of them runs (§19, R3).

## 6. Solution layout

Mirrors Kabelpost:

```
Multivy.slnx
Directory.Build.props        hybrid CRT, shared by every project
build.ps1                    Debug/Release, x64/ARM64, -Installer, -Zip, -Store, runs tests
src/
  Multivy.Core/              platform-independent, fully unit-tested
    Instances/               instance model, persistence, launch rules (§11)
    Guard/                   focus guard decisions: a pure function over an event stream (§10)
    Layout/                  view geometry: fitting, maximize-in-area, frame/border arithmetic
    Mcp/                     JSON-RPC, tool schemas, results
    Bridge/                  Unity bridge protocol client
    Settings, Json
  Multivy/                   the exe
    Host/, Ui/, Mcp/         one folder per process role
    Native/                  Job, WinEvents, MouseHook, Foreground, TaskbarList, Desktop
                             (hidden desktops), Capture, Uia, ExplorerBrowser, Launch,
                             UnityHub (projects and editors)
    Strings/<lang>/, Themes/, Controls/, Assets/
unity/
  com.multivy.bridge/        the Unity package (C#), versioned on its own
spike/                       the Python prototypes behind FINDINGS.md, kept until M4 replaces them
tests/
  Multivy.Tests/             Core tests in Kabelpost's style
  apps/                      small test apps that misbehave on purpose (dialogs, focus theft,
                             new windows), like spike/provoke.py
packaging/store, packaging/winget, installer/Multivy.iss
site/                        website + privacy page
```

The focus guard's decision logic lives in Core as a pure function from
(event, recent clicks and keys, window facts) to a decision. That keeps its
rules unit-testable against recorded event sequences, such as the logs from
spike 8.

## 7. Instances

An instance is:

| Field | Meaning |
| --- | --- |
| `id`, `name`, `color` | Shown in the nav, the flyout, the view's title bar and the instance taskbar |
| `folder` (optional) | The main folder: a Unity project, a repo. Used as the default for VS Code, the terminal and the folder view |
| `taskbar` | The pinned apps shown on its taskbar. A new instance starts from the user's own taskbar pins (§11) |
| `reopen` | What was open when it was stopped (VS Code folders, the Unity project, folder views), reopened on start |
| `ports` | Its Unity bridge ports (§13) |
| `vscodeProfile` | `instances\<id>\vscode`, its own VS Code user data directory (§11) |

**States**

- **Stopped**: nothing running. Shown dimmed in the nav and flyout.
- **Running**: its job has processes. It may be **shown** (in the main window,
  in its own window, or full screen) or **hidden** (no view open). Hidden
  instances keep working.
- **Needs attention**: running, with a modal dialog waiting in it or on its test
  desktop. A dot on its nav item and on the tray icon.

**Stopping** asks each app to close with `WM_CLOSE`, so the user's editor asks
about unsaved changes as it would on its own. The request is repeated every 10
s: an editor still loading a project lets the first one go by (M3). An idle
Unity Editor closes in 4–10 s. Apps get 10 s, the Unity Editor 60 s. After
that, an editor still running is asked through its bridge's `quit`, which exits
it cleanly, so it won't offer to recover scene backups next time. It gets
another 20 s, then the job is terminated. While a dialog that blocks closing
is waiting (unsaved changes), nothing is ended: the dialog is the user's to
answer, and the instance shows *needs attention* meanwhile.

**Start** reopens what was open: each app started in the instance is kept in
its `reopen` list, with what it opened (the folder, the Unity project), and is
dropped when the user closes it while the instance runs on. Apps that end
because the instance stops stay on the list. Starting a single app in a stopped
instance leaves the list alone.

An app whose process ends may still be open in another one: a launcher that
handed over, a restart, or a second start passed to a first copy that was
still closing. VS Code did the last, and the list lost it.
- The entry keeps the program it started. It moves to a process of that
  program in the instance that has a main window there and that no other
  entry stands for, the ended process's own child first.
- An entry is dropped only once its process has been gone for 10 s with
  nothing taking its place.
- Picking "the earliest child" alone wasn't enough: with Chromium and
  Electron apps that is often a helper process, which goes too.

**Saving and restoring** (M3.6). There are three levels:

- *Multivy closed*: the instance's apps run on, and the host takes them back
  when it starts again (§5).
- ***Stop*, then *Start*** (survives a restart of the PC): each app saves its
  own state as it closes, and *Start* reopens it with:
  - its main window **where it was in the view**: filling it, or at the same
    place from the view's corner. That is noted at *Stop*, and every 15 s, so
    it survives Windows shutting down without a *Stop*;
  - the **folder view at the folder it had reached**;
  - **browsers restoring their last session**: `--restore-last-session` for
    Chromium, `browser.startup.page = 3` in the instance's Firefox profile.

  VS Code and Unity restore their own state (open files, the last scene).
  *Stop*'s menu has **Save Unity scenes, then stop**: the editor bridge's
  `save` first (up to 2 minutes, as an untitled scene asks for a name), then
  the usual stop. *Stop* never closes an instance's dialogs; they are the
  user's to answer.
- ***Pause*, then *Resume*** (until the PC restarts): *Pause* hides every
  window of the instance's apps, the kept ones and any tooltip or menu that is
  up. It then holds the instance's jobs to **1% of the processor** (a hard CPU
  rate cap) and empties their working sets, so Windows takes the memory back.
  The apps stay open, connections and all, and *Resume* lifts the cap and shows
  the windows where they were. They are throttled, **not frozen**: a frozen
  app (`NtSuspendProcess`) made anything that walks the desktop through UI
  Automation wait on it for ever, even with its windows hidden. And a program
  that sends a message to every window and waits for each answer would hang on
  it: the user's own apps, not just the instance's. Throttled apps answer, if
  slowly: a message took 0.5–1.7 s, and a UI Automation walk of the desktop
  took 12–16 s in the tests while an instance was paused. The MCP server (M4)
  must leave a paused instance alone.

**When Windows restarts or shuts down.** The host has a hidden top-level
window of its own for `WM_QUERYENDSESSION`, and asks to be told first
(`SetProcessShutdownParameters(0x3FF)`), before the instances' apps. On
`WM_QUERYENDSESSION`, before Windows asks any app to close, it:

- notes where every window is;
- **freezes the reopen lists**: apps closing now weren't closed by the user;
- marks the running instances `wasRunning`;
- gives paused instances their processor back, so their apps can close
  properly instead of being ended;
- releases every instance window as an ordinary, visible window: a "Save
  changes?" in a hidden instance is then seen by the user and by Windows' own
  shutdown screen;
- stands the focus guard down.

The apps are then closed by Windows, as any app is. If the shutdown is
cancelled (`WM_ENDSESSION` with `FALSE`), the windows are taken over again and
the marks cleared. After the restart, Multivy starts in the tray at sign-in,
and **instances set to "Start again after Windows restarts"** (in *Stop*'s
menu, off by default) that were running are started again after 5 s. The
others wait for *Start*. Tested in the harness, by sending these messages to
Multivy's session window (`spike/m37_session.py`); not yet tried through a real
restart.

## 8. User interface

### Main window

Settings-style, like Kabelpost: a title bar, a NavigationView on the left and
content on the right.

```
┌────────────────────────────────────────────────────────────────────────┐
│ Multivy                                                     ─  ▢  ✕   │
├──────────────────┬─────────────────────────────────────────────────────┤
│ ● Ashen Souls  • │  Ashen Souls      ⧉ Own window   ⛶ Full   ■ Stop   │
│ ● WattStrada     │ ┌─────────────────────────────────────────────────┐ │
│ ○ FileSize       │ │                                                 │ │
│                  │ │   (the instance's own windows sit here:         │ │
│ + New instance   │ │    Unity Editor, VS Code, dialogs …)            │ │
│                  │ │                                                 │ │
│                  │ ├─────────────────────────────────────────────────┤ │
│ ⚙ Settings       │ │ ◧ Unity  ⌨ VS Code  🗀 Files  │ ▣ ▣ ▣   Tests ▸ │ │
└──────────────────┴─┴─────────────────────────────────────────────────┴─┘
```

- **Nav items** are the instances (● running, ○ stopped, a dot when it needs
  attention), then *New instance*, and *Settings* at the bottom.
- **Selecting an instance** shows it in the content area. Its apps' real
  windows are placed over the area by the host (§9). Selecting something else
  hides them. They keep running.
- A stopped instance shows a *Start* button and what it will reopen.
- **⧉ Own window** moves the instance into a window of its own. The content area
  then says so, with a button to bring it back. An instance is shown in one
  place at a time.
- **⛶ Full** shows it full screen on the window's monitor, with only the
  instance taskbar. Esc on the taskbar or the hotkey leaves.
- **■ Stop** stops it (§7).

### Instance window

The same view without the nav, with as little of Multivy as can be, so the apps
get the room. Windows' standard-height title bar carries the instance's name,
its status and its buttons as small icons: Tests (while there is something on
the test desktop), back to the main window, full screen, Pause/Resume and
Stop (or Start). There is no header and no taskbar row: the view reaches the
window's edges, 2 px in.

The instance taskbar is a **dock** at the bottom middle, dark and
see-through, like the macOS dock with "automatically hide" on. While an
instance window lies where the dock goes, it comes up over them when the mouse stays
at the view's bottom edge (about 0.15 s), and goes down half a second after
the mouse leaves it, unless one of its menus is open. While none of the
instance's windows is where the dock goes (no windows, or none reaching the
bottom middle; paused; the Tests panel), it stays up. It is a pop-up window
of Multivy's own; to come up over the apps it is top-most while it is up, as
are its menus and tooltips. Full screen it is the same, with *Leave full
screen* in it. Tests hold it up with `MULTIVY_DOCK=up`, since they may not move
the mouse.

It can be snapped, resized and maximized like any window. Maximized or full screen, it is the "full window" mode. Half
the screen is the "small window" mode, and both are equally usable, because
the apps are real windows.

### The instance taskbar

A strip at the bottom of every view:

- **Pinned apps** on the left: the instance's `taskbar` list. A new instance
  starts with the user's own taskbar pins. The user can remove any
  (right-click) and add others with **+**: Unity, the folder view, a Store
  app, or any program or shortcut. A window of the user's own can also be
  dragged onto the view (§11, *Bringing a window in*). Clicking one starts it in the instance using the launch
  rules (§11). Unity opens a project menu first: the instance's own project,
  Hub's latest, and *Open another project…*. VS Code and the folder view have
  *Open another folder…* on right-click.
- **Open windows** in the middle: one button per instance window, as on the
  Windows taskbar. Clicking activates or restores the window. Right-click:
  Close, Move to front.
- **Tests ▸** on the right, when the test desktop has windows: opens the test
  panel (§12).

### Tray flyout

Like Kabelpost's panel, placed with `FlyoutPlacement`:

```
┌──────────────────────────────────────┐
│ Multivy                         ⚙  ↗ │
│ ──────────────────────────────────── │
│ ● Ashen Souls        2 windows    •  │
│   Dialog: "Recover scene backups?"   │
│ ● WattStrada         4 windows       │
│ ○ FileSize           stopped         │
│ ──────────────────────────────────── │
│ + New instance                       │
└──────────────────────────────────────┘
```

- Lists every instance with its state and, when it needs attention, what is
  waiting.
- Clicking an instance opens it in its own window, starting it first if it was
  stopped. ↗ opens the main window, ⚙ opens Settings, and *New instance* opens
  the main window at that page.

### New instance

A page in the main window: name and an optional folder, typed, browsed for, or
picked as a Unity project from Hub's list (§11), which fills in the name too.
The colour comes from the palette, and the taskbar from the user's pins.
*Create* adds the instance to the nav and opens it, empty apart from its
taskbar. If the folder is a Unity project and *Open Unity and VS Code in it
now* is ticked (the default), it opens with both already starting.

### Settings

- **General**: start with Windows, the global hotkey (default `Ctrl+Alt+M`,
  shows or hides the last used instance; it can be turned off), and
  notifications (off by default; a toast when an instance needs attention).
- **Apps**: the launch rules (§11), the Unity editor and Hub locations, and VS
  Code's profile options.
- **AI**: the MCP server's on/off switch, a ready-to-paste client config, the
  permission groups and the activity log (§14), and the `CLAUDE.md` section for
  projects (§14).
- **About**.

19 languages, following the Windows language, as in Kabelpost.

## 9. The window keeper

The host keeps every instance's windows inside that instance's view. Instance
windows remain **top-level windows of their own apps**, never re-parented into
Multivy's window: cross-process `SetParent` joins the apps' input queues, so a
hung Unity Editor would hang Multivy too.

- **Which windows.** A top-level window belongs to an instance when its process
  is in the instance's job. The host keeps a set per instance, updated from
  `EVENT_OBJECT_SHOW` / `EVENT_OBJECT_DESTROY` and a full enumeration on start.
- **The view rectangle.** The UI reports each view's screen rectangle, the
  window it lives in, and whether it is shown. This happens on every move,
  resize, minimize, nav change and DPI change.
- **Placing.** A window whose visible frame (`DWMWA_EXTENDED_FRAME_BOUNDS`)
  isn't inside the view is moved inside it, and shrunk if it's bigger, but only
  if it can be resized. A window of a fixed size (SketchUp's welcome dialog)
  keeps its size, with its top-left corner in the view: shrunk, its content
  was cut off. A
  **maximized** window is sized to the view, with its invisible borders outside
  it, so it looks maximized within the view (spike 7; it can need a second
  pass). New windows and dialogs that open elsewhere are moved in as they
  appear (spike 8: 0.02–0.5 s).
- **Following the view.** When the view moves or resizes, the instance's windows
  move with it in one `DeferWindowPos` batch, keeping their position relative to
  the view. A window that fills the view (or is maximized in it) keeps filling
  it as the view grows or shrinks; the others keep their size and are only
  fitted inside.
- **Stacking.** When the view's window comes to the front, the host places the
  instance's windows directly above it, so the view and its apps act as one
  window. The *open windows* buttons bring a single window to the top of that
  group. Nothing announces one window being raised over another, so the host
  also checks the order on every foreground change and twice a second. Any of
  a shown instance's windows found under its view's window is raised again.
  That happens when a new window opens without the foreground: Windows puts it
  behind the foreground window, which is often the view's own. It also happens
  when another tool raises Multivy's window. Windows doesn't let a background
  process put a window over the foreground window, and a window manager keeps
  its own frame glued directly above the window it tiles. So while the user is
  in the view, the view's window steps down under the instance's windows
  instead, and keeps the foreground (M3).
- **Hiding.** When a view is hidden (another nav item, minimized, closed), its
  windows are hidden with `SW_HIDE`. They keep running. When it is shown again,
  they're shown without activation, at their old positions relative to the view.
  While an instance is hidden, its new windows are hidden as they appear, and a
  dialog among them sets *needs attention*.
- **Owned windows.** As soon as an instance window appears, the keeper makes
  it *owned* by a hidden window of Multivy's (`GWLP_HWNDPARENT`) and removes
  `WS_EX_APPWINDOW`. A window with an owner is off the user's taskbar and out of
  Alt+Tab, and window managers leave it alone (it is what a dialog is). That is
  the signal Windows and window managers already respect, and the app's window
  looks exactly as it does outside Multivy: its own title bar, minimize,
  maximize and close. Its maximize fills the view, and its restore gives it its
  size back inside the view. Its minimize hides it until it is picked on the
  instance taskbar (a minimized window that isn't on the taskbar would sit as a
  stub at the bottom of the screen). A window the app already owns (a dialog)
  keeps its owner. Multivy's own windows stay ordinary app windows, so a tiling
  tool arranges *them*, and the instance's apps follow. Multivy knows nothing
  about any particular window manager, and none needs to know about Multivy
  (§19, R9).

  An owner in another process joins the owned window's thread to its own
  input. So each instance window has its own owner, on a thread of Multivy's
  that does nothing else: an app that hangs holds up only that thread, never
  Multivy or another app. When the owner goes, its window stays and only loses
  the owner. That is so whether Multivy quits (it gives every window back
  first) or crashes, as spike R10 showed. An owner whose window has gone
  closes itself.

  Until M5, instance windows were made tool windows (`WS_EX_TOOLWINDOW`)
  instead. That left apps with a standard title bar, such as File Explorer and
  the Unity Editor, with only a small close button. A window a host from
  before marked so is unmarked when it is taken over.
- **Menus, tooltips and drop-downs** (`#32768`, tooltip classes, small popups
  without a caption) are left alone. They open next to what the user clicked.

The instance's own taskbar is how the user switches between its windows.

## 10. The focus guard

Some apps take the foreground on their own. In spike 8 this came mostly from VS
Code itself: at startup, for extension sign-in dialogs, and when its CLI opens a
file. Windows blocks some of these, but not consistently. The guard decides, for
each foreground change into an instance window, whether the user asked for it.

**Allowed** when, within the last second:

1. the user pressed a mouse button on a window of that instance (the mouse
   hook records which top-level window was under the press);
2. Alt or Win was held (Alt+Tab, Start, Win+number), or the user used the
   instance taskbar, a view or the flyout; or
3. the previous foreground window was in the **same process**, and the user
   pressed a key or clicked: the app is answering the user, for example a
   dialog opened by a keyboard shortcut.

**Anything else is a steal.** The foreground goes back to the window the user
was last using, or, if that one is gone or hidden, to the user's top window
outside the view. The guard tries, in order: `AttachThreadInput` +
`SetForegroundWindow`, Multivy's own F24 hotkey (pressing it gives Multivy the
right to set the foreground, and the hotkey is consumed, so no app sees the
key), then `SwitchToThisWindow`. In spike 8 steals were seen within 0–110 ms and
given back within 5–150 ms.

Rule 3 also covers the case where the user and the AI work in the same
instance. If the user is typing in VS Code and the AI's UI Automation call
activates the Unity Editor, that change came from a different process without a
click, so the foreground goes back to VS Code.

The guard logs every decision (Settings → AI → Activity shows the latest). The
rules are a pure function in Core, tested against recorded event sequences.

## 11. Launching apps

The host starts every app in an instance **through WMI** (`Win32_Process.Create`
with `CREATE_SUSPENDED` in `Win32_ProcessStartup.CreateFlags`), adds the
process to the job, gives it a copy of the job's handle (§5), then resumes it,
so not even the first child can escape. WMI starts the app from outside
Multivy's process tree, which matters for the Store build: anything a packaged
process starts itself runs inside the package (§17, R4). The app lands in the
user's session and desktop, in no job of its own, without the foreground; when
the user asked for it, the host calls `AllowSetForegroundWindow` for it. The
environment is cleaned of `ELECTRON_*` and `VSCODE_*` variables, which leak in
when Multivy is started from inside VS Code (spike 3).

**Every program.** Any program can run in an instance: the instance's taskbar
starts from the user's pins (the shortcuts in
`%APPDATA%\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar`), and
**+** adds any program, shortcut or Store app. Most run as they are. The rules
below are for the kinds that would otherwise open outside the instance: they
hand a start to a copy already running, to a broker, or to Windows (M3.5):

| App | Rule |
| --- | --- |
| **VS Code** | Its own profile per instance: `--user-data-dir instances\<id>\vscode`, opening the instance's folder (or another, from right-click) in a window of its own. Extensions are shared with the user's own VS Code. Before the profile's first start, the user's `settings.json`, `keybindings.json` and snippets are copied in from `%APPDATA%\Code\User` (or Insiders'); after that the profile is the instance's own. Opening a file from the instance (`code file`) reaches the instance's VS Code, because the agent's terminal inherits the profile. |
| **Unity** | The taskbar shows *Unity*, not Unity Hub. Clicking it shows a menu of projects: the instance's own first, then Hub's list (`%APPDATA%\UnityHub\projects-v1.json`: path, title, editor version), latest first. It starts the version in the project's `ProjectSettings\ProjectVersion.txt` from Hub's install folder (`secondaryInstallPath.json`, else `Program Files\Unity\Hub\Editor`) or an editor located in Hub by hand (`editors-v2.json`), with `-projectPath <path> -multivy-editor-port <e> -multivy-port <r> -multivy-sound -multivy-fps -1`. A missing version is reported ("It needs Unity 6000.x, which isn't installed"). |
| **Unity Hub** | Pinned Hub is replaced by the Unity rule above (its pin shows as *Unity*). Started on its own, it would take over the user's own Hub if one is running. The editor starts Hub for its licence if Hub isn't running (spike 2), and a Hub started inside the instance would stay in it and take over the user's next start of Hub. So when Hub isn't running, the host first starts it outside any instance, in the background (`"Unity Hub.exe" -- --silent`, what the editor itself uses), and only then the editor (§19, R5). |
| **File Explorer** | Multivy's own folder view: `Multivy.exe --folder=<path>`, a small Win32 window around the shell's `IExplorerBrowser` (navigation pane, Back/Forward/Up, an address box, File Explorer's keys), started in the job like any app. It opens the instance's folder, or the user's own without one. What it opens (a double-click on a file) is its child, so it is in the instance too. `explorer.exe` opens folder windows in a shared process outside the job (spike 8). The pin is told apart by its AppUserModelID (`Microsoft.Windows.Explorer`), as it has no program. |
| **Visual Studio** | Runs as is: each `devenv.exe` is a separate process. |
| **Browsers** (Chrome, Edge, Brave, Vivaldi, Chromium) | A profile of the instance's own, `--user-data-dir=instances\<id>\apps\<program>`, with `--no-first-run --no-default-browser-check`. A Chromium browser is single-instance per profile, so it runs in the instance even while the user's own is open, as a fresh, signed-out browser. A web app of the user's own profile (a Chrome app shortcut, `chrome_proxy.exe --app-id`) can't: it lives in the user's profile, which their running browser holds; it is reported (below). |
| **Firefox** | Likewise: `-profile instances\<id>\apps\firefox -no-remote`. |
| **Electron apps** (a program with `resources\app.asar` and V8's snapshot beside it: Slack, Discord's app, Obsidian, ...) | `--user-data-dir=instances\<id>\apps\<program>`, as VS Code: their single-instance lock is per data folder. Apps started through Squirrel's `Update.exe --processStart` aren't recognised yet and are reported if they escape. |
| **Console programs** (the PE header says so: cmd, PowerShell, Python, ...) | Started as `conhost.exe <program>`. Windows 11 would otherwise hand the window to Windows Terminal, which runs outside the instance. A console program started *by* an app in the instance with a console of its own goes to the user's default terminal; that is up to the app. |
| **Store and other packaged apps** (pinned, or **+ → A Store app**: Start's packaged apps, the user's own MSIX/WinUI 3 apps among them) | Windows activates them, so their process is the system's child. Multivy uses what Windows offers debuggers: `IPackageDebugSettings::EnableDebugging` for the package, for the moment of the start, with `Multivy.exe --adopt=<id>.<n>` as the "debugger". Windows starts the app suspended and runs that command with its process and thread; it puts the process in a job of the instance's and resumes it. A packaged app is already in a job of Windows', and a process in a job can join only an *empty* one, so each packaged app gets a fresh job of its own, `Local\Multivy.Instance.<id>.<n>`, kept with the instance's. `ActivateApplication` returns before the app is resumed, so the start waits until the process is in. Tested with Paint. |
| **Classic UWP apps** (Calculator) | Refuse a debugger set this way (`ERROR_SYSTEM_NEEDS_REMEDIATION`), and their window belongs to `ApplicationFrameHost`, a process Windows shares between them. They start normally, outside, and Multivy says so. |
| **Apps that need admin rights** | Not contained: a process elevated by UAC can't be put in the instance's job from a normal one. |
| **Anything else that escapes** | Watched for 20 s after any start the user makes. A window from a process outside every instance counts as the start's escape when the user hasn't clicked anywhere else since, the start hasn't shown a window in the instance, and one of these holds: the same program runs it (a single-instance app's own copy: Spotify), its process started after the launch (a broker: a Store app's stub such as `notepad.exe`, Steam), or the started process has quit (a launcher that handed over). Also when the started process quits leaving nothing in the instance while the same program runs outside. Multivy says what happened ("It handed the start to explorer.exe, which runs outside this instance") with a **Bring its window in** button (below), and drops the app from the reopen list. |

**Bringing a window in.** A window of an app outside every instance can join
an instance's view: through *Bring its window in* on an escape's note, or by
**dragging it onto the view** and dropping it there **with Shift held**. A
move ending with the pointer over a shown view counts; a resize doesn't.
Without Shift, nothing happens: users move windows across the screen all the
time, and a plain drop took the user's Snipping Tool in. The keeper then keeps it
like the instance's own windows: it fills or fits the view, follows it, hides
with it, sits on the instance's taskbar, and is off the user's taskbar.
Dragging it back out of the view, *Give it back* on its taskbar button, or the
instance stopping returns it. Only the window comes in, not its program. A
running process can't be taken out of a job again, and one process often
serves windows the user didn't drag (all of Chrome's windows are one
process). So its new windows and dialogs open outside, the focus guard doesn't
stop it taking the foreground, and *Stop* gives it back rather than closing it.

**Windows an instance's app brings on from outside.** Often what an app in
an instance opens is shown by another process outside every instance:
Windows' sign-in ("Pick an account", by `Microsoft.AAD.BrokerPlugin.exe` in a
frame File Explorer hosts), Windows Security's prompt, a broker's file picker,
a helper app. VS Code's *Sign in* opened "Pick an account" on the user's
screen. Such a window is brought into the instance (borrowed, as above) when
all of these hold:
- it was shown at most 0.5 s before the user's last click in the instance, or
  after it, and within the last 5 s;
- it has the foreground. The click handed it over: apps can't take the
  foreground by themselves, so another app's pop-up doesn't qualify;
- the click was at most 15 s ago, and since then the user hasn't clicked
  outside the instance (clicks in a sign-in window aside) or pressed the
  Windows key or Alt (Start, Alt+Tab, Win+Shift+S);
- it is an ordinary window (caption or sizing frame), not the shell's.

A window that was already open and only came forward (the user's browser
getting a new tab) is never taken. **Sign-in windows** are also recognised by
their process: their frame shows empty and gets its content from the network
seconds later. So a frame is looked at again for up to 10 s, and taken in
when it turns out to hold a sign-in, if the user's last click in an instance
was at most 30 s ago and none was made elsewhere since.
For apps the AI uses, starting them in the instance is what keeps everything
they open contained.

Apps started by apps in the instance (the agent's terminal commands, `dotnet
run`, a game launched from the editor) are in the job automatically and
follow the same rules. A Store app the agent starts by its package name is
activated through the shell, outside the job. Those belong on the test desktop
(§12).

## 12. The test desktop

Each running instance gets a hidden desktop, `Multivy.<id>.Test`, created on
first use. It's where the AI runs what it builds:

- **Unity players** (with `-multivy`, `-screen-fullscreen 0`, their own runtime
  port), driven through the runtime bridge (spike 1).
- **The user's Store and WinUI apps**, driven through UI Automation, with
  capture through `PrintWindow` (spike 1). Packaged apps are started through an
  activation helper running on that desktop (§19, R7).
- **Dialogs** there are found with `EnumWindows` and answered through UI
  Automation (spike 5).

The user sees the test desktop through **Tests ▸** on the instance taskbar: a
panel of live thumbnails (captured every 500 ms while open), each with its
dialogs' buttons, plus *Close* and *Take over*. **Take over** switches the
screen to the test desktop (`SwitchDesktop`, spike 4), where a Multivy bar
offers *Back*. `Ctrl+Alt+Home` and a watchdog in the host always switch back.
This is the only place Multivy uses a desktop switch, and it's the user's
explicit choice.

Processes on the test desktop are in the instance's job too, so stopping the
instance ends them. Their sound is muted by the bridge, or by the
per-application volume for other apps.

**As built (M5).**

- **The desktop** is `Multivy.<id>.Test` (`Multivy.Test.<id>.Test` in a test
  run of Multivy). The host makes it on the first `test_start` and holds it
  while the instance runs. When the instance has stopped, the runs are dropped
  and the host lets go of the desktop.
- **Test runs** are kept in `instances\<id>\tests.json`, which only the host
  writes. Each has an id (`t1`, `t2`, ...), its process, its player port, its
  exit code once it has ended, or why it didn't start.
  - The MCP server asks the host for a start over `Link`, with a request
    token. It then reads the file until the run with that token has a process
    or an error, and waits for its first window.
  - **Programs** start with `CreateProcess` on the desktop
    (`STARTUPINFO.lpDesktop`), suspended, are put in the job, then resumed.
  - **Unity players**, told apart by `UnityPlayer.dll` or `<name>_Data` beside
    them, get `-multivy-port <port> -multivy -screen-fullscreen 0` on ports
    from 47900 up (48900 in a test run). The port comes first: bridges before
    0.2.1 took `-multivy` alone to mean the default port 47811, which is the
    first instance's Play mode.
  - **Packaged apps** start by AppUserModelID. If one of the package's
    processes is already running, the start is refused: Windows would hand it
    to that copy, on the user's desktop.
  - **`test_stop`** ends a run's process and what it started, at once.
    *Stop* ends every run before it asks the instance's windows to close.
- **Seeing and acting on the test desktop.** Windows lets a thread send window
  messages to, capture (`PrintWindow`) or use UI Automation on windows of its
  own desktop only. A process can also only use another desktop's window
  handles while it holds that desktop open (else
  `ERROR_INVALID_WINDOW_HANDLE`). So each process keeps one handle open
  (`Native::TestDesktop::Open`). Whatever touches a test window does so from a
  new thread put on that desktop (`SetThreadDesktop`), with a UI Automation
  object made there. For the MCP server, test windows are ordinary windows of
  the instance, marked with their run.
- **Captures** happen in the window's own DPI mode
  (`GetWindowDpiAwarenessContext`). Otherwise an app Windows scales up reports
  a bigger size than it draws at, and the picture is part black.
- **The Tests panel** takes the view's place while open: the instance's
  windows step aside, as for a dialog. Every 500 ms, a thread on the test
  desktop captures each window into a card. A card has its title, its dialog's
  buttons (a question's: at most four) and *Close*. At the top are *Take
  over*, *End test runs* and *Back to the apps*. The **Tests** button shows on
  the instance's taskbar while runs are going or windows are open there, with
  their count.
- **Take over** (`TakeOver.cpp`): a thread of the host's on the test desktop
  puts a top-most bar there, with *Back* and the `Ctrl+Alt+Home` hot key, and
  only then does the host call `SwitchDesktop`. *Back* switches back from the
  bar's thread at once. The host's watchdog checks every second and switches
  back when the bar has stopped answering for 3 s or the instance has stopped.
  It also switches back when Windows starts to shut down and when Multivy
  quits.
  - **In a test run of Multivy** the switch is only logged: the bar and
    *Back* are tested, but a test can never take the user's screen.
- **Sound:** every 2 s while runs are going, their processes and their
  children are muted in Windows' mixer (`ISimpleAudioVolume`) on every output
  device.
- **Packaged apps** (R7): Windows opens a packaged app on the user's desktop,
  whichever desktop asks.
  - Multivy starts it as in §11, with `--adopt=<job> --desktop=<name>` as the
    "debugger". While the app is still suspended, `--adopt` writes the test
    desktop into the process's `RTL_USER_PROCESS_PARAMETERS.DesktopInfo`:
    what `STARTUPINFO.lpDesktop` sets, and what Windows reads when the app's
    first thread joins a desktop.
  - If that can't be done, the app is ended before it runs, so it never
    reaches the user's desktop.
  - A classic UWP app can't go there and is refused.
  - Not yet tried with a real app (see §19).
- **Not yet:** in the Store build, the host is a packaged process, and what it
  starts with `CreateProcess` would run inside the package (§17). Test runs
  will need the WMI route there, through a helper on the test desktop (M6).

## 13. Unity bridge

The package `com.multivy.bridge` (in `unity/`, 0.3.0, README there) is unchanged
in design (0.3.0 added `windows`, `pointer` and `selection` for agent cursors, M5.5):

- **Editor bridge**: refresh and compile, errors, Console, tests, Play mode,
  menu items, static methods, scenes, quit. `status` answers even while the
  editor is blocked, reporting `stalledFor`.
- **Runtime bridge**: clicks uGUI elements through the EventSystem, and offers
  text, keys, scroll, in-engine screenshots, log, scenes, find, time scale and
  game-registered commands.
- Dormant unless started with `-multivy`. Loopback only.

**Ports per instance.** Two instances can each run an editor, so the host gives
each instance a pair: the editor on `47810 + 2n` and Play mode on `47811 + 2n`.
They are passed on the editor's command line, `-multivy-editor-port` and
`-multivy-port`, which the bridge already reads, and which the editor's Play
mode reads too. A process environment would mean building the user's whole
environment block for WMI. The editor bridge answered on the instance's port
in M3. A second editor in the same instance finds its ports taken, and its
bridge stays off. Players on the test desktop get ports from `47900` up, one
per run, passed with `-multivy-port`.

Changes for the new layout: the editor is now a working app the user also uses,
so the instance passes `-multivy-sound` and `-multivy-fps -1` (no frame cap) to
the editor. Players started for tests keep both. The README's commands move
from the Python scripts to the MCP tools in M4.

## 14. MCP server

`multivy-mcp.exe` (an app execution alias for `Multivy.exe --mcp`) speaks MCP
over **stdio**, as Kabelpost's does. It serves the instance it runs in: the
host identifies that instance from the job the MCP process is in. A client
outside any instance must pass `--instance <name>`.

| Group | Tools | Default |
| --- | --- | --- |
| See | `instance_info` (apps, windows, test runs, ports), `list_windows`, `screenshot` (a window, the view, or a test run), `ui_tree` (UI Automation, depth- and filter-limited) | **On** |
| Act in apps | `ui_invoke`, `ui_set_value`, `ui_toggle`, `ui_select`, `ui_expand`, `ui_scroll`, `ui_focus` (within the instance only) | **On** |
| Dialogs | `list_dialogs`, `answer_dialog` | **On** |
| Unity Editor | `unity_editor` (`refresh`, `errors`, `log`, `tests`, `play`, `stop`, `execute`, `menu`, `open`, `save`, `status`), with the waiting and dialog detection that `multivy_editor.py` does | **On** |
| Unity game | `unity_game` (`ui`, `click`, `type`, `key`, `scroll`, `screenshot`, `wait`, `log`, `scene`, `load`, `find`, `timescale`, `call`) | **On** |
| Test runs | `test_start` (an exe, a built player or a packaged app, on the test desktop), `test_stop`. `unity_game` takes a run for a player | **On** |
| Launch | `launch_app` (by pin name or path, following §11), `close_window` | **On** |
| Stop | `stop_instance` | Off |

- There is deliberately **no tool that moves the mouse or presses real keys**.
  The tool descriptions say so, and say why.
- Results from apps (UI text, logs, dialog text) are returned as untrusted data,
  as in Kabelpost.
- Everything is logged to `mcp-activity.jsonl` (the latest 500 entries), shown in
  Settings → AI → Activity.

**`CLAUDE.md` section.** Settings → AI offers a section to paste into a
project's `CLAUDE.md`, the successor of the one in the bridge's README. It
says: the user works on this PC at the same time, never move the real mouse or
keyboard, use Multivy's tools, refresh after editing files, run games and apps
under test with `test_start`, and answer or report dialogs. When an instance is
created for a Unity project, Multivy offers to add the section and the bridge
package to the project.

**As built (M4).** `Multivy.exe --mcp` (or the `multivy-mcp.exe` alias)
reads requests on stdin, a line each, and answers on stdout.

- It finds its instance by asking each instance's jobs (including those of its
  packaged apps) whether its own process is in them; `--instance=<name>`
  names one for a client outside every instance.
- Permissions are read from `settings.json` for every request. The host writes
  that file when the user flips a switch in Settings > AI.
- **The tools:**
  - **Windows** are the instance's processes' top-level windows, shown or
    hidden by Multivy, with their HWNDs as ids.
  - **`screenshot`** is a `PrintWindow(PW_RENDERFULLCONTENT)` capture,
    encoded as PNG by WIC.
  - **`ui_tree`** walks the control view from the window's element (never the
    desktop: that hangs on a paused app) to a depth and at most 600 elements.
    It gives each element an id the `ui_` tools use until the next tree, and
    shows in brackets what each element can do.
  - **The actions** run on a thread of their own with a 5 s limit: a button
    that opens a modal dialog doesn't return until the dialog closes. The tool
    then says so and points to `list_dialogs`.
  - **`unity_editor`** does what `multivy_editor.py` did. It waits for a
    `refresh`, `play`, `stop` or `tests` to finish by polling `status`, and
    reconnects across domain reloads. When the editor's main thread is stuck
    and a dialog is waiting in the instance, it says so.
  - **`unity_game`'s `screenshot`** has the bridge write a PNG to a temporary
    file and returns it as an image.
- **Launch and stop** go to the host over `Link`. A launch the AI makes
  (`byAi`) doesn't get the foreground that a launch by the user does.
- **A paused instance:** the tools that look into its apps refuse, and say why.
- **Text from apps** comes back inside `<untrusted_app_content>`.
- **Test runs (M5):** `test_start` and `test_stop` (§12). `list_windows`,
  `screenshot`, `ui_tree`, the `ui_` tools, `list_dialogs`, `answer_dialog`
  and `close_window` work on the test desktop's windows too, from a thread
  put there. `unity_game` takes `run` to drive a player instead of the
  editor's Play mode. `instance_info` lists the runs.

## 15. Settings and storage

Everything is under `%LOCALAPPDATA%\Multivy` (the package's `LocalState` when
installed from the Store):

```
settings.json              general settings, MCP permissions
instances.json             the instances (§7), written by the host only
instances\<id>\vscode\     the instance's VS Code profile
instances\<id>\tests.json  its test runs (§12), while it runs
instances\<id>\logs\       guard decisions, launches
mcp-activity.jsonl
```

The host is the only writer, as in Kabelpost. The UI and MCP processes send
changes over `Link`.

## 16. Security and privacy

- **Not a sandbox.** Instances run as the user. Their apps can read and write
  the user's files, use the network and see the user's other windows, like any
  app. Multivy prevents interruption, not access. This is said plainly in the
  Store description and in Settings.
- The Unity bridges listen on `127.0.0.1` only, and only when started with
  `-multivy`. Any local process can talk to them while they run, the same trust
  level as the user's own account.
- The mouse hook records only which window a button press landed on, in memory,
  for one second. Nothing about input is stored or sent.
- The F24 hotkey is registered and pressed only by Multivy, to give focus back
  (§10).
- Nothing leaves the PC. Multivy has no account, telemetry or cloud service.

## 17. Packaging and distribution

Same channels as Kabelpost:

- **Microsoft Store (MSIX)**, full trust. It declares `startupTask` and the
  `multivy-mcp.exe` app execution alias. Apps launched in instances must run
  **outside the package**: inside it, VS Code and Unity would write to a
  virtualized AppData, and Windows ends a package's processes when the package
  is updated - a Store update would close the user's editor. Started by a
  packaged process, every child and grandchild ran inside the package,
  `PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY` or not. Started through WMI they
  run outside it (§11, §19 R4).
- **Per-user installer** (Inno Setup, no admin), x64 and ARM64, plus zips.
- **winget** manifest.
- Code signing via SignPath. The website and privacy page are in `site/`, as
  for Kabelpost.
- The Unity package is distributed from this repository (a `file:` or git URL in
  the project's manifest). Later it could go on OpenUPM.

### Testing without disturbing the user

The Core rules have unit tests (`build.ps1` runs them). The end-to-end tests
(`spike/m*_e2e.py` and friends) drive the real Multivy through UI Automation,
with real VS Code, Edge, Unity and the folder view. They run **only through
`spike/harness.py`**, on a hidden desktop of their own (`MultivyTest`), and
refuse to run otherwise. On the user's desktop they took the foreground and the
keyboard focus all the time.

- The harness creates the desktop, starts the test there
  (`STARTUPINFO.lpDesktop`), shows its output as it runs (kept in
  `spike/out/harness/`), and afterwards ends everything left on the desktop or
  on the test data folder. `harness.py --all` runs the whole suite.
- Everything the test starts inherits the desktop: Multivy's host and UI, and UI
  Automation, which sees the desktop of the calling thread. Windows gives the
  keyboard focus, the foreground and the mouse only to the desktop on screen,
  so nothing reaches the user's.
- A test runs Multivy on a throwaway data folder (`MULTIVY_DATA`). Its
  **realm** is then `Test.`: the host's lock and every instance's job are
  named `…Test.…`, so a test never meets the user's own Multivy or instances.
  The test helpers end only the test's own `Multivy.exe` (the one with windows
  on the harness's desktop), never every `Multivy.exe`.
- **WMI starts every process on the user's desktop**, whatever
  `Win32_ProcessStartup.WinstationDesktop` says (tried). So when Multivy runs
  on a desktop other than the user's, it starts apps with `CreateProcess` on
  its own desktop instead: suspended, into the job, resumed, with the same
  clean environment. WMI is needed only to leave the Store package, which a
  test build isn't in.
- Screenshots are put together from each window's own `PrintWindow`, bottom
  first, because a hidden desktop has no screen (`driver.composite`).
- **Not testable there:**
  - the focus guard (a hidden desktop has no foreground; its rules have unit
    tests);
  - dragging (no mouse);
  - packaged apps (Windows activates them on the user's desktop, R7);
  - `explorer.exe` hand-offs (they open in the user's File Explorer).

  These need a run on the user's desktop, and only with the user's say-so.
- On a desktop nobody sees, the Unity Editor barely runs its loop: it closes
  only after *Stop*'s bridge `quit`, after about 80 s.

## 18. Milestones

Each milestone ends with a working, testable app.

| # | Milestone | Done when |
| --- | --- | --- |
| **M0** | Skeleton | Solution, `build.ps1`, Core and tests, host/UI split with `Link`, tray icon, an empty Settings-style window with NavigationView. Risks R1–R4 proven. **Done 2026-11-12**, except R1's hands-on part. |
| **M1** | Instances | Create, rename, delete, start and stop. A named job per instance, launching into it (through WMI, suspended, clean environment, a copy of the job handle in each process), the instance taskbar with the user's pins, the tray flyout, `instances.json`. **Done 2026-11-12**, tested end to end through UI Automation (`spike/m1_e2e.py`, `spike/m1_restart.py`): an instance survives Multivy being killed and restarted. Pulled forward from M3: VS Code gets the instance's own profile (settings copied in M3). Left for M3: *Start* reopening what was open, File Explorer (disabled on the taskbar until Multivy's folder view), the Unity rule. Until M2 an instance opens at its page in the main window, and its apps' windows are not kept in the view. |
| **M2** | Keeping in place | The window keeper (§9) for the main window's content area, instance windows and full screen. Hiding and showing, taskbar removal, the focus guard with its hook thread (§10), *needs attention*, guard tests from recorded events. **Done 2026-11-12**, tested end to end (`spike/m2_e2e.py`, `spike/m2_fullscreen.py`) with Ember Pane running: VS Code started from an instance's taskbar fills the view; follows the window; hides on another page, on minimize and when the instance's own window closes; moves into the instance's own window and full screen; a dialog in a hidden instance stays hidden and marks the instance (nav dot, tray badge) until it is shown, centred; a forced focus steal was given back in 0-63 ms. The keeper also puts back any instance window moved by something other than the user's drag (a window manager reached VS Code before the tool-window mark did). Guard rules: 13 unit tests. Still open: R1's hands-on part (the user dragging, snapping, clicking between the view and other apps); once, full screen was undone at once - most likely by the window manager. |
| **M3** | Launch rules | VS Code profiles, the Unity project picker and editor launch with ports, the Hub rule, single-instance detection, the `IExplorerBrowser` folder view. **Done 2026-11-12**, tested end to end with Ember Pane running (`spike/m3_e2e.py`, `m3_new.py`, `m3_folder.py`, `m3_handoff.py`, `m3_unity_stop.py`). Tested: Hub's pin shows as *Unity*; the folder view opens in the instance and fills the view; the Unity menu lists the instance's project first, then Hub's projects; the editor starts in the instance with ports 47810/47811 and its bridge answers there; VS Code's new profile gets the user's settings, keybindings and snippets; *Stop* (an editor still loading too) then *Start* reopens the folder view, the editor and VS Code; a single-instance app already running outside is reported; *New instance* fills in folder and name from Hub's list and opens Unity and VS Code at once. Also in M3: *Start* and the reopen list (§7), adding and removing taskbar apps, *Open another folder…*, the stop sequence with the bridge's `quit` (§7), and the keeper's stacking check (§9). 53 Core tests. Still open: R5 with Hub not running (the user's Hub ran throughout); the folder view follows the light/dark setting through undocumented uxtheme calls, tried only in light. |
| **M3.5** | Every program | Browsers, Firefox and Electron apps with profiles of the instance's own; console programs in conhost; Store and other packaged apps through `IPackageDebugSettings` into jobs of their own; reporting any start that opens outside, with *Bring its window in*; dragging windows onto a view and back out; **+ → A Store app**. **Done 2026-11-12**, tested end to end with Ember Pane running (`spike/m35_e2e.py`, `m35_drag.py`, `m35_paint.py`): Paint in the instance's job and view; cmd in conhost in the instance with no Windows Terminal window; Edge in the instance with its own profile while the user's Edge runs; `explorer.exe`'s hand-off to the shell reported, brought in, followed the view and given back on Stop; Calculator reported as UWP; a dragged window kept, following the view, and given back when dragged out; a resize across the view ignored. M3's and M2's tests still pass. Not yet seen: Firefox and an Electron app other than VS Code (rules unit-tested only), Squirrel-started apps, a Store app's stub (`notepad.exe`) with the user's own copy closed. |
| **M3.6** | Saving and restoring | *Pause*/*Resume* (§7), windows back where they were on *Start*, the folder view's last folder, browser sessions, *Save Unity scenes, then stop*, *Stop* leaving dialogs to the user; the keeper holding a place just given (a drag, a restore) for 2–3 s against anything else moving it, which a window manager snapping a dropped window into its zone did. **Done 2026-11-12**, tested end to end (`spike/m36_e2e.py`, `m36_pause.py`, `m36_place.py`, `m36_unity_save.py`) with VS Code, Edge, the folder view and the Unity Editor. Pause: windows hidden, cap on, the folder view answering a message; Resume: windows back exactly where they were. Stop, then Start: the folder view back at its place (89, 60) in the view and at the subfolder, VS Code filling the view, Edge with `--restore-last-session`. Unity: the bridge saved the scenes (with a named scene); with an untitled one, Unity's Save Scene dialog was left to the user and the stop waited for it. The first design froze processes; see §7 for why it doesn't. Open: the throttled instance slows desktop-wide UI Automation; the tests drove the UI on the user's own desktop and took the focus (see M4 and the test harness below). |
| **M3.7** | Restarts | Shutdown handling and "Start again after Windows restarts" (§7). **Done 2026-11-12**, tested in the harness by sending Multivy's session window the messages Windows sends (`spike/m37_session.py`). Checked: a hidden instance's windows and its waiting "Save changes?" dialog were released as visible, ordinary windows; a paused instance got its processor back; both were marked as running. Cancelled: the windows were taken back and the marks cleared. Ended, with the apps closing one by one: the reopen lists were kept. Started again: the instance with the option came back by itself, the other didn't. Not tried: a real restart, with Windows' own shutdown screen. Note: the option sits in *Stop*'s menu, which can only be opened while the instance runs. |
| **M4** | MCP | `multivy-mcp`, instance detection, the tools in §14 (UI Automation, capture, dialogs, both Unity bridges), the activity log, the `CLAUDE.md` section. Retires the Python tools in `spike/` and `unity/`. **Done 2026-11-12** (without `test_start`/`test_stop`, which come with the test desktop in M5), tested in the harness through a real MCP client running inside an instance (`spike/m4_mcp.py`, `m4_settings.py`): `initialize` names the instance and the rules; 17 tools listed (`stop_instance` off by default); `instance_info`, `list_windows`, a `screenshot` (PNG, from the window itself), `ui_tree` and `ui_invoke` (the folder view went up a level); a dialog listed and answered (`No`); `launch_app` and `close_window`; with `--unity`, the Unity Editor started by `launch_app`, `refresh`, `play`, the game's `ui` and a `screenshot` from its camera, `stop`; every call in `mcp-activity.jsonl`; a group switched off in Settings > AI takes its tools away at once. The Python tools (`unity/multivy_editor.py`, `multivy_unity.py`, `spike/multivy.py`) are superseded, and kept until the user has moved over. |
| **M5** | Test desktop | Per-instance hidden desktops, `test_start`/`test_stop`, players and packaged apps, the Tests panel with thumbnails and dialogs, *Take over* with its safeguards. **Done 2026-11-13** (§12, *As built*), tested in the harness through a real MCP client inside an instance (`spike/m5_tests.py --unity`). Character Map started on the instance's test desktop, not on the harness's or the user's, in the instance's job. `screenshot`, `ui_tree` and `ui_set_value` worked on it there. A message box in a test run was listed and answered (`No`, exit code 7). The Tests panel showed a card per window, answered a dialog (`Yes`) and closed Character Map. *Take over*'s bar appeared on the test desktop, *Back* ended it, and the watchdog ended it when the instance stopped (switching only logged in a test run). The probe project's player ran as a test run on its own port (48900), and `unity_game` with `run` read its UI and took a picture from its camera. `test_stop` and *Stop* ended every run, and the host let go of the desktop. Found on the way: the bridge took `-multivy` before `-multivy-port` to mean the default port (fixed in 0.2.1). 73 Core tests. Not tried: *Take over* switching the real screen, and a packaged app on the test desktop (R7). |
| **M5.5** | Agent cursors | One developer, several projects, an AI in each: every agent gets a visible cursor of its own over its instance's view (an arrow in the instance's colour with a name tag), and `pointer_move` / `pointer_click` / `pointer_drag` tools that act at a point without the real mouse: UI Automation at the point, posted messages for plain Win32 windows, the editor bridge's `pointer` for Unity Editor panes, the runtime bridge for players; anything else refused. The cursor is a small layered, click-through, non-activating window kept just above its view and below the user's windows, owned by one long-lived thread in the host. The `ui_` tools move the cursor too. Agents wait while the user works in the same app (every action moves that app's keyboard focus), and a `user_activity` tool says which instance and app the user is in. Settings > AI: show cursors, wait for me. **Spiked 2026-12-19** (`spike/FINDINGS.md`, Spikes C1 and C2): overlay, z-order, hit-testing through it, point clicks in Win32 and WinUI 3, two agents at once (`c1_cursors.py`, 21/21); Hierarchy clicks, Scene view picking, a selection rectangle and a Hierarchy drop in the Unity Editor on a hidden desktop (`c2_editor.py`, 6/6). Found on the way: UIA's Invoke on a Win32 button made the app wait 2 s; `ui_invoke`, `answer_dialog` and the dialog bar now press those through the default action (`Native/Uia.h`). **Built 2026-12-19**: `AgentCursors` in the host (its own thread, Direct2D into a layered window, a glide and a press ring, hidden after 8 s idle), the `cursor` Link message (the host checks the window is the instance's), the four tools in `Mcp/Tools.cpp`, and the two switches in Settings > AI (`showCursors`, `waitForUser` in settings.json). End-to-end test `spike/m55_cursors.py` (in the suite): a button at full size and from a scaled screenshot, a checkbox, a click and a drag on a custom-drawn canvas, `pointer_move`, a spot outside the window, `ui_invoke` moving the cursor, `user_activity`, and the switch off, all passing. A shown cursor adds its glide to each action (`answer_dialog` 650 ms in `m4_mcp.py`, 255 ms without). Not yet checked on the user's own screen (moving and snapping a view while a cursor is over it). |
| **M6** | Ship | 19 languages, accessibility pass, Store listing, installer, winget, website and privacy page. |

## 19. Risks to prove early

**Proven in the spikes** (2026-11-12, [spike/FINDINGS.md](spike/FINDINGS.md)):

| What | Result |
| --- | --- |
| WinUI 3, Unity players, the Unity Editor and VS Code on a hidden desktop | Run with nothing on the user's desktop. UI Automation and `PrintWindow` work. The Editor doesn't draw while hidden (spikes 1–3, 6). |
| Unity without the real mouse | Both bridges built and tested: compile, errors, tests, Play mode, clicks, screenshots, dialogs, clean quit (spike 5). |
| Full window by desktop switch | Works, 30 ms per switch, but freezes the rest of the screen (spikes 4, 7). Used only for *Take over*. |
| Instance apps on the user's desktop, kept in place | Job ownership, moving new windows into the area, giving stolen focus back, taskbar removal. The user watched YouTube beside it undisturbed (spike 8). |
| R3: jobs across a host restart | **Passed with a change** (spike 9). A named job loses its name when the host exits. With a copy of its handle in the instance's process, a new host reopened it by name, listed its processes and ended them all (§5). |
| R2: hiding and showing | **Passed** (spike 9). The Unity Editor, VS Code and a dialog, marked as tool windows, were hidden and shown 50 times: each came back visible, in place, not hung, with the editor's bridge answering throughout; the editor then compiled on `refresh` and quit cleanly. Showing a whole instance took about 12 ms. |
| R4: the Store build | **Passed with a change** (spike 9). From the registered package, every child - with or without `PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY`, and their children - ran inside the package with redirected AppData. Started through WMI from inside the package, apps and their children ran outside it, wrote to the real AppData, landed in the user's session with visible windows and without the foreground, and could be started suspended and put in Multivy's job (§11). The job object, the low-level mouse hook and the F24 hotkey all work packaged. **Still to read:** Store policy on input hooks, at submission (M6). |

**Still open**, checked in M0 unless noted:

| # | Risk | How to check |
| --- | --- | --- |
| R1 | **Gluing** instance windows to a view: following a drag without visible lag, stacking directly above the view's window, staying correct across snap layouts, minimize and DPI changes. **Mostly done** (spike 9): VS Code followed programmatic drags within 4 ms (worst 13-22 ms), fitted a smaller view, hid on minimize and came back in place on restore, all with a tiling tool running. Open: stacking when the user brings the view to the front (the test couldn't take the foreground itself), and how a real drag and snap feel. | The user drags, snaps and clicks between the view and other apps. No re-parenting. Owners are cross-process, but one per window, each on its own thread, so joined input reaches no further (R10). |
| R9 | **Window managers** arranging instance windows too. **Passed for Ember Pane** (spike 9): unmarked, it tiled VS Code into another zone; marked as tool windows, VS Code and Character Map were left in the view, and the view was tiled like any app. | PowerToys FancyZones when convenient. |
| R5 | **Unity Hub**: the editor started directly while the user's own Hub is running, and licensing when Hub is started by the editor inside an instance (and ends with it). **Half done** (M3): with the user's Hub running, the editor started directly in an instance (about ten times) licensed and opened without a word from Hub. Hub not running: the host now starts it outside the instance first (`-- --silent`, as the editor does), so it never ends up inside. Not yet seen in a run. | Quit Hub, start Unity in an instance: Hub must run outside the job, in the tray, and the editor open normally. |
| R6 | **The guard's rule 3** (same-process changes after the user's input) without letting real steals through. | Recorded sequences from VS Code and Unity sessions, M2. |
| R7 | **Packaged apps on the test desktop.** Activation from another desktop doesn't help: Windows opens the app on the user's desktop whoever asks (seen in the harness in M3.5). Built in M5: `--adopt` writes the test desktop into the suspended app's process parameters, and ends it if it can't (§12). | Start a packaged app (Paint) with `test_start` and see where its window opens. Fallback: run the app's unpackaged Debug build there, as in spike 1. |
| R8 | **Tool-window side effects**: apps that react to the style change. The caption buttons went (the Unity Editor and File Explorer kept only Close). **Replaced by owned windows** (R10), which keep every app's own title bar. | Watch apps that react to having an owner. |
| R10 | **Owned windows** in place of tool windows. **Passed on the hidden desktop** (`r10_owned.py`): the owner is set from another process, style untouched, the app answering, its own maximize and minimize working; when the owner window closes, or its process is killed, the app's window stays and only loses the owner. Ember Pane, like Windows' taskbar and Alt+Tab, ignores windows with an owner. | Hands-on: the user's own apps with Ember Pane running. |
