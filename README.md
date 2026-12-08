# Clear Memory

A small Windows tray utility (ChronSyn) that frees memory by clearing:

1. Process working sets
2. The modified page list
3. The priority 0 standby list
4. The standby list

Single portable `.exe` with no installer. Written in C++ with Win32 + Direct2D/DirectWrite, so no runtime needed (i.e. no need for dotnet or similar).

Tested on Windows 11 x64, but targets Windows 7 to Windows 11, x64 and x86 and should work on them too.

## What it clears

The steps run in this order, because each one feeds the next.

| Step | What it is | Effect of clearing it |
|---|---|---|
| **Working sets** | The physical memory each running process is currently using. | Pages are taken out of processes, not deleted: unchanged pages move to the standby list, changed pages to the modified list. "In use" drops. A process that needs a page again gets it back from those lists, or from disk if it has since been reused, so apps can respond more slowly while they do. |
| **Modified page list** | Pages that were changed, are no longer in a process, and haven't been written to disk yet (page file or the file they belong to). | The pages are written to disk, then moved to the standby list. Causes disk writes; on its own this step doesn't free memory. |
| **Priority 0 standby list** | The lowest of the standby list's eight priority levels (0–7). Windows reuses these pages first. | Only the lowest-priority cached data is dropped, so it has the smallest effect on performance of the standby steps. |
| **Standby list** | Cached data (recently used files and pages) that no process is using. Windows serves reads from it instead of the disk and hands it out instantly when memory is needed. | All cached data is moved to the free list. Anything that was cached has to be read from disk again the next time it's needed, so apps and files can load more slowly until the cache refills. |

Standby memory already counts as **Available**, so clearing it raises *Free* memory but not *Available*. Clearing working sets is what lowers *In use*; flushing the modified list lowers *Modified*.

All four steps need administrator rights.

## Screenshots

What happens when **Clear now** is pressed:

<table>
  <tr>
    <td align="center"><img src="docs/before.png" width="380" alt="Before clearing"><br><b>1. Before:</b> 49% of memory in use</td>
    <td align="center"><img src="docs/during.png" width="380" alt="During a clear"><br><b>2. During:</b> each step shows its progress</td>
  </tr>
  <tr>
    <td align="center"><img src="docs/after.png" width="380" alt="After clearing"><br><b>3. After:</b> 15.1 GB freed, with the clear marked on the graph</td>
    <td align="center"><img src="docs/after_details.png" width="380" alt="After clearing, with details open"><br><b>4. Details:</b> how much each step freed</td>
  </tr>
</table>

## Prerequisites

### To build

