# Luan — Game Translator (Native Qt edition)

A native Windows x64 C++17 / Qt 6 desktop application. No Python runtime is required.

## App identity

The executable embeds the custom Luan translation icon for Explorer. Qt uses the same icon for the application window and taskbar, and a stable Windows AppUserModelID keeps taskbar grouping consistent.

## Build

Requires Visual Studio 2022 (MSVC x64), CMake 3.21+, and Qt 6.8 Widgets + Concurrent.

```powershell
cmake -S native -B build-native -A x64
cmake --build build-native --config Release
```

The CI workflow materializes the icon asset and uses `windeployqt` to assemble the EXE with required Qt DLLs and platform plugins. Keep the deployed DLLs, plugin folders, and `luan.ico` beside the EXE.

## Product direction

Luan's primary purpose is game-screen translation: select a screen region, OCR source text, translate it into Simplified Chinese, and display a floating subtitle. File string scanning is a secondary utility.

## Current native migration status

- [x] Translation-first dark Qt desktop shell and navigation
- [x] Custom Windows EXE icon and matching window/taskbar identity
- [x] EXE/DLL selection and background ASCII string scan
- [ ] Port game-region selection and OCR engine
- [ ] Port translation provider and floating subtitle overlay
- [x] SQLite-backed string-result storage, keyword search, and 200-row paging\n- [x] Separate string/runtime data folders with open-folder actions\n- [ ] UTF-8 / UTF-16LE / GBK scanning
- [ ] Runtime behavior monitoring and Sysmon integration

Important: the translation page currently communicates the intended workflow but is not operational in this C++ build. The existing Python branch retains the working OCR/translation implementation.\n\n## Local data storage\n\nThe native app stores data under the Windows local application-data directory (`%LOCALAPPDATA%\\Freemya\\Luan`): `Strings\\strings.sqlite` for extracted strings and `Runtime\\runtime.sqlite` for runtime events. String scan results are inserted into SQLite as they are found; the UI queries at most 200 rows per page and applies keyword filters in SQLite. The runtime page has its own folder, database schema, search and paging UI, but event collection is not yet implemented in this native build.
