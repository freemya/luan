# Luan — Game Translator (Native Qt edition)

Native Windows x64 desktop application written in C++17 and Qt 6. No Python runtime is required by the native executable.

## Build

Requires Visual Studio 2022 (MSVC x64), CMake 3.21+, and Qt 6.8 with Widgets, Concurrent, and SQL modules.

```powershell
cmake -S native -B build-native -A x64
cmake --build build-native --config Release
```

The Windows CI workflow builds the application, runs the native string-scanner smoke test, and creates three artifacts: full portable package, EXE-only update, and dependencies-only update.

## Implemented in the native branch

- Dark Qt6 desktop shell with persistent game executable path and launch arguments.
- Game launch, stop, PID display, and currently live descendant-process tracking.
- Process-tree termination when Stop is requested.
- Sysmon Operational channel reader for process creation, network connections, file creation/deletion, and selected registry events.
- Structured SQLite runtime history with timestamp, PID, event kind, process label, details, keyword search, and paging.
- Incremental EXE/DLL string scanning for ASCII, UTF-8, UTF-16LE, and GBK.
- Scanner byte offsets, source path, encoding labels, SQLite deduplication, progress reporting, and cancellation.
- Independent string and runtime databases under `%LOCALAPPDATA%\Freemya\Luan`.

## Runtime monitoring scope and requirements

The monitor starts automatically when Luan launches a game. It tracks the root process and currently live descendants, then polls the Windows Sysmon Operational channel for relevant records. Sysmon must be installed and configured to emit the event classes you want to observe. If the channel is missing or inaccessible, Luan reports that condition and does not fabricate events.

This implementation is a Sysmon event-log consumer, not a kernel driver. It does not provide complete file read/write auditing or registry-read auditing. Sysmon event coverage depends on the installed Sysmon configuration. Direct kernel ETW collection and more complete audit coverage remain future work.

## Not yet ported to the native C++ application

- User-selectable screen rectangle and OCR engine.
- Translation provider abstraction and online/offline translation.
- Transparent always-on-top subtitle overlay.
- Dedicated settings page and full subtitle/OCR configuration.

The existing Python implementation remains in the repository as the reference for the previously working OCR and translation workflow. These features are not claimed to be available in the current native executable until they are ported and tested.