- A Windows PC.
- One of:
  - **Visual Studio 2019/2022 or Build Tools** with the "Desktop development with C++" workload (includes the MSVC compiler and Windows SDK). Recommended.
  - **llvm-mingw**, the *msvcrt* build (the *ucrt* build won't run on Windows 7 without an update).


### To run

- Windows 7 SP1 or later (Windows 7, 8.1, 10, 11).
- Nothing else to install: no .NET, no Visual C++ redistributable. Direct2D and DirectWrite are part of Windows.
- Administrator rights to clear memory. Without them the app still runs, but only shows memory usage.
- Use the x64 build on 64-bit Windows and the x86 build on 32-bit Windows.


### Tested so far

| Build | Compiles | Run on Windows |
|---|---|---|
| x64 | Yes (MSVC, MinGW-w64) | Yes, on 64-bit Windows |
| x86 | Yes (MSVC, MinGW-w64) | Not yet |
| ARM64 | Not built | No |

Not yet tested: the x86 build (it can be tried on 64-bit Windows, where it runs as a 32-bit app and reads memory figures a different way, but 32-bit Windows itself is untested), Windows 7 and Windows 8.1. `ClearMemoryCLI.exe` has not been run on Windows yet.

## Building

Run from this folder:

```
build.cmd                 builds x64 + x86, release
build.cmd x64             one architecture
build.cmd debug           debug build
build.cmd msvc | mingw    force a compiler
clean.cmd                 delete build\ and dist\
```

Output: `ClearMemory.exe` and `ClearMemoryCLI.exe` in `dist\x64` and `dist\x86`.

The script finds a compiler automatically:

- **Visual Studio 2019/2022 or Build Tools** with the "Desktop development with C++" workload (preferred). Install Build Tools with:
  `winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"`
- **llvm-mingw** (use the *msvcrt* build so the exe runs on Windows 7). Put its `bin` folder on `PATH`, or extract it to `tools\llvm-mingw`.

## Releases (GitHub Actions)

- **Build** (`.github/workflows/build.yml`): every push and pull request to `v2` builds both exes for x64 and x86. Download them from the run's *Artifacts* on the Actions tab.
- **Release** (`.github/workflows/release.yml`): to publish a new version, change the version in `src/version.h` and push to `v2`. The workflow builds everything, tags the commit (for example `v2.0.1`), and creates a GitHub release with `ClearMemory-<version>-x64.zip` and `-x86.zip`. Each zip holds both exes and this README. A version that already has a tag is skipped, so you can't publish the same version twice.

In `src/version.h`, keep the three numbers and the string in step (e.g. `2`, `0`, `1` and `"2.0.1"`). The release fails with a clear message if they don't match. The version also appears in the exes' file properties and in the app's About section.

## Using it

- Starts in the notification area. Click the tray icon to open the window; right-click for the menu.
- Opened without administrator rights (needed to clear memory), it asks whether to restart as admin, with a "Don't ask again" option. **Settings › Launch as administrator** sets this to Ask, Always (go straight to the UAC prompt) or Never. Without admin rights it runs in monitoring-only mode, with **Restart as admin** available.
- **Clear now** runs the selected steps on a background thread; the window shows each step's progress and the taskbar button fills while it runs.
- Settings: timer and low-memory triggers (each on/off independently, with a cooldown), which steps to run, process exclusions (type a name or pick from running processes), notifications, theme, start with Windows, settings location (AppData or portable), export/import.
- The close button asks whether to minimize to the notification area or exit, with a "Remember my choice" option. **Settings › Close button** sets this to Ask, Tray or Exit. Esc always hides the window to the tray; the tray menu always has Exit.

### Start with Windows

- Toggled while running as admin: creates a scheduled task "Clear Memory" that starts it elevated at sign-in, without a UAC prompt. It has no 3-day time limit and isn't blocked on battery power.
- Toggled without admin: adds a normal startup entry (starts in monitoring-only mode).

### Settings file

- Default: `%APPDATA%\Clear Memory\settings.ini`
- Portable: `settings.ini` next to `ClearMemory.exe` (if that file exists, it is used)

### Command line

| Option | Effect |
|---|---|
| `--autostart` | Start in the tray only, no elevation prompt (used by startup) |
| `--show` | Open the window |
| `--clear` | Clear now (passes to the running copy if there is one) |
| `--toggle-pause` | Pause/resume automatic clearing |
| `--no-elevate` | Don't ask for admin rights on launch |

The taskbar jump list also offers **Clear now** and **Pause or resume automatic clearing**.

## Command-line version (ClearMemoryCLI.exe)

`ClearMemoryCLI.exe` is built next to the app and does the same clearing with no window, for scripts and scheduled jobs.
It never shows a UAC prompt: run it from an elevated terminal (or a task set to run with highest privileges).

```
ClearMemoryCLI clear                         clear once, then exit
ClearMemoryCLI clear --steps ws,standby      only some steps (ws, modified, p0, standby, all)
ClearMemoryCLI watch --every 30m             clear every 30 minutes until Ctrl+C
ClearMemoryCLI watch --below 20 --cooldown 10m
                                             clear when available memory drops below 20%
ClearMemoryCLI status --json                 memory figures as JSON
ClearMemoryCLI help                          all options
```

Other options: `--exclude game.exe,obs64.exe`, `--force` (ignore exclusions), `--json`, `--quiet`.

**Settings:** by default the CLI reads the app's settings file (same locations as the app) for its steps, exclusions, timer, low-memory threshold and cooldown, if the file exists. Options on the command line override it. `--no-config` ignores the file; `--config <file>` uses a specific one.

**Running alongside the app:** `watch` won't start while the Clear Memory app (or another `watch`) is running, so the two don't clear at the same time. `--allow-concurrent` overrides this. `clear` and `status` always run.

| Exit code | Meaning |
|---|---|
| 0 | Success |
| 1 | Invalid command or options |
| 2 | Skipped: an excluded process is running |
| 3 | Needs administrator rights |
| 4 | One or more steps failed |
| 5 | `watch` refused: the app or another watch is running |
| 6 | Settings file could not be read |

## Project layout

```
src\            engine: clearing, stats, settings, startup, tray, triggers
src\ui\         Direct2D window, views and widgets
src\cli\        ClearMemoryCLI.exe (uses the shared engine files in src\)
src\version.h   the version number (bump it to release)
.github\        build and release workflows
src\ui\icons_gen.h, theme_gen.h
res\            icon, manifest, version info
tools\          
```

## Notes

- Clearing the standby list drops Windows' file cache, so apps may load a little slower afterwards while the cache refills.
- Not code-signed, so Windows SmartScreen may warn the first time it runs.
