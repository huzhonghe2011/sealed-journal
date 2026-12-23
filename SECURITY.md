# 威胁模型与内存清理 · Security model

## 2.1.0 本机记录与只读边界

- 在 %LOCALAPPDATA%\SealedJournal\checkpoints 下，每份 .location 文件按规范路径摘要命名。当前 Windows 用户的 DPAPI 保护完整路径、协议、存档身份和一次打开的随机标识。旧 .identity 仍只存路径摘要和身份。发现身份冲突时不以新日记覆盖旧关联。目录名和文件名不得含需要对本机用户保密的信息。手动复制路径会写入系统剪贴板。
- 忘记位置或回收成功后，只清除对应的正式路径绑定和位置记录。此路径原有的替换告警随之消失。同一身份的历史检查点仍可检测从其他位置打开的旧副本。未完成的发布预留不会被清除。仅在确认原目录仍空缺、记录代次及绑定匹配时重试回收后的清理。若原位置已重新使用，不要手动删除本机文件来消除提示。
- 扫描只检查现有文件及身份，不解密条目、不续办中断操作。备份检查单独以只读方式打开副本，比较源身份和已备份的记录边界，使用备份阅读密码解密抽看的范围。两条路径都不建立或推进本机历史。正常打开可能推进历史并完成先前已授权的设置变更。无旧记录时新建的比对起点不能证明副本最新。
- 标题与日期组合筛选只在解锁的阅读会话中逐条读取。应用不将检索条件、匹配信息或解密标题日期写入索引、配置或日志。锁定时销毁控件、清掉查询和结果，操作系统的剪贴板、输入法、分页与转储仍有下述边界。
- 回收只面向支持回收的本机固定磁盘，使用 Windows Shell 的回收操作。确认码只用于防误触。目录内其他文件也会移动。外部进程可在最后一次复核和 Shell 操作之间更改路径，请勿同时操作测试目录。回收不是安全擦除，回收站也可能被清空。

## v2 凭据与可信历史

| 凭据 | 用途 |
| --- | --- |
| 阅读密码 | 解包 X25519 私钥与独立的 Ed25519 所有者种子。读取历史，或在短时管理操作中签署策略。 |
| 写入密码 | 解包当前时代的独立 Ed25519 写入种子。授权一次封存。每次重新验证，无签名密钥缓存。 |
| 公开密钥 | X25519 公钥允许加密新条目。所有者和各时代写入公钥用于公开验证相应签名。 |

自由封存是默认策略。当前模式由所有者签名的起始记录和按顺序验证的策略变更决定。授权期的条目使用当期写入签名。普通条目、迁移条目和管理记录的类型参与签名与认证，连同存档身份、条目位置、时代、前块哈希、封装 DEK、nonce 与密文。切换模式不会改变历史条目的验证含义。协议、域隔离和参数详见 [v2 规范](docs/protocol-v2.md)。

- 阅读密码与写入密码使用独立随机盐、用途隔离的 KDF 与 AEAD 包装。初始设置和策略更新拒绝复用当前阅读密码。阅读改密也检查与活跃写入密码的冲突。不要在多个存档或多个历史时期重复使用口令。
- 修改或重置写入密码都会生成新的签名密钥。正常改密额外验证旧写入密码。所有者可以启用、关闭和重置写入保护，但无法从阅读凭据恢复原写入种子。前任签名密钥泄露后，应轮换密钥。如果对手持有历史私钥、又能回滚到没有相应检查点的较旧状态，那个时代仍有被伪造的风险。
- 阅读改密重新包装原有 X25519 私钥和所有者种子。持有旧包装及其密码，或已取得这两份秘密的人，仍可解密同一密钥下的条目或以所有者身份签署。发生此类泄露时，使用新密钥独立建档保护未来条目，并保留经核验的原档作历史参考。阅读改密本身没有撤销泄露的密钥。
- v2 继续使用当前 Windows 用户的 DPAPI，并同时锚定协议、存档身份、帧边界、链头、策略时代和写入公钥。已知存档的旧副本会在相同 DPAPI 存储中触发回滚、分支或路径身份告警。v2 存档及其已知路径无法通过应用内的 v1 重建操作降级。打开原始 v1 文件会明确显示其旧协议与自由封存模式。
- 对策略变更先刷盘保存签名候选、再锚定预期新边界，最后写入主链。只有候选、已存在的尾部字节和 DPAPI 锚点完全一致时，才能补齐变更。候选缺失、存储受损或不一致时阻止写入。普通封存已刷盘而更新检查点失败时，界面会告知已经封存。再次打开时会验证锚点与延伸链。
- 迁移要求源结构、完整链和所有密文通过核验，并检查本地锚点状态。源没有既有锚点时，界面会单独提示。v1 没有作者签名，迁移的所有者签名只见证导入，不能追溯证明旧条目的作者。来源指纹、计数、链头和帧长度属于公开元数据，原时间、标题和正文保持加密。

