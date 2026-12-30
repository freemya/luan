# Luan Runtime Inspector — Native Qt edition

A native Windows x64 desktop application built with C++17 and Qt 6 Widgets. No Python runtime is required.

## Build

Requires Visual Studio 2022 (MSVC x64), CMake 3.21+, and Qt 6.8 Widgets + Concurrent.

```powershell
cmake -S native -B build-native -A x64
cmake --build build-native --config Release
```

## Portable package

The GitHub Actions workflow installs Qt 6.8.3 and uses `windeployqt` to assemble the EXE with the Qt DLLs and platform plugins required at runtime. Keep the deployed DLLs and plugin folders alongside the EXE.

## Current migration status

- [x] Qt 6 dark desktop shell with navigation and dashboard
- [x] EXE/DLL selection and background ASCII string scan
- [ ] UTF-8 / UTF-16LE / GBK decoding and SQLite-backed result paging
- [ ] Process launch and runtime behavior monitoring
- [ ] Sysmon event integration
- [ ] Game-region OCR and online translation

The Qt UI is a native migration baseline; the remaining modules are not yet feature-complete. Existing Python branches remain available as fallback.
