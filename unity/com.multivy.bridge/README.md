# Multivy Bridge

Lets an AI agent work in Unity without the real mouse or keyboard, so the editor
and the game can run on Multivy's hidden desktop while you keep working. The
bridge has two halves:

- **Editor bridge** (port 47810): import changes and compile, read compile
  errors and the Console, run tests, enter and leave Play mode, run menu items
  and static methods (builds), open and save scenes, and click, drag and drop
  in the editor's panes at a point (an agent's cursor in Multivy).
- **Runtime bridge** (port 47811, in a player or in Play mode): clicks uGUI
  elements through the EventSystem, so it works with both the Input Manager and
  the Input System. It also takes screenshots inside the engine, reads the log,
  and runs game commands.

**Dormant by default.** Both halves do nothing unless the editor or player is
started with `-multivy`. When active, they listen on `127.0.0.1` only, keep the
game running in the background, mute it (`-multivy-sound` keeps the sound), and
cap it at 30 fps (`-multivy-fps N`).

## Add it to a project

In `Packages/manifest.json`:

```json
"com.multivy.bridge": "file:../../../Multivy/unity/com.multivy.bridge",
```

The path is relative to the project's `Packages` folder. The package needs uGUI
and the Test Framework, which every Unity 6 project has. To leave the bridge out
of a build completely, define `MULTIVY_BRIDGE_DISABLE`.

## Start Unity with it

```
Unity.exe -projectPath <project> -multivy              # the editor: both bridges (runtime in Play mode)
game.exe -multivy -screen-fullscreen 0                 # a built player
game.exe -multivy-port 47812                           # a second game at the same time
```

To do this in Multivy's hidden desktop, run
`python C:\Dev\Multivy\spike\multivy.py start <exe> <args>`.

## Editor commands

Use `python multivy_editor.py <command> key=value ...`.

| Command | What it does |
| --- | --- |
| `refresh` | Imports what changed on disk and compiles. Waits, then prints the compile errors (exit 1 if there are any) |
| `errors` | The last compile errors |
| `log [since=N] [count=50]` | The Console, with stack traces for errors |
| `play` / `stop` / `pause value=true` | Play mode. `play` waits until the game's runtime bridge answers |
| `tests [mode=PlayMode] [filter=Name]` | Runs tests. Waits, then prints the failures (exit 1 if there are any) |
| `execute target=Namespace.Class.Method [args="…"]` | A static method with no parameters or one string parameter, like `-executeMethod`; for builds |
| `menu target="Assets/Reimport All"` | Any menu item |
| `open path=Assets/Scenes/Main.unity` / `save` | Scenes |
| `status` | Compiling, playing, tests and errors. Answered even when the editor is blocked, reporting `stalledFor` |
| `windows` | The editor's panes that are showing (not tabs behind others), with their screen rects in pixels |
| `pointer x=… y=… [mode=click]` | A mouse event sent into the pane under a screen point (pixels), never the real mouse: `click`, `doubleclick`, `down`, `up`, `move`, `drag x2=… y2=…` (within a pane: handles, a selection rectangle) or `drop x2=… y2=…` (what a click at x, y selects, dropped at x2, y2). Works on a hidden desktop too. A `drag` in the Hierarchy or Project is done as a `drop`: a real drag there starts the system's drag loop, which waits for the real mouse button and hangs the editor |
| `selection` | The names of the selected objects |
| `quit` | Closes the editor cleanly. `multivy.py stop` does this first: an editor that is killed asks to recover scene backups the next time it starts |

Two things are different in an editor nobody can see:

- **It doesn't import changed files by itself.** That normally happens when the
  editor gains focus, which a hidden editor never does. Send `refresh` after
  editing files.
- **Modal dialogs block it.** Examples are scene backup recovery, Safe Mode, and
  `EditorUtility.DisplayDialog`. `status` then reports `stalledFor`.
  `python multivy.py dialogs` lists the dialogs with their buttons, and
  `python multivy.py answer "<title>" <button>` presses one. `multivy_editor.py`
  reports a dialog it finds while waiting for the editor to start.

## Game commands

Use `python multivy_unity.py <command> key=value ...` while a player or Play mode
is running.

| Command | What it does |
| --- | --- |
| `ping` | Product, version, scene, frame, screen size |
| `ui [all=true]` | Every clickable element: `#id`, label, kind, screen rect, whether it's reachable (on top) and interactable |
| `click target=Play` / `click x=640 y=400` | Clicks like a real pointer. Whatever is on top gets the click. `force=true` clicks the target itself |
| `type target=Name text="…" [submit=true]` | Sets an input field's text |
| `key key=submit\|cancel\|up\|down\|left\|right` | uGUI navigation on the selected element |
| `scroll target=… delta=-3` | Scroll wheel |
| `screenshot [path=…]` | PNG from the engine, at the same pixel coordinates as `ui` and `click` |
| `wait target="Main menu" seconds=20` / `wait seconds=2` / `wait frames=10` | Waits for an element to appear, or for a time |
| `log [since=N] [count=50]` | Recent log lines. Pass back `last` to get only new lines |
| `scene` / `load target=Level2` | Loaded scenes and scenes in the build / load a scene |
| `find target=Player` | GameObjects by name: path, active, position, components |
| `timescale value=4` | Speeds up or pauses the game |
| `call target=name args="…"` / `commands` | Game-specific commands, see below |
| `quit` | Closes the player |

A target is matched in this order: `#id`, the exact label, the exact
GameObject name, the end of the hierarchy path, the label containing the target
as a whole word (case-sensitive first, then not), and finally part of the name.

Anything the UI can't reach (driving, cheats, gameplay keys, setting up a test
state) can be registered in the game. Handlers run on the main thread, and
registering does nothing when the bridge is dormant:

```csharp
Multivy.MultivyBridge.Register("teleport", args => { player.JumpTo(float.Parse(args)); return "ok"; });
```

## For CLAUDE.md in a game project

```markdown
## Working in Unity
The user works on this PC at the same time: never move the real mouse or keyboard
(no pyautogui, SendInput or similar), and don't open windows on their desktop.
Unity runs in Multivy's hidden desktop with the Multivy Bridge:
- Start: `python C:\Dev\Multivy\spike\multivy.py start "C:\Program Files\Unity\Hub\Editor\6000.3.10f1\Editor\Unity.exe" -projectPath <project> -multivy`
- After editing files: `python C:\Dev\Multivy\unity\multivy_editor.py refresh` (prints compile errors)
- Tests: `multivy_editor.py tests [mode=PlayMode]`. Play: `multivy_editor.py play`, then drive the game with
  `python C:\Dev\Multivy\unity\multivy_unity.py ui | click target=… | screenshot | log`, then `multivy_editor.py stop`
- If a command reports `stalledFor`, run `python C:\Dev\Multivy\spike\multivy.py dialogs`, then
  `multivy.py answer "<title>" <button>`
- Finish with `python C:\Dev\Multivy\spike\multivy.py stop` (it quits the editor cleanly)
```
