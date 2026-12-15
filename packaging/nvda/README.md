# Build the Clarus ECI add-on for x64 NVDA with MSVC

This optional build uses the legacy ECI interface. It has its own add-on and synthesizer ID, `clarusEci`, so it can coexist with the [multiarchitecture Clarus driver](../../docs/nvda.md).

Use 64-bit Windows with Visual Studio 2022 or Visual Studio Build Tools 2022,
the **Desktop development with C++** workload, and the current MSVC v143
toolset and Windows SDK. Install CMake 3.24 or later and Python 3.9 or later
and make them available on PATH.

From the repository root in PowerShell, run these commands.

```powershell
cmake -S packaging/nvda -B build/nvda-msvc -G "Visual Studio 17 2022" -A x64
cmake --build build/nvda-msvc --config Release
```

CMake generates the Visual Studio projects. MSBuild uses Microsoft's C
compiler, linker, and resource compiler to build the data compiler, table
generators, and ECI DLL. The package includes the DLL with its embedded
language packs, the NVDA driver, and the required notices.

The resulting package is `build/nvda-msvc/clarus-eci-1.0.0.nvda-addon`. Open it
while x64 NVDA 2026.1 is running, accept installation, and restart NVDA.
Press NVDA+Ctrl+S and choose **Clarus ECI**. In NVDA's Voice settings, select a
language and one of the eight ECI variants. Selecting a variant loads its
gender, head size, inflection, roughness, and breathiness. Rate, pitch, and
volume retain their current settings. You can adjust these settings and
choose a sample rate, pause mode, dictionaries, year reading, and ECI tag
processing. The phrase prediction switch sets ECI's instance default.
Clarus currently records that setting without changing synthesized speech.
The add-on targets x64 NVDA and declares 2026.1 as its compatibility baseline.

When a release tag such as `v1.0.0` or `1.0.0` is pushed, GitHub Actions
builds the add-on if the tag matches the version in `build.zig.zon`. The package
is available under **Artifacts** on the workflow run.

To check the driver in NVDA, read a document continuously, interrupt speech
and start reading again, then pause and resume. Check that the reading cursor
follows speech and try a second voice language in the Voice settings.
