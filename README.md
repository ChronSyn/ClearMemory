# Clear Memory

#### The problem

Windows 10 (and 11) is great at memory management, except when it's not. For example, in my main workstation, I run 64GB RAM. As such, Windows caches a lot of data, and after a few days of running, it's not uncommon for it to be using 50GB of RAM with very few programs running. Windows 11 is better than Windows 10 used to be in this regard, but it's still hot garbage.

This becomes a problem as Windows will often start freezing momentarily.

#### The solution
An open source project that runs on any Windows PC from Windows 7 or later (tested on W11) that can be set to clear the memory on a timer or according to free memory. You can also clear them manually using a button inside the application.

A small Windows tray utility (ChronSyn) that frees memory by clearing:

1. Process working sets
2. The modified page list
3. The priority 0 standby list
4. The standby list

Single portable `.exe` with no installer. Written in C++ with Win32 + Direct2D/DirectWrite, so no runtime needed (i.e. no need for dotnet or similar).

Tested on Windows 11 x64, but targets Windows 7 to Windows 11, x64 and x86 and should work on them too.

#### Usage
This program runs as a desktop app and can be minimized to the notification area. The checkbox controls enabling and disabling the auto-clear functionality. A CLI version is also included with v2.


## What it clears

The steps run in this order, because each one feeds the next.

| Step | What it is | Effect of clearing it |
|---|---|---|
| **Working sets** | The physical memory each running process is currently using. | Pages are taken out of processes, not deleted: unchanged pages move to the standby list, changed pages to the modified list. "In use" drops. A process that needs a page again gets it back from those lists, or from disk if it has since been reused, so apps can respond more slowly while they do. |
| **Modified page list** | Pages that were changed, are no longer in a process, and haven't been written to disk yet (page file or the file they belong to). | The pages are written to disk, then moved to the standby list. Causes disk writes; on its own this step doesn't free memory. |
| **Priority 0 standby list** | The lowest of the standby list's eight priority levels (0–7). Windows reuses these pages first. | Only the lowest-priority cached data is dropped, so it has the smallest effect on performance of the standby steps. |
| **Standby list** | Cached data (recently used files and pages) that no process is using. Windows serves reads from it instead of the disk and hands it out instantly when memory is needed. | All cached data is moved to the free list. Anything that was cached has to be read from disk again the next time it's needed, so apps and files can load more slowly until the cache refills. |

Standby memory already counts as **Available**, so clearing it raises *Free* memory but not *Available*. Clearing working sets is what lowers *In use*; flushing the modified list lowers *Modified*.

**SSD-friendly mode** skips Working sets and Modified page list, the two steps that lead to pagefile writes, and clears only the standby lists, which writes nothing. In use doesn't go down in this mode; cached memory is freed instead. Turn it on from the "Before you start" page, in Settings › What to clear, or with `--ssd-friendly` in the CLI.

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

