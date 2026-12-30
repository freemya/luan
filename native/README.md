# Luan Runtime Inspector — Native C++ edition

Native Windows rewrite track. Uses Win32 controls and the MSVC C++ runtime linked statically (/MT); no Python or .NET runtime is required.

## Build

On Windows with Visual Studio 2022 Build Tools (Desktop development with C++) and CMake:

```powershell
cmake -S native -B build-native -A x64
cmake --build build-native --config Release
```

Output: build-native/Release/LuanRuntimeInspector.exe

## Migration status

- [x] Native Win32 application shell
- [x] EXE/DLL file picker
- [x] Background cancellable ASCII string scan with progress
- [ ] UTF-8 / UTF-16LE / GBK decoding and SQLite-backed result paging
- [ ] Process launch and runtime behavior monitoring
- [ ] Sysmon event integration
- [ ] Game-region OCR and online translation

This branch is a migration baseline, not yet a feature-complete replacement. Existing Python branches remain unchanged as fallback.
