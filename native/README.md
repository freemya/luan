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
- [ ] UTF-8 / UTF-16LE / GBK scanning and SQLite-backed paging
- [ ] Runtime behavior monitoring and Sysmon integration

Important: the translation page currently communicates the intended workflow but is not operational in this C++ build. The existing Python branch retains the working OCR/translation implementation.