### 边界与恢复

本机第一次打开、换机或本地锚点丢失后，无法仅靠存档确认整个已知历史。在缺少可信外部证据的另一台设备上，一个一致的旧副本或用新密钥生成的整个替代存档可能通过内部校验。DPAPI 也无法抵御控制 Windows 用户、管理员或操作系统的对手。恶意软件可观察输入、截取进程内存或重建本地信任。加密和签名无法阻止文件被删除或因设备故障丢失。加密的标题、正文和时间不阻止从文件大小、文件日期、记录数、顺序、可见封存模式和迁移来源推断活动。

存储可靠性取决于文件系统、驱动与设备兑现刷盘和改名承诺。断电或强制终止可能留下加密暂存文件、候选密钥或未完全写入的尾块。保留原目录、可用的本地锚点和候选文件，优先从完整可信的副本恢复。参见[备份、恢复与换机](README.md#备份恢复与换机)。旧版程序不能解释 v2 的签名与策略。

新建或迁移在目录改名前保存目标游标和 DPAPI 路径预留，在改名成功后提交正式路径绑定。如果中断时目标仍空缺，可以重试同名目录。若目标已生成，重新打开并通过历史核验可以完成仍待提交的绑定。路径预留也会拒绝不同身份，正式绑定和游标会继续保护已知历史。确认源或目标存档安全，并确认没有进程在使用后，可清理由失败操作遗留的加密 `.journal-stage-*` 目录。已知路径保留正式绑定时，使用新的文件夹名或恢复同一可信档案。v1.2.0 遗留的路径绑定使用正式记录格式，程序会继续按正式绑定处理。

如果封存结果不确定，保留草稿，重新打开并读取最后一条后再决定是否重试。策略变更中断时保留 `policy.pending`、加密数据和本地检查点。阅读改密失败时保存 `keys.dat` 和所有 `keys.pending-*`，在副本上核验及恢复。

### v2 敏感内存

沿用下文 v1 安全分配、锁页、访问保护和清理机制。v2 明文标题、正文、时间、凭据和密钥使用 `Secret` 或带擦除守卫的短时栈值。阅读会话只留下所需的 X25519 私钥。所有者种子、写入种子、Ed25519 展开私钥和 KDF 中间值按操作解除并擦除，所有者种子不进入常驻阅读会话。迁移一次解密一条源记录，验证时同时持有相对应的目标条目，暂存目录中只有加密存档。分页和锁定会清除标题索引，布局配置只保存非敏感偏好。操作系统管理的控件、页文件和转储仍有下文所述边界。

## English security summary

- Per-user DPAPI protects complete paths in separate .location records. Legacy .identity files still contain path digests. Forgetting or confirmed recycling removes that folder association and its location record, ending replacement warnings based on the old path. Identity-based checkpoints remain. Cleanup retries require a vacant path and matching record generation and binding. A copied path can remain in clipboard history. Other processes may change a path between the last check and the Shell operation. Recycling moves the entire folder and does not securely erase it.
- Location scans and read-only backup checks do not resume policy changes or update local trust. The backup check compares the saved identity and record boundary and verifies entries through the selected number. Search terms and decrypted metadata are session-only. Locking clears them. Native controls, paging, dumps and input methods remain outside complete application control.

- The reading password unwraps the X25519 reader and a separate Ed25519 owner key. The writing password unwraps only the active writing key and is verified for every authenticated seal. The owner signs policy changes and imports. Authenticated entries keep the writer and epoch they originally used. Imported entries attest to a verified migration, with no claim about the original author.
- Changing or resetting the writing password rotates its key. The regular change also requires the old writing password. Reading-password changes rewrap the same keys. An attacker holding the old reading wrapper and its password, or the underlying secrets, can still read or exercise owner authority. Use a separately keyed archive for future entries after a reader/owner key compromise.
- A Windows user-scope DPAPI checkpoint binds the archive identity, policy and known history. The archive alone cannot prove completeness on first use or when its external anchor is unavailable. Same-user malware, administrators and OS compromise can bypass local protections. Deletion and storage failure can destroy data. Public metadata includes lengths, order, policy, migration provenance and filesystem times.
- Creation and migration reserve the identity in DPAPI before renaming the staged directory. A vacant target allows an unfinished attempt to be retried. Reopening the same archive and verifying its history can finalize an interrupted publication at an occupied target. Different identities and attempts to replace a committed binding are rejected. Bindings left by v1.2.0 use the committed format and are still treated as committed. Remove abandoned encrypted staging folders only after confirming that the archive is safe and the folders are no longer in use.
- Keep verified encrypted backups and the reading password. Preserve the original files and local checkpoint after a failure. After an uncertain seal, reopen and check the last entry before retrying. Retain `policy.pending` for an interrupted policy update, which can resume only from the exact signed, checkpointed candidate. If changing the reading password failed, preserve `keys.dat` and any `keys.pending-*` and verify recovery on a copy. See the [user guide](README.en.md#backup-restore-and-move-to-a-new-device) and [v2 wire specification](docs/protocol-v2.md).

## v1 兼容性与原有敏感内存机制

### v1 本地可信历史

应用保持 v1 的公开 BLAKE2b-256 哈希链和每条记录的 AEAD 认证。公开链用于验证当前文件的结构、记录边界和哈希链接。读取时另外认证 sealed DEK、正文密文和关联数据。状态栏中的密文认证只涵盖实际读取的记录，公开链和本地历史分别显示。

- 本地检查点位于 **%LOCALAPPDATA%\SealedJournal\checkpoints**。索引为存档公钥的 BLAKE2b-256 指纹。DPAPI 保护的记录包含格式版本、公钥、有效块数、末尾字节偏移和链头。同一存档移动后仍可匹配原检查点。
- 应用还维护规范化路径与公钥的关联。路径索引用路径摘要命名，DPAPI 内记录该摘要和公钥，不保存明文目录路径。出现新公钥时保留旧公钥的可信检查点。
- 检查点读取和更新使用当前用户的 **CryptProtectData / CryptUnprotectData**，并设置 **CRYPTPROTECT_UI_FORBIDDEN**。独占打开 **history.lock** 串行化读取基准、扫描、提交和更新。争用或不可读取时明确显示不可用。在可写档案上，仅在对应数据刷盘后记录新基准。
- 启动验证无既有基准时会单独显示。相同基准正常通过。有合法扩展时，扫到的同一记录边界、偏移和链头都必须匹配。较短前缀、相同数量的不同历史、较长但既有边界不匹配的分支，以及原路径上的身份变化都阻止追加。DPAPI 或存储失败也会阻止追加。仍可验证结构或解锁检查完整的密文记录。
- 文件写入且 **FlushFileBuffers** 返回成功后，使用刷盘的同目录临时文件和 **MoveFileExW** 原子替换检查点。若日记已提交而检查点更新失败，草稿已经封存，下一次验证可根据旧锚点确认合法扩展。若日记写入或刷盘本身返回失败，应用保留草稿并禁止再次提交，直到重新打开并检查当前档案。
- **安全 → 重设 v1 本机比对记录** 会显示当前块数和检查点状态，并要求单独确认。确认后再次比较存档公钥、前缀和当时的历史状态，再更新信任记录。此操作会接受当前历史及其可能存在的缺失或变化。原 v1 数据文件不会被修复或截短。

### v1 对手与边界

| 情形 | 保护与限制 |
| --- | --- |
| 只有日记目录可被修改 | 能发现与已知基准冲突的完整尾块删除、误恢复旧备份、回滚和历史分支。原已知路径的公钥替换会单独告警。 |
| 首次打开、更换设备或本地历史全部遗失 | 缺少原可信基准。若路径记录仍在而其检查点缺失，显示本地历史不可用。 |
| 同一 Windows 用户、管理员或系统被控制 | 如果对手也能删除、替换、回滚或重新生成 DPAPI 记录，检查点可能被绕过。它依赖本地用户环境和文件系统。掉电持久性取决于文件系统、存储驱动和设备。 |
| 持有公钥的人 | 能创建新的合法加密记录。公开链、AEAD 和本地检查点都不提供写入者身份认证。 |
| 窃取密钥文件或备份 | 对手仍需解包长期密钥，可离线尝试密码。Argon2id 提高试猜成本。更换密码只改新包装，持有旧包装和旧密码的人仍可读取相同密钥对下的历史和后续记录。 |
| 文件和磁盘观察 | 文件可泄露公钥、条数、顺序、长度和文件系统级时间。条目正文、自带时间和 UTC 偏移保持加密。 |

### 通用敏感数据清理路径

| 数据 | 具体代码和清理路径 |
| --- | --- |
| 密码和文本转换 | **gui::read_control** 从 Win32 控件直接读取到 **Secret**，再由 **from_wide / to_wide** 转换。UTF-16 包含终止符的完整分配、UTF-8 字节和确认密码均由 **Secret::~Secret / clear** 调用 **sodium_free** 擦除。**password_proc / clear_passwords** 在提交、确认失败、Esc、手动关闭、系统锁定和销毁时清理编辑控件。密码错误及异常时，短时凭据仍由作用域清理。 |
| KEK、主密钥和 X25519 私钥 | **derive、wrap_master、unwrap_master、private_from_master、generate_keys、unlock_private、change_keys** 使用移动专属的 **Secret** 持有解包密钥。生成、解锁失败、改密读回失败和早退均释放作用域内分配。改密 API 清理旧会话私钥，界面同时清理阅读控件。 |
| 常驻阅读私钥 | **Archive::Archive** 显式检查 **sodium_mlock**。失败时界面提示。闲置期间由 **sodium_mprotect_noaccess** 保护。**PrivateRead** 在 **Archive::read** 解密时短暂设为只读，作用域销毁时恢复；恢复失败则释放该私钥并使读取失败。Windows 页面保护和锁页是两个独立条件。 |
| DEK 和正文 | **make_block / open_entry** 使用 **Secret** 承载条目 DEK 和明文 payload，使用后立即清理 DEK。解码失败或提前返回时由析构清理。**show_selected** 解密单条并清理 UTF-16 临时缓冲。 |
| 已读时间与元数据 | **display_stamp** 直接写入安全分配，使用 **WipeOnExit** 和 **sodium_memzero** 清理应用持有的时间栈缓冲。**Window::clear_page** 清理每行的安全缓冲。列表的自绘项目不存储另一份日期字符串。页码和公开游标在会话结束时重置。 |
| 阅读控件与草稿 | **erase_control** 通过 Win32 编辑 API 尽力覆盖当前文本、清空内容和撤销缓冲。**clear_reading** 先释放私钥，再清理、销毁阅读控件。它用于手动锁定、返回写作、改密、切换、关闭、退出、阅读失败和默认的系统锁定事件。**clear_draft** 用于确认丢弃或持久提交后；锁屏和休眠只清理阅读会话。 |

应用不会主动把密码、私钥、草稿、解密正文或已读时间写入配置、日志或临时文件。进程可控的缓冲使用安全擦除，Windows 原生编辑控件内部存储的清理属于尽力而为。应用无法保证擦除操作系统、输入法、剪贴板历史、页文件、崩溃或休眠转储、CPU 寄存器和其他进程中的副本。已经控制系统的对手可在密码输入或阅读时观察内容。

- [libsodium 安全内存说明](https://doc.libsodium.org/memory_management)
- [Windows DPAPI 保护范围](https://learn.microsoft.com/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata)
