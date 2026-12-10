# 封存日记用户指南 · Sealed Journal user guide

## 简体中文

1. 从 [GitHub Releases](https://github.com/huzhonghe2011/sealed-journal/releases) 选择与 Windows 11 匹配的 x64 或 ARM64 ZIP，解压后运行 `Journal.exe`。可用 `Get-FileHash -Algorithm SHA256 -LiteralPath .\Journal-windows-x64.zip` 比对发行页面的 `SHA256SUMS.txt`，ARM64 用户替换文件名。
2. 在 **文件 → 新建日记** 选择新文件夹。设置阅读密码，然后选择自由封存或授权封存。新的存档使用 v2。也可用 **Ctrl+O** 或拖放打开现有目录。原有的 v1 文件继续按 v1 工作。
3. 输入正文，可加标题。按 **Ctrl+S** 正式封存。授权模式每次要求独立写入密码。取消或认证失败会保留草稿。两种模式都可以直接撰写草稿。
4. 在 **日记 → 解锁阅读** 输入阅读密码。左栏显示标题、原始本地时间及必要的认证状态。用鼠标拖动分割线，或按 Tab 聚焦后用左右键调宽度。**Ctrl+L** 清除阅读会话，**Ctrl+N** 返回写作。有些系统事件和可配置空闲超时也会锁定阅读。
5. 在 **安全 → 存档安全设置** 查看当前协议及封存模式。在 **安全** 菜单启用、关闭、修改或重置写入密码。这些操作需要阅读密码，正常修改还需要原写入密码。修改和重置写入密码会轮换未来条目的签名密钥，历史条目保留原来的验证方式。阅读密码修改只更新当前密钥包装。
6. 通过 **日记 → 验证完整性** 检查公开结构、历史签名及本地信任状态。解锁并翻页时会另外验证正在读取的条目密文。没有既有检查点时，界面会明确提示。

### v1 → v2 迁移与恢复

1. 建议先在 **文件 → 加密备份** 创建一份一致的加密副本并验证可解锁。保存完整目录。同机旧副本可能触发回滚告警。查看备份时优先读取并比对，继续使用前确认其链头。
2. 在 **工具 → 日记迁移** 选择当前日记或另一个源目录。界面显示源协议和可用目标。当前只支持 v1 → v2。
3. 选择一个不存在的目标目录，设置目标阅读密码和可选的写入密码，再输入正确的源阅读密码。进度窗口显示核验、重加密、读取比较、提交各阶段，可在发布前取消。
4. 迁移逐条在内存中解密、加密和回读比较。标题（迁移 v1 时为空）、正文、顺序、原始 UTC 时间和偏移均核对。目标签名标明导入历史和来源。它们只能证明新存档中的导入结果经过迁移过程核对。发布前建立独立检查点并在同一卷改名。完成后可直接打开目标。源目录保持完整。
5. 如果迁移失败，保留源文件。失败不会把部分记录当作成功。一旦进程意外终止，可能留下 `.journal-stage-*` 加密目录，程序会拒绝打开它。确认源档安全后，可删除这次迁移留下且未发布的暂存目录。若原目标路径已被本地信任记录占用，选一个新文件夹名称。对于原档损坏，先保留整个目录，再从可信备份恢复。
6. 正式封存结果不确定时保留草稿，重新打开并检查最后条目再决定是否重试。策略变更中断时保留 `policy.pending`、加密数据和本地检查点。仅当候选记录与可信边界吻合时，程序才会补齐它。若缺少可信候选或完整备份，写入可能持续阻止。阅读改密失败时保留 `keys.dat` 和 `keys.pending-*`，只在副本上验证与恢复。
7. 加密备份不包含 DPAPI 检查点。旧密钥文件和备份可能仍可用旧密码解包。放在单独受保护的位置，并妥善保管阅读密码。阅读密码和可用包装全部丢失时，历史可能永久无法解密。旧版软件可能无法打开 v2。升级程序与迁移存档是两个独立操作。

## English

1. Download the native x64 or ARM64 ZIP for your Windows 11 device from [GitHub Releases](https://github.com/huzhonghe2011/sealed-journal/releases). Extract it and run `Journal.exe`. Check the appropriate ZIP against the release's `SHA256SUMS.txt` using PowerShell `Get-FileHash -Algorithm SHA256 -LiteralPath .\Journal-windows-x64.zip`.
2. Choose **File → New journal**, choose a new folder, set the reading password, and select Open Sealing or Authenticated Sealing. New journals use v2. Use **Ctrl+O** or drop a folder to open an existing journal. Existing v1 journals continue to use v1.
3. Write the body and an optional entry title. **Ctrl+S** seals the entry. Authenticated Sealing requests the independent writing password each time. A cancelled or failed prompt keeps the draft. You can draft immediately in either mode.
4. Choose **Journal → Open archive** and use the reading password. The left pane shows titles, original local times and applicable verification status. Drag the divider, or focus it with Tab and use the arrow keys. Use **Ctrl+L** to clear the reading session and **Ctrl+N** to return to writing. Configured idle and Windows events can also lock reading.
5. **Security → Archive security** shows the active version and mode. Enabling, disabling, changing or resetting the writing password requires the reading password. A regular writing-password change additionally verifies the current writing password. Changes and resets rotate the signing key for future records. A reading-password change only updates the current wrapped secrets.
6. Use **Journal → Verify integrity** to inspect public structure, historical signatures, and the local history status. Opening and browsing the archive also authenticates the encrypted entries you read. The app identifies first use without a prior local checkpoint.

### Migration and recovery

1. Use **File → Encrypted backup** to save the full encrypted archive before migration. Test that you can unlock the backup. A shorter copy may trigger a rollback warning on a device that already knows the archive.
2. Open **Tools → Journal migration**. Use the current journal or select another source folder. The dialog shows the source protocol and available destination. This release supports v1 → v2.
3. Choose a new destination and set its reading password and optional writing password. Enter the source reading password. The progress dialog shows verification, copying, comparison and publication. You can cancel before publication.
4. Migration reads one source entry at a time, re-encrypts it and verifies the new archive. It compares the contents and order, including original UTC time and offset. V1 entries get an empty title and a migrated-history status. The new archive has a separate identity and DPAPI checkpoint. You can open it directly after success.
5. Keep the source if anything fails. A stopped process can leave an encrypted `.journal-stage-*` folder. The app rejects it. Once you verify the source, you can remove the abandoned staging folder. Choose a fresh directory name if a previous checkpoint already binds the target path. For damaged source files, keep the folder and work from a verified backup.
6. After an uncertain seal, keep the draft, reopen and read the final entry before retrying. If policy update is interrupted, keep `policy.pending`, the encrypted files and the checkpoint. The app can complete an exact candidate authorized by the local checkpoint. With a missing candidate and no matching complete trusted copy, sealing may remain blocked. After an uncertain reading-password replacement, keep both `keys.dat` and any `keys.pending-*` and try recovery on a copy.
7. Backups contain the encrypted archive files. Keep them protected, since old wrappers may still accept old passwords. Loss of the reading password and usable wrapping credentials can permanently prevent decryption. Older application versions may be unable to open v2. Application updates and protocol migrations are separate operations.
