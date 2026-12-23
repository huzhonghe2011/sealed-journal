# 构建封存日记

简体中文 · [English](BUILD.en.md) · [用户说明](../README.md)

## 工具与依赖

项目使用 C++20、Win32、llvm-mingw、LLD 和静态 libsodium。选择与构建宿主匹配的 UCRT 版 llvm-mingw。一个工具链可同时构建 Windows x64 和 ARM64。自动化构建固定使用 llvm-mingw 20261202 和 libsodium 1.0.22，并在下载时核验 SHA-256。[工作流](../.github/workflows/build-release.yml) · [llvm-mingw 发布页](https://github.com/mstorsjo/llvm-mingw/releases)

下载并核验含 `configure` 的 libsodium 官方源码发行包。两个目标使用同一份源码，并用同一套 llvm-mingw 分别编译。已有匹配的静态库时，可按下表放置。头文件目录要包含 `sodium.h` 和完整的 `sodium/` 子目录。MSVC 的 `.lib` 或另一种 CRT 构建的静态库不能混用。[libsodium 官方发行文件](https://download.libsodium.org/libsodium/releases/) · [安装说明](https://doc.libsodium.org/installation)

| 目标 | 头文件目录 | 静态库 |
| --- | --- | --- |
| x64 | `third_party/sodium/x64/include/` | `third_party/sodium/x64/lib/libsodium.a` |
| ARM64 | `third_party/sodium/arm64/include/` | `third_party/sodium/arm64/lib/libsodium.a` |

在 Windows 上，使用 **MSYS2 MSYS Bash** 和 GNU make 准备依赖。建议工具链、源码和构建目录使用无空格路径。下面示例假设项目位于 `C:\src\sealed-journal`，libsodium 已解压到 `C:\src\libsodium-1.0.22`。MSYS2 提供 shell 与 make，脚本会使用指定的 llvm-mingw 编译。

```bash
pacman -S --needed make
cd /c/src/sealed-journal
export LLVM_MINGW_ROOT=C:/tools/llvm-mingw
bash scripts/build-sodium.sh x64 /c/src/libsodium-1.0.22
bash scripts/build-sodium.sh arm64 /c/src/libsodium-1.0.22
cp /c/src/libsodium-1.0.22/LICENSE third_party/sodium/libsodium-LICENSE.txt
```

脚本在 `build/sodium-x64/` 和 `build/sodium-arm64/` 下配置，并将产物安装到上表目录。更换工具链或依赖版本时，清理旧构建目录和对应的依赖安装，再重新生成。工具链及预编译依赖不随源码分发。

## 编译与测试

回到 PowerShell，在项目根目录运行以下命令。默认目标为 `arm64`。

```powershell
Set-Location C:\src\sealed-journal
$env:LLVM_MINGW_ROOT = 'C:\tools\llvm-mingw'
.\build.ps1 all
```

| 命令 | 用途 |
| --- | --- |
| `.\build.ps1 x64` / `.\build.ps1 arm64` | 构建一个目标的 GUI，输出到 `dist/<arch>/Journal.exe` |
| `.\build.ps1 all -CompileTests` | 构建两种 GUI 及 `build/<arch>/JournalTests.exe` |
| `.\build.ps1 x64 -Test` / `.\build.ps1 arm64 -Test` | 构建并执行对应架构的控制台测试 |
| `.\build.ps1 all -Test` | 执行两套测试，再验证 v1 和 v2 加密存档的双向互读 |
| `.\build.ps1 clean` | 删除生成的 `build/` 和 `dist/`，保留已安装依赖 |

`all -Test` 要求宿主能运行两种 Windows 二进制，例如支持 x64 仿真的 Windows 11 ARM64。Windows x64 可用 `x64 -Test` 和 `arm64 -CompileTests`。Linux 可用 PowerShell 7、Linux 宿主版 UCRT llvm-mingw 和针对两个 Windows 目标的静态 libsodium 执行 `./build.ps1 all -CompileTests`。Linux 上要直接用 libsodium 的 `configure --host=<triple>` 和对应的 llvm-mingw 工具构建依赖，`scripts/build-sodium.sh` 使用 MSYS2 的 `cygpath`。交叉编译只验证构建，Windows 运行验证见[测试与验收](../TESTING.md)。

可用 `-Toolchain` 或 `LLVM_MINGW_ROOT` 指定工具链根目录，也可用 PATH 提供对应 triple 的 `clang++` 与 `windres`。`-SodiumRoot` 或 `JOURNAL_SODIUM_ROOT` 指向含 `x64/` 和 `arm64/` 的依赖父目录。`-Compiler` 和 `-Windres` 可指定其他工具包装器，支持在名称中使用 `{triple}`。资源工具须接受 GNU windres 参数。

## 打包与发布

GitHub Actions 构建两个架构，核验 PE 的字符串和数字版本，生成 `journal-release` 构建产物。正式标签构建还检查标签与 EXE 的版本一致。原生 x64、原生 ARM64 及双向互读作业都应通过，再采用同一个已验收提交的包。

v2.1.0 对应 `Journal-v2.1.0-windows-x64.zip`、`Journal-v2.1.0-windows-arm64.zip` 和 `SHA256SUMS.txt`。每个 ZIP 含对应的 `Journal.exe`、项目 `LICENSE` 和 `libsodium-LICENSE.txt`。自行打包时沿用该布局，并用 `Get-FileHash -Algorithm SHA256` 生成校验值。维护者完成 [Windows 11 验收](../TESTING.md#windows-11-手动验收) 后，核对最终说明、附件和校验值，再在 GitHub Releases 发布。 [libsodium 许可](https://github.com/jedisct1/libsodium/blob/master/LICENSE)

本地沿用同一份打包逻辑。准备好同一提交的两个 EXE 和两份许可证，完成测试后在仓库根目录用 PowerShell 运行 `.\scripts\package.ps1`。脚本核对架构、文件版本和产品版本，在 release/ 下生成候选文件。请先移走该目录中需要保留的旧产物。该入口不会编译、上传或发布。
