# Sealed Journal · 封存日记

[简体中文](README.md) · English

Sealed Journal is an offline diary for Windows 11. Start writing whenever you have something to record, seal the entry, and use your reading password when you want to revisit it. It suits quick daily notes as well as a routine that gives writing and reflection their own time.

## Features

- Create, write, seal, and read offline. Choose where your journal folder lives.
- Draft while locked. Reading past entries requires your reading password.
- V2 archives support Open Sealing and Authenticated Sealing and encrypt each entry's title, body, and original timestamp.
- Verify the record chain and applicable writing signatures. A trusted local checkpoint also helps detect rollback or replacement of known history.
- Make encrypted backups, read and write v1 archives, or migrate from v1 to v2. Switch between English and Simplified Chinese under **Settings → Language**.

## Download and run

On Windows 11, find your system type under **Settings → System → About**, then choose the corresponding v2.0.0 package from [GitHub Releases](https://github.com/huzhonghe2011/sealed-journal/releases).

| Windows 11 system type | Download |
| --- | --- |
| x64 (Intel or AMD) | `Journal-v2.0.0-windows-x64.zip` |
| ARM64 (Windows on Arm) | `Journal-v2.0.0-windows-arm64.zip` |

Extract the whole ZIP and run `Journal.exe`. To verify your download, run `Get-FileHash -Algorithm SHA256 -LiteralPath .\Journal-v2.0.0-windows-x64.zip` in PowerShell from the download folder and compare it with the ZIP's entry in `SHA256SUMS.txt` on the release page. For ARM64, substitute the ARM64 filename.

## Quick start

1. Choose **File → New journal**, specify a new folder, and set and confirm a reading password. Choose Open Sealing, or choose Authenticated Sealing and set a separate writing password. New journals use the v2 archive format.
2. Write the body while locked and add a title if you like. Click **Seal entry** or press **Ctrl+S**. Authenticated Sealing prompts for the writing password. Cancelling or entering the wrong password keeps your draft. Seal any entry you want to keep before exiting.
3. Choose **Journal → Open archive** and enter your reading password. The left pane shows titles, timestamps, and applicable verification status. The right pane shows the text. Drag the divider or focus it with **Tab** and use the left and right arrow keys.
4. Choose **Journal → Lock reading** (**Ctrl+L**), or press **Ctrl+N** to lock reading and return to writing. To reopen a journal, use **File → Open journal** (**Ctrl+O**) or drop the whole journal folder into the window.

## Sealing modes and passwords

| Mode | What it takes to seal |
| --- | --- |
| Open Sealing (default) | Seal directly. Anyone who can write to the archive can also append entries. |
| Authenticated Sealing (v2) | Enter the independent writing password for each seal. The app signs the entry with the corresponding writing key. |

The **reading password** unlocks history and authorizes password and sealing policy management. The **writing password** authorizes sealing only and cannot unlock history. Use different passwords for these roles. See **Security → Archive security** for the current mode and use the **Security** menu to enable, disable, change, or reset the writing password. A regular change also asks for the existing writing password. Changes apply to future entries. Earlier entries keep their original verification rules.

## Backup, restore, and move to a new device

1. Choose **File → Encrypted backup** and choose a new folder name that does not begin with `.journal-stage-`. The backup includes `keys.dat` and `journal.dat`. Unsealed drafts and local checkpoints stay out of the backup.
2. Open the backup with **File → Open journal**. Unlock it with the reading password that corresponds to the backup and check a few entries. Keep the complete copy in a separate, protected location and store the password safely. Older copies may still take an older password.
3. To restore or change devices, copy the entire backup to a separate folder and open it. Check its contents and integrity before resuming writing. Restoring only one file can break the pair. Older copies of a known archive can trigger a rollback warning in the original Windows user environment. If that happens, keep both folders and compare them with a trusted backup.

## Migrate an older archive

Valid v1 journals remain readable and writable in their original format using Open Sealing. Existing v1 and v2 archives can stay in use after updating the app.

To use v2 titles or Authenticated Sealing, first verify a backup of the source journal. Choose **Tools → Journal migration** and use the current v1 journal or select another v1 source folder. Select the v2 destination protocol and a new folder. Choose the destination sealing mode, set the destination reading password and any writing password it needs, then enter the source reading password. The app re-encrypts and verifies the copy and leaves the source files in place. Check the new archive before switching to it. Imported v1 entries appear as Untitled and are marked as migrated history. Migration is available from v1 to v2 only. Older app versions may be unable to open v2.

## Security and privacy

- **Journal → Verify integrity** checks the public record chain, applicable signatures, and local history status. Unlocking and browsing also authenticates the encrypted entries actually read.
- DPAPI checkpoints rely on the current Windows user's local trust history. On first use, on a new device, or after losing the local baseline, the archive alone cannot identify a complete older copy or wholesale replacement.
- Losing the reading password and any usable older copy and its password can make the journal permanently unreadable. Changing the reading password rewraps the keys. An older wrapper and its password may still unlock the same keys.
- Encryption cannot prevent deletion or protect a compromised system. Metadata such as file size, entry count, and file timestamps can remain visible. Keep and check encrypted backups regularly. [Security and recovery](SECURITY.md#english-security-summary)

## Documentation

- [Build guide](docs/BUILD.en.md) · [中文构建指南](docs/BUILD.md)
- [Security](SECURITY.md#english-security-summary) · [Testing and acceptance](TESTING.md) · [Changelog](CHANGES.md)
- [v1 archive specification](docs/protocol-v1.md) · [v2 archive specification](docs/protocol-v2.md) · [License](LICENSE)