- Every time it starts, it shows the disclaimer (see below); choose **I agree** to continue or **Exit** to quit. It then runs in the notification area. Click the tray icon to open the window; right-click for the menu.
- Opened without administrator rights (needed to clear memory), it asks whether to restart as admin, with a "Don't ask again" option. **Settings › Launch as administrator** sets this to Ask, Always (go straight to the UAC prompt) or Never. Without admin rights it runs in monitoring-only mode, with **Restart as admin** available.
- **Clear now** runs the selected steps on a background thread; the window shows each step's progress and the taskbar button fills while it runs.
- **Usage over time** graph: choose a range from 1 minute to 24 hours. While the window is open it updates 10 times a second for smooth movement; **Settings › Smooth graph** turns that off to use less CPU. With the window closed, memory is sampled once a second. Each sample is stored with the time it was taken, so periods when the PC was asleep (or the app wasn't running) show as a "No data" gap.
- **Page file** button on the graph: adds two lines and extends the scale to your RAM plus the maximum page file size set in Windows. The dashed line marks where RAM ends; the tinted area above it is the page file. The values are listed under the graph and shown when you point at it. Click a name under the graph to hide or show its line.
  - **Committed**: memory promised to apps, from RAM and page file together. Its limit is RAM plus the maximum page file size.
  - **Page file**: how much of the page file is in use, out of its maximum size. If Windows manages the size, the maximum is Microsoft's documented one: three times RAM or 4 GB, whichever is larger, up to an eighth of the drive. The result of a clear also shows how much this changed.
- **When memory is nearly used up** (90% of the Committed limit), a notification names the three apps using the most. Clearing can't fix this, and nothing is closed for you. Automatic clears skip Working sets and Modified page list while it lasts. **Clear now** still runs every step you selected. The warning can be turned off in **Settings › Notifications**.
- The low-memory trigger sends a notification instead of clearing when only the standby lists would be cleared (for example in SSD-friendly mode), because that can't raise available memory.
- **Title and taskbar text**: the window title shows live figures, for example `39% used · 38.1 GB free - Clear Memory`. Tick any of Used %, Used GB, Free % and Free GB in **Settings › Title and taskbar text**; with none ticked, only the name is shown. "Free" is the app's *Available* figure. To see the text on the Windows 11 taskbar, set **Settings › Personalization › Taskbar › Taskbar behaviors › Combine taskbar buttons and hide labels** to *Never* or *When taskbar is full*.
- Settings: timer and low-memory triggers (each on/off independently, with a cooldown), which steps to run (or SSD-friendly mode), process exclusions (type a name, pick from running processes, or browse for a program file), notifications, theme, start with Windows, settings location (AppData or portable), export/import.
- **Settings › Page file** changes the size of the Windows page file (needs admin rights, and a restart to take effect):
  - **Managed by Windows** (recommended), or a **Custom size** with a minimum and maximum. Drag the two handles or type a size in MB or GB. A line on the slider shows how much space is available on the drive (free space plus the current page file). The striped part after it can't be chosen.
  - It warns when a size could cause problems: too small for the memory in use now, more than 90% of the space available, or more than the drive has room for.
  - Nothing changes until you choose **Apply** and confirm. You can then restart straight away or later.
  - If you have several page files, or none, it shows what is set and links to the Windows settings instead.
  - These sizes are a Windows setting, so they aren't part of Export and Import.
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
| `--wait <pid>` | Internal: wait for the copy with that process ID to exit (used when restarting as admin) |
| `--accepted` | Internal: carries over an accepted disclaimer when restarting as admin; only honoured together with `--wait` from a running copy of the same exe |

The taskbar jump list also offers **Clear now** and **Pause or resume automatic clearing**.

## Command-line version (ClearMemoryCLI.exe)

`ClearMemoryCLI.exe` is built next to the app and does the same clearing with no window, for scripts and scheduled jobs.
It never shows a UAC prompt: run it from an elevated terminal (or a task set to run with highest privileges).

```
ClearMemoryCLI clear --agree-disclaimer
    clear once, then exit
ClearMemoryCLI clear --agree-disclaimer --steps ws,standby
    only some steps (ws, modified, p0, standby, all)
ClearMemoryCLI watch --agree-disclaimer --every 30m
    clear every 30 minutes until Ctrl+C
ClearMemoryCLI watch --agree-disclaimer --below 20 --cooldown 10m
    clear when available memory drops below 20%
ClearMemoryCLI status --json
    memory figures as JSON
ClearMemoryCLI disclaimer
    show the disclaimer
ClearMemoryCLI help
    all options
```

| Command | What it does |
|---|---|
| `clear` | Clear memory once, then exit. Needs `--agree-disclaimer` and admin rights. |
| `watch` | Clear on a timer and/or when memory runs low, until Ctrl+C. Follows the same rules as the app when memory is nearly used up or only the standby lists are selected. Needs `--agree-disclaimer` and admin rights. |
| `status` | Show memory usage, including committed memory and the page file. |
| `disclaimer` | Show the disclaimer. |
| `help` (or `--help`, `-h`, `/?`) | Show all commands and options. |
| `version` (or `--version`) | Show the version number. |

| Option | Used with | What it does |
|---|---|---|
| `--agree-disclaimer` | `clear`, `watch` | Accept the disclaimer. Required to clear. |
| `--steps <list>` | `clear`, `watch` | Steps to run, comma-separated: `ws`, `modified`, `p0`, `standby`, or `all`. |
| `--ssd-friendly` | `clear`, `watch` | Skip working sets and the modified list, so nothing is written to the pagefile. |
| `--exclude <list>` | `clear`, `watch` | Extra process names that block clearing, e.g. `game.exe,obs64.exe`. Added to the app's exclusions. |
| `--force` | `clear`, `watch` | Clear even if an excluded process is running. |
| `--every <time>` | `watch` | Clear on a timer, e.g. `90s`, `30m`, `2h` (minimum 10s; a plain number means minutes). `off` turns it off. |
| `--below <percent>` | `watch` | Clear when available memory drops below this percentage (1–95). `off` turns it off. |
| `--cooldown <time>` | `watch` | Minimum time between low-memory clears (default `10m`). |
| `--allow-concurrent` | `watch` | Run even if the Clear Memory app or another `watch` is running. |
| `--config <file>` | all | Read settings from this file. |
| `--no-config` | all | Ignore the app's settings file. |
| `--json` | all | Machine-readable output, one JSON object per line. |
| `--quiet` (or `-q`) | all | Print only errors. |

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
| 7 | Disclaimer not accepted (add `--agree-disclaimer`) |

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


#### DISCLAIMER

The app shows this disclaimer every time it starts, and it can't be used until you choose **I agree**. You can read it again from Settings › About › Disclaimer. `ClearMemoryCLI` needs `--agree-disclaimer` to `clear` or `watch` (see the text with `ClearMemoryCLI disclaimer`).

**How clearing uses your drive**
Clearing the modified page list writes data that is waiting in memory to your drive, mostly to the pagefile. Clearing working sets moves more data onto that list, so it leads to more writes. Clearing the standby list writes nothing, but data it held has to be read from the drive again when it is next needed.

**SSD wear**
SSDs are rated for a limited amount of data written over their life, shown as TBW (terabytes written). A typical 1 TB drive is rated at around 600 TBW, so a clear that writes 15 GB uses about 0.0025% of it. Frequent clearing adds up. To keep writes low, turn on SSD-friendly mode (in Settings, or `--ssd-friendly` in the CLI), clear less often, or use the low-memory trigger instead of a timer.

**Performance**
After a clear, apps and files can load more slowly until Windows rebuilds its cache.

**No warranty**
Clear Memory is provided "as is", without warranty of any kind. It may contain errors and may not meet your requirements. You use it at your own risk and are responsible for your system and data, including backups. ChronSyn is not liable for any damage, data loss or other loss resulting from its use.


<img src="./docs/built_with_resentment.png" />