# Build Sealed Journal

[简体中文](BUILD.md) · English · [User guide](../README.en.md)

## Tools and dependencies

The project uses C++20, Win32, llvm-mingw, LLD, and static libsodium. Choose a UCRT llvm-mingw build that matches your build host. One toolchain can target both Windows x64 and ARM64. CI pins llvm-mingw 20261202 and libsodium 1.0.22 and checks the downloads against their SHA-256 hashes. [Workflow](../.github/workflows/build-release.yml) · [llvm-mingw releases](https://github.com/mstorsjo/llvm-mingw/releases)

Download and verify an official libsodium source release containing `configure`. Build it for both architectures from the same source with the same llvm-mingw toolchain. If you already have matching static libraries, use the layout below. The include folder needs `sodium.h` and the entire `sodium/` subfolder. MSVC `.lib` files and libraries built for a different CRT are incompatible. [Official libsodium releases](https://download.libsodium.org/libsodium/releases/) · [Installation](https://doc.libsodium.org/installation)

| Target | Include directory | Static library |
| --- | --- | --- |
| x64 | `third_party/sodium/x64/include/` | `third_party/sodium/x64/lib/libsodium.a` |
| ARM64 | `third_party/sodium/arm64/include/` | `third_party/sodium/arm64/lib/libsodium.a` |

On Windows, use **MSYS2 MSYS Bash** and GNU make to prepare the dependencies. Use paths without spaces for the toolchain, sources, and build files. This example uses `C:\src\sealed-journal` for the repository and `C:\src\libsodium-1.0.22` for the extracted source. MSYS2 provides the shell and make. The script compiles with the designated llvm-mingw toolchain.

```bash
pacman -S --needed make
cd /c/src/sealed-journal
export LLVM_MINGW_ROOT=C:/tools/llvm-mingw
bash scripts/build-sodium.sh x64 /c/src/libsodium-1.0.22
bash scripts/build-sodium.sh arm64 /c/src/libsodium-1.0.22
cp /c/src/libsodium-1.0.22/LICENSE third_party/sodium/libsodium-LICENSE.txt
```

The script configures under `build/sodium-x64/` and `build/sodium-arm64/` and installs to the paths above. When changing the toolchain or dependency version, clean the old build directories and corresponding dependency installs, then regenerate them. The source distribution omits the toolchain and prebuilt dependencies.

## Compile and test

Return to PowerShell and run these commands from the repository root. The default target is `arm64`.

```powershell
Set-Location C:\src\sealed-journal
$env:LLVM_MINGW_ROOT = 'C:\tools\llvm-mingw'
.\build.ps1 all
```

| Command | Purpose |
| --- | --- |
| `.\build.ps1 x64` / `.\build.ps1 arm64` | Build one GUI target into `dist/<arch>/Journal.exe` |
| `.\build.ps1 all -CompileTests` | Build both GUIs and `build/<arch>/JournalTests.exe` |
| `.\build.ps1 x64 -Test` / `.\build.ps1 arm64 -Test` | Build and run the console suite for one architecture |
| `.\build.ps1 all -Test` | Run both suites and exchange encrypted v1 and v2 archives in both directions |
| `.\build.ps1 clean` | Remove generated `build/` and `dist/` directories and keep the installed dependencies |

`all -Test` requires a host that can run both Windows binaries, such as Windows 11 ARM64 with x64 emulation. On Windows x64, use `x64 -Test` and `arm64 -CompileTests`. On Linux, PowerShell 7, Linux-hosted UCRT llvm-mingw, and two static libsodium builds for the Windows targets support `./build.ps1 all -CompileTests`. Build the Linux-hosted dependencies with libsodium's `configure --host=<triple>` and the corresponding llvm-mingw tools. The provided `scripts/build-sodium.sh` uses MSYS2's `cygpath`. For Windows runtime verification, see [Testing and acceptance](../TESTING.md).

Set `-Toolchain` or `LLVM_MINGW_ROOT` to the toolchain root, or put the target-prefixed `clang++` and `windres` on PATH. `-SodiumRoot` or `JOURNAL_SODIUM_ROOT` points to the dependency directory containing `x64/` and `arm64/`. `-Compiler` and `-Windres` select alternative wrappers and accept `{triple}` in the names. The resource compiler must accept GNU windres arguments.

## Package and release

GitHub Actions builds both architectures, checks string and numeric PE versions, and uploads the `journal-release` artifact. Tag builds also check that the tag matches the executable version. Wait for the native x64, native ARM64, and bidirectional archive exchange jobs to pass, and use the packages from the same accepted commit.

The v2.1.0 files are `Journal-v2.1.0-windows-x64.zip`, `Journal-v2.1.0-windows-arm64.zip`, and `SHA256SUMS.txt`. Each ZIP contains its architecture's `Journal.exe`, the project `LICENSE`, and `libsodium-LICENSE.txt`. Use the same layout and `Get-FileHash -Algorithm SHA256` if packaging manually. After [Windows 11 acceptance](../TESTING.md#windows-11-手动验收), the maintainer checks the final notes, assets and checksums, then publishes in GitHub Releases. [libsodium license](https://github.com/jedisct1/libsodium/blob/master/LICENSE)

For local packaging, prepare both executables from the same revision and both licenses. After testing, run `.\scripts\package.ps1` from the repository root in PowerShell. The shared script checks both PE architectures and versions and writes candidates to release/. Move any files you need to keep out of that directory first. The script does not compile, upload or publish.
