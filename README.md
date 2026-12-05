# Encrypted Hash-Chained Journal

Windows 11 原生日记。打开存档后即可写作，按 **Seal entry** 才提交。读取历史时输入密码。每条记录都有独立随机数据密钥，正文、写入时间和当时的 UTC 偏移一起加密。

这是 v1 源码交付。支持目标为 Windows 11 x64 和 ARM64，使用 C++20、Win32、llvm-mingw、LLD 和 libsodium。两个目标的实际编译、链接、GUI 验收和测试均待在 Windows 上执行。包内没有预编译程序。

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

双向互读需要宿主可以执行两种架构的程序。Windows 11 ARM 上需可用的 x64 仿真环境。仅构建时不会运行目标 EXE。

默认工具名为 `aarch64-w64-mingw32-clang++`、`x86_64-w64-mingw32-clang++` 和对应前缀的 `windres`。脚本会检查目标 triple，并在任一工具失败时中止。它先编译 Win32 资源，再逐单元编译 C++、用 LLD 静态链接并复制结果。产物分别是 `dist/arm64/Journal.exe` 和 `dist/x64/Journal.exe`。

可用 `-Toolchain` 覆盖工具链根目录，或省略该参数及环境变量，让脚本从 PATH 发现目标 wrapper。`-SodiumRoot` 或 `JOURNAL_SODIUM_ROOT` 指向含 `arm64/` 和 `x64/` 的依赖父目录。自定义 wrapper 可通过 `-Compiler`、`-Windres` 指定，名字里允许 `{triple}` 占位符。资源工具须支持 GNU windres 风格参数。

```powershell
.\build.ps1 all -Test -Toolchain 'C:\tools\llvm-mingw' -SodiumRoot 'D:\deps\sodium'
```

## 3. 第一次使用

1. 在 **File → New journal** 中选择父目录并输入一个**尚不存在的目录名**。设置和确认密码。创建后即处于锁定写入界面。以后通过 **File → Open journal** 选择包含数据文件的目录即可。
2. 输入正文后点 **Seal entry**。只有在完整块追加并刷盘成功后，程序才清空草稿。每条正文可含 1 到 1,048,576 个 UTF-8 字节，支持中文、换行和 emoji。界面提示文本使用英文。
3. **Journal → Verify integrity** 无需密码。验证会返回有效块数。遇到损坏时停在第一个错误，显示类型和字节偏移，避免对无法可靠解析的后续内容给出统计。
4. **Journal → Open archive** 提示输入密码。列表按追加顺序显示，每页 32 条，显示写入地当时的本地时间和 UTC 偏移。点击条目读取正文。程序在打开时检查整条公开链，翻页时认证该页各条密文，切换选择时单独解密所选记录。
5. **Journal → Lock** 释放私钥、清除历史正文并销毁历史列表和阅读控件。进入 **New entry** 也会关闭阅读会话。先前未提交的当前草稿可以在阅读后继续编辑。切换到其他存档或退出时，有草稿会提示确认。
6. 解锁后使用 **Security → Change password**，输入当前密码、新密码及确认值。成功后自动锁定。选择不同的新密码后，旧密码对于当前的 `keys.dat` 随即失效。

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
- **提交结果不确定**时，草稿保留，当前句柄禁止再次提交。在 **File → Open journal** 重新选择同一目录，可保留草稿。先验链并打开历史检查最后一条，再决定是否重试，因为刷盘报告失败时记录也可能已完整写入。
- **改密**先以 `CREATE_NEW` 写入同目录、随机名称的 `keys.pending-*`，刷盘，回读并用新密码解包，核对主密钥和完整序列化字节，最后调用一次 `ReplaceFileW`。替换失败会保留已验证的候选文件供人工恢复。断电可能在回读之前发生，因此不能凭文件名认定候选文件完整。正常改密成功后无需旧包装备份。文件系统、存储驱动和设备对掉电的持久性有影响。[ReplaceFileW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-replacefilew) · [FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-winapi-flushfilebuffers)
- **备份**时关闭此存档，复制整个目录，使两个文件来自同一时点。在独立副本上运行 Verify 并解锁，抽读首尾记录。即使原文件丢失，只要副本完整且记得密码即可读取。若所有可用的密钥文件或密码永久丢失，程序没有绕过加密的恢复方式。
- **改密中断**时先关闭程序并复制整个目录，包括所有暂存文件。只在恢复副本中，先试原 `keys.dat` 与原/新密码；必要时将一份候选文件复制为该副本的 `keys.dat`，试对应密码并读取已有记录。不要覆盖原件。旧备份和候选文件也都是敏感密钥材料。
- **截断或坏块**会报告有效前缀及首个错误位置。v1 不自动丢弃尾部，也不向损坏的链追加。保留原件并优先从已验证的完整备份恢复。

