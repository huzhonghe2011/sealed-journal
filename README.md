# Sealed Journal · 封存日记

封存日记是面向 Windows 11 的完全离线日记应用。可在锁定时写草稿，每次封存向存档追加一条记录。阅读历史需要阅读密码。v2 将标题、正文和原始记录时间一并加密，并支持用独立写入密码和 Ed25519 签名认证封存。

[下载 Windows x64 或 ARM64](https://github.com/huzhonghe2011/sealed-journal/releases) · [中英文操作指南](docs/user-guide.md) · [v1.2.0 发行说明](docs/releases/v1.2.0.md)

- **开始写作**　在「文件」中新建或打开日记。输入标题（可选）及正文，按 **Ctrl+S** 封存。自由封存为默认模式。授权封存每次询问写入密码。
- **阅读历史**　在「日记 → 解锁阅读」输入阅读密码。左栏显示标题和原始时间，右栏阅读正文。拖动分割线或用方向键调整比例。
- **沿用旧存档**　合法 v1 存档可继续使用。若要使用标题或写入认证，通过「工具 → 日记迁移」创建独立的 v2 存档。先备份源档，再迁移。
- **安全边界**　哈希链和本地 DPAPI 检查点帮助检测已知历史回滚。v2 签名验证历史上的封存策略。首次使用或丢失本地锚点后，整档替换可能无法被发现；系统失陷和文件删除也超出这些保护。阅读密码丢失可能让历史永久无法解密。[威胁模型与恢复](SECURITY.md)

Sealed Journal runs locally on Windows 11, with native x64 and ARM64 packages. Draft while locked and press **Ctrl+S** to seal. A reading password unlocks the archive. V2 offers encrypted titles and optional Ed25519 writing authentication using a separate password. Old v1 archives stay in their original format until you explicitly create a new copy with **Tools → Journal migration**. Follow the [English user guide](docs/user-guide.md#english) and read the [security boundaries](SECURITY.md#english-security-summary).

## 开发与构建

项目使用 C++20、原生 Win32、llvm-mingw、LLD 和静态 libsodium。GitHub Actions 验证两种架构并在维护者推送发行标签后按工作流打包。用户运行时无需联网。

### 准备工具和依赖

1. 安装与构建宿主匹配的 **UCRT** 版 llvm-mingw 工具链。将其根目录记为 `LLVM_MINGW_ROOT`，其中应有 `bin`。一个工具链供两个目标使用。[llvm-mingw 发布页](https://github.com/mstorsjo/llvm-mingw/releases)
2. 准备同一 llvm-mingw 工具链各自编译的 x64、ARM64 静态 libsodium。已有这两个依赖时，可直接按下表放置文件。头文件目录需包含 `sodium.h` 和完整的 `sodium/` 子目录。
3. 从源码准备依赖时，下载官方维护的 libsodium 源码发行包及对应签名，按上游说明验证，解压到例如 `C:\src\libsodium`。选含 `configure` 的 source tarball。两个架构使用同一份已核验的源码。[官方发行文件](https://download.libsodium.org/libsodium/releases/) · [安装说明](https://doc.libsodium.org/installation)

| 目标 | 头文件目录 | 静态库 |
|---|---|---|
| x64 | `third_party/sodium/x64/include/` | `third_party/sodium/x64/lib/libsodium.a` |
| ARM64 | `third_party/sodium/arm64/include/` | `third_party/sodium/arm64/lib/libsodium.a` |

可用 MSYS2 的 **MSYS Bash** 和 GNU make 准备依赖。下面假设项目解压到 `C:\src\encrypted-journal`，工具链在 `C:\tools\llvm-mingw`。MSYS2 提供 shell 和 make，编译器仍是指定的 llvm-mingw。首次安装 make 可在该 shell 执行 `pacman -S --needed make`。Autoconf 构建目录建议使用无空格路径。

```bash
cd /c/src/encrypted-journal
export LLVM_MINGW_ROOT=/c/tools/llvm-mingw
bash scripts/build-sodium.sh arm64 /c/src/libsodium
bash scripts/build-sodium.sh x64   /c/src/libsodium
```

脚本分别在 `build/sodium-arm64` 和 `build/sodium-x64` 配置、构建并安装到上表路径。更换依赖版本或工具链时，先清理旧的构建产物，再重新生成两套依赖。二进制依赖和工具链均不随源码包分发。静态库应来自对应架构和 CRT，不能拿 MSVC 的 `.lib` 或另一套 MinGW 发行版的静态库代用。发布含 libsodium 的可执行文件时应随发行物保留上游版权和许可声明。[工具链兼容性](https://github.com/mstorsjo/llvm-mingw#known-issues) · [libsodium 许可](https://github.com/jedisct1/libsodium/blob/master/LICENSE)

### 构建与测试

回到 **PowerShell**，在项目根目录运行。命令里的路径按实际安装位置调整。

```powershell
Set-Location C:\src\encrypted-journal
$env:LLVM_MINGW_ROOT = 'C:\tools\llvm-mingw'

.\build.ps1 arm64
.\build.ps1 x64
# 一次构建两个目标
.\build.ps1 all
```

| 命令 | 结果 |
|---|---|
| `.\build.ps1 arm64 -Test` | 构建 ARM64 GUI 和控制台测试，在本机运行 ARM64 测试 |
| `.\build.ps1 x64 -Test` | 构建 x64 GUI 和控制台测试，在本机运行 x64 测试 |
| `.\build.ps1 all -Test` | 运行两套测试，随后两个架构各创建一个真实加密存档，由另一架构验证、解锁、逐字读取 |
| `.\build.ps1 clean` | 删除本仓库的 `build/` 和 `dist/` 生成目录，保留已安装的依赖 |
| `.\dist\arm64\Journal.exe` | 启动 ARM64 原生界面 |

双向互读需要宿主可以执行两种架构的程序。Windows 11 ARM 上需可用的 x64 仿真环境。使用 `build.ps1 all -CompileTests` 可只构建两套 GUI 和测试程序。PowerShell 7 也可配合 Linux 宿主的 UCRT llvm-mingw 与两架构静态 libsodium 交叉编译。工作流在 Windows x64 和 Windows ARM64 运行器上分别执行原生测试，通过加密夹具构建产物交换验证两个协议的双向互读。

默认工具名为 `aarch64-w64-mingw32-clang++`、`x86_64-w64-mingw32-clang++` 和对应前缀的 `windres`。脚本会检查目标 triple，并在任一工具失败时中止。它先编译 Win32 资源，再逐单元编译 C++、用 LLD 静态链接并复制结果。产物分别是 `dist/arm64/Journal.exe` 和 `dist/x64/Journal.exe`。

可用 `-Toolchain` 覆盖工具链根目录，或省略该参数及环境变量，让脚本从 PATH 发现目标 wrapper。`-SodiumRoot` 或 `JOURNAL_SODIUM_ROOT` 指向含 `arm64/` 和 `x64/` 的依赖父目录。自定义 wrapper 可通过 `-Compiler`、`-Windres` 指定，名字里允许 `{triple}` 占位符。资源工具须支持 GNU windres 风格参数。

```powershell
.\build.ps1 all -Test -Toolchain 'C:\tools\llvm-mingw' -SodiumRoot 'D:\deps\sodium'
```


## 协议与维护

| 文档 | 内容 |
| --- | --- |
| [v1 格式](docs/protocol-v1.md) | 已发布的原始固定格式 |
| [v2 格式](docs/protocol-v2.md) | 字节级布局、域隔离、签名和迁移来源、DPAPI 检查点 |
| [安全说明](SECURITY.md) | 角色权限、可信锚点、密码和密钥轮换、恢复 |
| [测试与验收](TESTING.md) | 自动化验证范围、真实执行环境和待执行项目 |
| [变更清单](CHANGES.md) | 版本记录、代码与文档变更 |
