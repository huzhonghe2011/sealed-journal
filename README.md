# Encrypted Hash-Chained Journal

Windows 11 原生日记。打开存档后即可写作，按 **Seal entry** 才提交。读取历史时输入密码。每条记录都有独立随机数据密钥，正文、写入时间和当时的 UTC 偏移一起加密。

v1.1.0 面向 Windows 11 x64 和 ARM64，使用 C++20、原生 Win32、llvm-mingw、LLD 和静态 libsodium。程序便携、离线，继续读写原有 v1 存档。新增文件夹拖放、双语界面、加密备份和 Windows 用户范围内的本地历史检查点。

## 1. 准备工具和依赖

1. 在 Windows 11 ARM 上安装 **Windows ARM64 宿主、UCRT** 的 llvm-mingw 工具链。将其根目录记为 `LLVM_MINGW_ROOT`，其中应有 `bin`。一个工具链供两个目标使用。[llvm-mingw 发布页](https://github.com/mstorsjo/llvm-mingw/releases)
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

## 2. 构建与测试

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

双向互读需要宿主可以执行两种架构的程序。Windows 11 ARM 上需可用的 x64 仿真环境。使用 `build.ps1 all -CompileTests` 可只构建两套 GUI 和测试程序。PowerShell 7 也可配合 Linux 宿主的 UCRT llvm-mingw 与两架构静态 libsodium 交叉编译。工作流在 x64 Windows 上运行测试，并在 Windows ARM64 运行器上运行 ARM64 测试和双向存档互读。

默认工具名为 `aarch64-w64-mingw32-clang++`、`x86_64-w64-mingw32-clang++` 和对应前缀的 `windres`。脚本会检查目标 triple，并在任一工具失败时中止。它先编译 Win32 资源，再逐单元编译 C++、用 LLD 静态链接并复制结果。产物分别是 `dist/arm64/Journal.exe` 和 `dist/x64/Journal.exe`。

可用 `-Toolchain` 覆盖工具链根目录，或省略该参数及环境变量，让脚本从 PATH 发现目标 wrapper。`-SodiumRoot` 或 `JOURNAL_SODIUM_ROOT` 指向含 `arm64/` 和 `x64/` 的依赖父目录。自定义 wrapper 可通过 `-Compiler`、`-Windres` 指定，名字里允许 `{triple}` 占位符。资源工具须支持 GNU windres 风格参数。

```powershell
.\build.ps1 all -Test -Toolchain 'C:\tools\llvm-mingw' -SodiumRoot 'D:\deps\sodium'
```

## 3. 第一次使用

1. 在 **文件 → 新建日记 / File → New journal** 中选择父目录、输入尚不存在的文件夹名，并设置密码。再次打开时可用 **Ctrl+O**，也可从资源管理器拖入一个包含 `keys.dat` 和 `journal.dat` 的日记文件夹。程序检查文件配对、版本、算法和公开链。正常打开后处于锁定写入状态。
2. 输入正文，然后点 **封存日记 / Seal entry** 或按 **Ctrl+S**。每条正文可含 1 到 1,048,576 个 UTF-8 字节，支持中文、换行和 emoji。有未封存草稿时，切换存档可选保存到原日记后打开、丢弃后打开，或取消。成功刷盘后即视为已封存，即使本地检查点随后更新失败。
3. **日记 → 验证完整性 / Journal → Verify integrity** 无需密码。状态栏分别显示公开哈希链、当前已阅读密文的认证状态、本地历史检查点。首次使用会显示无既有基准，后续验证才可显示基准匹配。
4. **日记 → 解锁阅读 / Journal → Open archive** 需要密码。按追加顺序，每页至多 32 条，显示写入地当时的本地时间和 UTC 偏移。打开时检查公开链和本地历史。翻页时认证该页密文，选中时解密单条正文。
5. **Ctrl+N** 返回写作，**Ctrl+L** 立即锁定阅读。默认在 Windows 锁屏、用户会话断开、休眠或恢复后结束阅读，保留当前草稿。**设置 / Settings** 可选阅读空闲锁定时间（默认关闭）、语言、系统事件锁定和窗口位置记忆。
6. 解锁后通过 **安全 → 修改密码 / Security → Change password** 改密。成功后自动锁定。改密只更新 `keys.dat`，原有密文逐字节保留。通过 **文件 → 加密备份 / File → Encrypted backup** 选择新的目的文件夹，程序只复制一致的加密文件对。

程序依据 Windows 界面语言选择简体中文或英文。语言切换立即生效。偏好写在 `Journal.exe` 同目录的 `config.ini`，写入失败时使用 `%LOCALAPPDATA%\SealedJournal\config.ini`，下次启动优先读取已存在且可读的回退配置。偏好没有密码、密钥、草稿、最近存档路径或完整性检查开关。历史检查点单独存放。资源管理器及原生文件选择器的系统导航文字由 Windows 提供。

## 4. 从源码审阅写入与读取

| 顺序 | 入口 | 要检查的行为 |
|---|---|---|
| 1 | `src/util/secure_buffer.hpp`、`src/util/utf.cpp` | 敏感字节由不可复制的 RAII 对象持有。UTF-8 与 UTF-16 在 Win32 边界严格转换 |
| 2 | `src/crypto/crypto.cpp`、`key_store.cpp` | libsodium AEAD、sealed box、密码派生、主密钥包装和临时密钥文件校验 |
| 3 | `src/journal/serializer.hpp`、`block.cpp` | 显式小端读写，验证长度上限，认证关联数据，计算规范序列化的块哈希 |
| 4 | `src/journal/journal.cpp` | 创建目录、检查文件配对、锁定写入、流式验链、刷盘、解锁及按需读取 |
| 5 | `src/gui/`、`resources/`、`src/main.cpp` | 原生菜单、密码对话框、草稿、归档分页和锁定生命周期 |
| 6 | `tests/`、`build.ps1` | 加密错误、损坏、互斥、改密失败、跨架构文件交换和可重建的构建入口 |

### 创建和写入

创建时用 libsodium 生成 X25519 密钥对和随机 256 位主密钥。Argon2id 1.3 以随机盐产生 256 位 KEK，KEK 用 XChaCha20-Poly1305-IETF 包装主密钥，主密钥再以独立 nonce 包装私钥。创建完成后释放这些秘密。写入服务只持有目录和打开的文件句柄，每次追加检查公钥是否匹配。锁定写入过程中应用会短暂持有**当前草稿和该条 DEK**。磁盘里的历史私钥封装始终保持加密。

每条记录通过 `randombytes_buf` 生成独立的 32 字节 DEK 和 24 字节 payload nonce。完整 payload 被 AEAD 加密，DEK 由 `crypto_box_seal` 封装给存档公钥。sealed box 使用 libsodium 自带的 X25519 / XSalsa20-Poly1305 构造。正文和长期密钥的包裹使用 XChaCha20-Poly1305-IETF。[Sealed boxes](https://doc.libsodium.org/public-key_cryptography/sealed_boxes) · [XChaCha20-Poly1305](https://doc.libsodium.org/secret-key_cryptography/aead/chacha20-poly1305/xchacha20-poly1305_construction)

### 解锁和改密

解锁从已保存的算法、版本、盐和成本重新派生 KEK，解开主密钥和私钥，并从私钥导出公钥核对。阅读会话只长期保留私钥，按需解开单条 DEK。应用不缓存整本明文。密码错误提示 `Unable to unlock journal.`。

改密时重新认证当前密码，核对原有密钥对，生成新盐、KEK 和 nonce。只改写主密钥封装及相应的公开字段和校验和，原私钥封装的每个字节均保留。改密路径只读写密钥文件，完全不写入 `journal.dat`。

新文件默认使用 3 次操作与 64 MiB 内存。读取器先限制范围，再调用 Argon2id，允许的成本为 3–6 次、64–256 MiB，内存字节数须是 1024 的整数倍。密码使用 UTF-8 原始字节，大小写和 Unicode 规范化形式均有区别。界面单个密码最多 1024 个 UTF-16 代码单元，派生接口最多接受 4096 个 UTF-8 字节。选择长且唯一的密码；持有密钥文件的人可以离线试猜。[Argon2id 接口与参数](https://doc.libsodium.org/password_hashing/default_phf)

## 5. v1 磁盘格式

目录仅需 `keys.dat`、`journal.dat`。所有整数使用固定宽度、小端编码，所有长度单位为字节。magic 是四个 ASCII 字节，没有 NUL；所有保留值和 ID 均严格检查。下表按实际写入顺序排列。整数缩写 `u32/u64/i32` 指无符号 32/64 位和有符号补码 32 位。固定字段没有隐含的长度、填充或结构体对齐。

算法 ID 在各自类别内独立编号。v1 的 KDF、AEAD、hash、wrap 的 ID 均为 1，分别为 Argon2id、XChaCha20-Poly1305-IETF、BLAKE2b-256 和 libsodium sealed box。Argon2 算法版本另存为 `0x13`。哈希通过 `crypto_generichash`、空 key 和 32 字节输出计算。SHA-256 只用于测试时独立比对文件。

| 对象 | 按顺序排列的字段 |
|---|---|
| `keys.dat`，264 字节 | `EJK1`，格式版本 u32=1，KDF ID u32，KDF 算法版本 u32，AEAD ID u32，wrap ID u32，公钥[32]，操作次数 u64，内存字节数 u64，盐[16]，主密钥 nonce[24]，主密钥密文含 tag[48]，私钥 nonce[24]，私钥密文含 tag[48]，前 232 字节的 BLAKE2b-256[32] |
| `journal.dat` 文件头，52 字节 | `EJD1`，格式版本 u32=1，AEAD ID u32，hash ID u32，wrap ID u32，公钥[32] |
| 块前缀，156 字节 | `EJB1`，版本 u32=1，整块长度 u32，前块哈希[32]，sealed DEK 长度 u32=80，sealed DEK[80]，nonce[24]，密文长度 u32 |
| 块剩余部分 | 密文[密文长度]，含末尾 16 字节 tag；块哈希[32] |
| 解密后的 payload | 版本 u32=1，UTC FILETIME u64（自 1601-01-01 起的 100 ns 数），写入时 UTC 偏移分钟 i32（向东为正），UTF-8 正文长度 u32，正文字节，预留扩展长度 u32=0 |

正文禁止内嵌 NUL。时区以实际分钟偏移保存，可还原写入时的当地钟面时间。v1 没有单独存储时区名称、标题或标签。每块的**总长度**含全部前缀、密文和末尾哈希，合法范围为 **229 至 1,048,804 字节**。记录无 padding。解析先读 12 字节固定帧头，验证长度上界并与文件剩余字节比较，随后才分配单块缓冲。

**认证输入也属于协议。**

| 用途 | 精确输入 |
|---|---|
| 主密钥的 AEAD 关联数据 | `keys.dat` 起始的 88 字节，即从 magic 至盐末尾 |
| 私钥的 AEAD 关联数据 | ASCII `EJPK`，u32=1（格式），u32=1（AEAD），u32=1（wrap），公钥[32] |
| payload 的 AEAD 关联数据 | 52 字节 `journal.dat` 文件头拼接本块完整的 156 字节前缀 |
| 块哈希 | 本块从 magic 到密文末尾的所有规范字节，排除末尾 32 字节哈希 |
| Genesis | 第一条记录的前块哈希为 32 个零字节；空存档只有文件头 |

`keys.dat` 末尾校验和用于发现意外损坏。它可公开重算。公钥双写用于识别误配的两份文件。把文件头和块前缀纳入 AEAD 后，将原有密文移到不同前序位置即使通过公开验链，也会在读取该条时认证失败。错误版本或未知算法由读取器拒绝。

## 6. 写入失败、备份与恢复

- **创建**在目标的同级随机暂存目录生成两个文件，各自刷盘并回读，验证密钥可以解锁后才将目录改名。已存在的目标目录不会被合并或覆盖。进程被中断可能留下 `.journal-new-*`。
- **追加**持有 `journal.dat` 的读写句柄，分享模式只允许其他兼容的只读句柄。其他程序实例不能同时以写入方式打开该文件。每次追加均扫描整链，并在内存中完成加密、序列化和哈希，最后执行写入及 `FlushFileBuffers`。发现残块时拒绝追加。
- **提交结果不确定**时，草稿保留，当前句柄禁止再次提交。通过菜单或拖放重新选择同一目录，程序会保留草稿，在持有排他写句柄时重新验链并尝试刷盘。先解锁检查最后一条，再决定是否重试，因为刷盘报告失败时记录也可能已完整写入。
- **改密**先以 `CREATE_NEW` 写入同目录、随机名称的 `keys.pending-*`，刷盘，回读并用新密码解包，核对主密钥和完整序列化字节，最后调用一次 `ReplaceFileW`。替换失败会保留已验证的候选文件供人工恢复。断电可能在回读之前发生，因此不能凭文件名认定候选文件完整。正常改密成功后无需旧包装备份。文件系统、存储驱动和设备对掉电的持久性有影响。[ReplaceFileW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-replacefilew) · [FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-winapi-flushfilebuffers)
- **备份**从文件菜单手动创建，只复制经公开链验证、来自同一时点的加密文件对。程序在相同父目录暂存并刷盘，再发布一个新文件夹。备份不包含草稿或本地检查点。可在独立副本上运行验证并解锁，抽读首尾记录。旧备份仍可能用旧密码解锁同一密钥对下的记录。即使原文件丢失，只要副本完整且记得密码即可读取。若所有可用的密钥文件或密码永久丢失，程序没有绕过加密的恢复方式。
- **改密中断**时先关闭程序并复制整个目录，包括所有暂存文件。只在恢复副本中，先试原 `keys.dat` 与原/新密码；必要时将一份候选文件复制为该副本的 `keys.dat`，试对应密码并读取已有记录。不要覆盖原件。旧备份和候选文件也都是敏感密钥材料。
- **截断或坏块**会报告有效前缀及首个错误位置。程序保留原文件，并拒绝向损坏的链追加。保留原件并优先从已验证的完整备份恢复。

## 7. 威胁模型与使用边界

现有 BLAKE2b 链验证公开结构和链接，AEAD 在解锁阅读时认证实际读取的密文。应用另用当前 Windows 用户的 DPAPI 保护本地历史检查点，帮助发现存档目录内的完整尾块删除、旧备份回滚、历史分支或原路径上的公钥替换。发生不匹配时，写入和改密暂停，可解锁检查。只有经过显式确认才能重建信任基准。

本地检查点提供纵深防御。了解检查点协议、权限边界及敏感内存清理路径，请见 [SECURITY.md](SECURITY.md)。

## 8. 验收

自动化套件使用合成存档。测试矩阵、Windows GUI 人工验收步骤和本次交付的实测范围见 [TESTING.md](TESTING.md)。排查问题时使用合成数据，无需提供真实密码、私钥或日记正文。