## 7. 威胁模型与使用边界

| 情况 | v1 能提供的结果 |
|---|---|
| 数据文件或完整备份被复制 | 读取历史需要对应私钥；窃取了密钥文件的人仍可对密码进行离线猜测。Argon2id 增加每次猜测的成本 |
| 局部改动、断写、错误重排 | 无密码验链检查格式、长度、前链哈希和块哈希。解锁读取另外检查 sealed DEK、AEAD 和 payload |
| 删除完整尾块，或用旧版本覆盖整个目录 | 剩余链可以完全有效。发现这种情况需要独立可信存储上的块数、链头或其他证据。代码中 `Report::prefix` 提供完整有效前缀的计数、偏移和链头，v1 不发布外部检查点 |
| 持有全部文件并重建公开链 | 块哈希可公开重算。验证通过只说明当前文件内部一致，不能证明历史未被整体替换 |
| 其他人持有公钥 | 可以创建新的合法密文。写入者身份没有签名认证。若两份文件被整体替换，公钥对照也无法证明存档来源 |
| 攻击者留有旧版 `keys.dat` 且知道旧密码 | 旧包装仍可取得同一主密钥和私钥，进而读取同一密钥对下的历史和未来记录。需要隔离未来记录时创建全新存档 |
| 观察文件、备份或磁盘 | 可见记录数量、追加顺序、长度、公钥以及文件系统级修改时间。连续观察目录可以推断写作时段。条目自身的时间和 UTC 偏移位于密文内 |
| 系统已被控制，或阅读会话正在解锁 | 管理员、内核恶意软件、键盘记录、屏幕截取、进程或物理内存读取都超出保护范围 |

应用不会主动把草稿、密码、DEK、解密日记或时间写入日志、临时文件或自动恢复文件。长时秘密和文本转换缓冲使用不可复制的 `Secret` 和 libsodium 的受保护分配，释放时擦除。锁定时清空历史控件及撤销缓冲。Windows、输入法、页文件、崩溃转储、剪贴板历史及其他应用可能持有程序无法擦除的副本。将明文复制到剪贴板后，其他应用可能读取它。[libsodium 安全内存](https://doc.libsodium.org/memory_management)

v1 面向可写的本地 Windows 目录，建议在本地 NTFS 上完成验收。界面使用同步 I/O；全链扫描随存档增长而变慢，大存档翻开或验证时窗口可能暂时无响应。v1 不包含网络服务、云同步、账号、写入者签名、自动备份、搜索索引、富文本、附件或自动更新。

## 8. 验收

自动化测试只创建合成数据，使用专用随机测试目录。常规测试在构建目录运行并清理夹具；崩溃后可能留下合成测试文件。

| 测试入口 | 覆盖内容 |
|---|---|
| `crypto_tests.cpp` | 往返、错密码、错密钥、错收件人、篡改密文、nonce、关联数据、sealed DEK 和私钥封装，改变前序后重算公开哈希 |
| `serialization_tests.cpp` | 小端黄金字节、独立 BLAKE2b 块向量、格式及算法 ID、长度边界、整数溢出、截断、超大 KDF 成本、UTF 转换 |
| `journal_tests.cpp` | 空链和多块链、删除中间块、乱序、修改前链哈希或密文、尾部截断、完整尾部删除的可接受边界、第二写入者被拒绝、错配密钥文件 |
| 改密回归 | A → B 后旧密码失败、新密码可解全部旧条目，私钥封装不变，`journal.dat` 逐字节相等且 SHA-256 相同；模拟替换共享冲突，检查旧文件和新候选均可用 |
| `all -Test` | ARM64 写、x64 读，x64 写、ARM64 读，校验 Unicode 正文、时间和 UTC 偏移 |

Windows 人工验收时可建立一个测试存档，写下两条带换行和 emoji 的记录。退出再打开，确认启动后可不输密码继续写，错误密码不能查看历史，正确密码可分页浏览，Lock 后阅读控件消失。把密码从 A 改为 B，并在改密前后各执行一次下列命令，比较同一路径的结果。

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath 'D:\MyJournal\journal.dat'
```

真实编译或运行出现问题时，保留目标架构、工具链和 libsodium 版本、完整构建命令及第一条编译/链接错误。请使用合成存档复现；排查无需提供真实密码、私钥或日记内容。
