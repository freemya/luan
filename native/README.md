# Luan — Game Translator (Native Qt edition)

Native Windows x64 desktop application written in C++17 and Qt 6. The native application does not require a Python runtime.

## Compatibility target

The target baseline is Windows 10 x64 build 19041 or later, with Windows 11 as a secondary target. A successful Windows Server 2022 CI build does not replace runtime validation on the target Windows 10 machine; that manual validation is still required.

## Build

Requires Visual Studio 2022 (MSVC x64), CMake 3.21+, Qt 6.8 (Widgets, Concurrent, SQL, Network), and the Windows SDK C++/WinRT headers.

```powershell
cmake -S native -B build-native -A x64
cmake --build build-native --config Release
```

The Windows CI workflow builds the Qt application, runs Windows smoke tests for ASCII / UTF-8 / UTF-16LE / GBK scanning, translation-provider request/response parsing, Sysmon XML event parsing, SQLite paging/runtime-event persistence, CSV export, and TLS availability, then creates three artifacts: full portable package, EXE-only update, and dependencies-only update.

## Native module layout

- `string_scanner`: incremental multi-encoding EXE/DLL scanner and SQLite writer.
- `runtime_monitor` + `sysmon_event_parser`: process-tree tracking and Sysmon event ingestion/parsing.
- `runtime_store`: SQLite schema, lifecycle/event persistence, paged queries, and CSV export.
- `ocr_worker` + `region_selector`: asynchronous Windows OCR and screen-region selection.
- `translation_provider`: pluggable online translation interface and MyMemory implementation.
- `subtitle_overlay`: transparent topmost subtitle window with persisted position and display anchoring.

## Implemented in the native branch

- Dark Qt6 desktop UI with persistent game executable path and launch arguments.
- Game launch, stop, PID display, live descendant-process tracking, and process-tree termination.
- Sysmon Operational channel reader for process creation/termination, network connections and DNS queries, driver/image load, remote-thread/process-access, process-tampering detection, file create/delete/stream and timestamp changes, and selected registry events.
- Structured SQLite runtime history with timestamp, PID, event kind, process label, details, paged search, and automatic live refresh.
- Runtime event CSV export with UTF-8 BOM, streamed from SQLite in a background task.
- Incremental EXE/DLL string scanning for ASCII, UTF-8, UTF-16LE, and GBK.
- Scanner source path, byte offset, encoding label, SQLite deduplication, progress, cancellation, and an automated Windows smoke test.
- SQLite-backed paging with first/previous/next/last controls, direct page jumps, multi-row selection, Ctrl+C copying, and context-menu copying of selected rows or the current cell.
- User-selected screen region capture and Windows built-in OCR through C++/WinRT, with selectable English, Simplified/Traditional Chinese, Japanese, Korean, French, German, and Spanish language packs.
- Pluggable translation-provider interface with an online MyMemory provider.
- OCR text stability check, asynchronous translation requests, and a transparent always-on-top subtitle overlay.
- Draggable always-on-top subtitle overlay with persisted position, font size, opacity, original-text display, and OCR sampling settings.
- Separate string and runtime databases under the user's local application data directory.

## Runtime monitoring scope and requirements

When Luan starts a game, it tracks the root process and currently live descendants, then polls the Windows Sysmon Operational channel for relevant records. Sysmon must be installed and configured to emit the event classes you want to observe. Event 7 (image loads) and other high-volume classes can generate substantial log volume. If the channel is unavailable, Luan reports that condition and does not fabricate events.

This is a Sysmon event-log consumer, not a kernel driver. It does not provide complete file read/write auditing, registry-read auditing, or every thread lifecycle event. Coverage depends on Sysmon configuration and Windows event retention. Direct kernel ETW collection and deeper auditing remain future work.

### Sysmon event classes consumed

| Sysmon Event ID | Luan event category |
|---|---|
| 1, 5 | Process creation and termination |
| 2, 11, 15, 23, 26 | File timestamp, creation, stream, and deletion events |
| 3, 22 | Network connections and DNS queries |
| 7 | Image/DLL loads attributed to tracked game processes |
| 8, 10 | Remote-thread creation and process access |
| 12, 13, 14 | Registry key/value create, delete, and rename |
| 25 | Process tampering detection |

Enable the relevant event classes in the Sysmon configuration. High-volume classes such as image loads and process access can create substantial logs. Luan filters captured records to the selected game process tree; it does not change Sysmon's global configuration.

## OCR and translation requirements

OCR uses the Windows.Media.Ocr API. Recognition language availability depends on Windows OCR language packs installed on the computer; install the appropriate language pack if OCR reports that no recognizer is available. Screen capture can fail for exclusive-fullscreen games; borderless/windowed mode is generally more compatible.

The current online provider requires an internet connection and uses MyMemory's public translation endpoint. It supports English, Japanese, Korean, French, German, Spanish, and Traditional Chinese source-language pairs. The provider interface is designed to allow additional services, but an offline translation engine is not yet included. Translation service rate limits and availability are outside Luan's control.

## Remaining work

- Direct kernel ETW collection and broader file/registry/thread auditing.
- Offline translation provider and configurable provider credentials/endpoints.
- Additional subtitle styling controls (font family, text color, background color).
- End-to-end manual validation on the target Windows 10 build and representative games, including exclusive-fullscreen capture and Sysmon configuration coverage.
