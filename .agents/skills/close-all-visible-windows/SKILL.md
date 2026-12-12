---
name: close-all-visible-windows
description: Manages an unpackaged process exclusion list, implements Win32 Interop to gracefully close all visible titled windows not on the exclusion list, and adds a "Close all" button to the Launch PivotItem.
---

# Close All Visible Windows Feature

Implement the following startup initialization, Win32 Interop logic, and UI integration:

## 1. Startup Exclusion List Initialization
On application startup, check if `exclude_processes.txt` exists in the unpackaged storage folder (e.g., `AppContext.BaseDirectory`).

- If the file **does not exist**, create it with the following default process names (one per line):

```text
OmApSvcBroker
powershell
pwsh
explorer
WindowsTerminal
M365Copilot
NVIDIA Share
TextInputHost
ApplicationFrameHost
ms-teams
Nahimic3
olk
PowerToys.QuickAccess
Spotify
SystemSettings

```

## 2. Win32 Interop — Graceful Close Method

Create a dedicated method (or helper class) using P/Invoke against `user32.dll` (`EnumWindows`, `IsWindowVisible`, `GetWindowText`, `GetWindowThreadProcessId`, and `PostMessage` with `WM_CLOSE = 0x0010`) that:

1. Reads process names from `exclude_processes.txt` into a case-insensitive `HashSet<string>` (trimming whitespace and ignoring empty lines).
2. Also excludes the current application's own process ID so the app does not close itself.
3. Enumerates all top-level windows using `EnumWindows`:
* Filters for windows where `IsWindowVisible` is `true` and `GetWindowText` returns a non-empty title.
* Resolves the owning process via `GetWindowThreadProcessId` and `Process.GetProcessById`.
* Skips the window if the process name matches any entry in the exclusion list (or if accessing the process throws an exception).
* Sends a graceful close request via `PostMessage(hWnd, WM_CLOSE, IntPtr.Zero, IntPtr.Zero)`.



## 3. Launch `PivotItem` UI Integration

When the `Launch` `PivotItem` is selected, after iterating through `profileFiles` and generating their buttons:

* Append an additional `profileButton` using the same button style/layout.
* **Icon:** Cancel icon (e.g., `SymbolIcon` with `Symbol.Cancel` or equivalent Fluent `FontIcon`).
* **Description / Text:** `Close all`
* **Click Action:** Invoke the graceful close method defined in Section 2.
