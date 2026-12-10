# Build the Clarus add-on for NVDA

Use 64-bit Windows with Visual Studio 2022 or Visual Studio Build Tools 2022,
the **Desktop development with C++** workload, and the current MSVC v143
toolset and Windows SDK. Install CMake 3.24 or later and Python 3.9 or later
and make them available on PATH.

From the repository root in PowerShell, run:

```powershell
cmake -S packaging/nvda -B build/nvda-msvc -G "Visual Studio 17 2022" -A x64
cmake --build build/nvda-msvc --config Release
```

CMake generates the Visual Studio projects. MSBuild uses Microsoft's C
compiler, linker, and resource compiler to build the data compiler, table
generators, and ECI DLL. The package includes the DLL with its embedded
language packs, the NVDA driver, and the required notices.

The resulting package is `build/nvda-msvc/clarus-0.1.0.nvda-addon`. Open it
while x64 NVDA 2026.1 is running, accept installation, and restart NVDA.
Press NVDA+Ctrl+S and choose **Clarus**. In NVDA's Voice settings, select a
language and adjust rate, pitch, and volume. The initial version targets
x64 NVDA and declares 2026.1 as its compatibility baseline.

To check the driver in NVDA, read a document continuously, interrupt speech
and start reading again, then pause and resume. Check that the reading cursor
follows speech and try a second voice language in the Voice settings.
