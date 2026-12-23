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

On Windows 11, find your system type under **Settings → System → About**, then choose the corresponding v2.1.0 package from [GitHub Releases](https://github.com/huzhonghe2011/sealed-journal/releases).

| Windows 11 system type | Download |
| --- | --- |
| x64 (Intel or AMD) | `Journal-v2.1.0-windows-x64.zip` |
| ARM64 (Windows on Arm) | `Journal-v2.1.0-windows-arm64.zip` |

Extract the whole ZIP and run `Journal.exe`. To verify your download, run `Get-FileHash -Algorithm SHA256 -LiteralPath .\Journal-v2.1.0-windows-x64.zip` in PowerShell from the download folder and compare it with the ZIP's entry in `SHA256SUMS.txt` on the release page. For ARM64, substitute the ARM64 filename.

Before upgrading, seal any draft, make a backup and exit the old app. Extract the update to a new application folder and open your original journal folder. Version 2.1.0 reads and writes existing v1 and v2 journals without migration.

## Quick start

1. Choose **File → New journal**, specify a new folder, and set and confirm a reading password. Choose Open Sealing, or choose Authenticated Sealing and set a separate writing password. New journals use the v2 archive format.
2. Write the body while locked and add a title if you like. Click **Seal entry** or press **Ctrl+S**. Authenticated Sealing prompts for the writing password. Cancelling or entering the wrong password keeps your draft. Seal any entry you want to keep before exiting.
3. Choose **Journal → Unlock to read** and enter your reading password. The left pane shows titles, timestamps, and applicable verification status. The right pane shows the text. Drag the divider or focus it with **Tab** and use the left and right arrow keys.
4. Choose **Journal → Lock reading** (**Ctrl+L**), or press **Ctrl+N** to lock reading and return to writing. To reopen a journal, use **File → Open journal** (**Ctrl+O**) or drop the whole journal folder into the window.

## Check a save and find an entry

- The editor shows **Unsealed draft** even for a title alone. Add a body and press Ctrl+S. Once the entry is saved, the status changes to **Sealed**. A failure before writing leaves your draft intact. If the entry was sealed but the local history update failed, do not seal it again.
- If saving could not be confirmed, keep the window open. Press Ctrl+O, choose the same folder, unlock and check the last entry before trying again. Avoid submitting the retained draft twice. If the file ends unexpectedly, keep both files and check a trusted backup.
- After unlocking, enter part of a title, a starting date or an ending date and press Enter or choose **Filter**. Combine any of the fields. Dates use YYYY-MM-DD and include both ends of the range in the original date shown for each entry. Title matching ignores case and skips the body. Use dates for v1 and untitled entries. **Clear** restores the full list. Locking clears the filters and their results. No search index is saved.

## Journal locations and the Recycle Bin

Choose **Tools → Journal locations on this PC** to copy a full path or open its parent folder. Reopen older journals to fill in paths previously stored only as fingerprints. Select a location for a read-only check. A missing journal could have moved, been renamed or been deleted. If a check is unavailable, check the drive, network and permissions. Keep incomplete or unexpected files and compare them with a backup.

Windows protects the locations and comparison history separately under the current account using DPAPI. **Forget location** removes that folder association. A different journal at the same path will no longer trigger the old folder warning. The current journal closes if it is at that location. Files, other locations and history for the journal stay intact. Copying a path uses the system clipboard.

Open the intended journal. Choose **File → Move entire journal to Recycle Bin**, handle the draft and check the name and path. **Everything in the folder moves with it.** Enter the eight-digit code to prevent a mistake, then choose **Move to Recycle Bin**. Cancel is the default. Only supported local fixed drives are eligible. The app keeps local records if Windows cannot confirm recycling and never falls back to permanent deletion.

A confirmed move forgets only that location. If the journal reached the Recycle Bin but local cleanup failed, use **Retry local cleanup** now or later from the locations list. If Windows could not save the retry request, try again before exiting. Leave a reused path alone. Restore the entire folder from the Windows Recycle Bin, reopen it and check the entries. Keep separate backups.

## Sealing modes and passwords

| Mode | What it takes to seal |
| --- | --- |
| Open Sealing (default) | Seal directly. Anyone who can write to the archive can also append entries. |
| Authenticated Sealing (v2) | Enter the independent writing password for each seal. The app signs the entry with the corresponding writing key. |

The **reading password** unlocks history and authorizes password and sealing policy management. The **writing password** authorizes sealing only and cannot unlock history. Use different passwords for these roles. See **Security → Archive security** for the current mode and use the **Security** menu to enable, disable, change, or reset the writing password. A regular change also asks for the existing writing password. Changes apply to future entries. Earlier entries keep their original verification rules.

## Backup, restore, and move to a new device

1. Choose **File → Encrypted backup** and choose a new folder name that does not begin with `.journal-stage-`. The backup includes `keys.dat` and `journal.dat`. Unsealed drafts and local checkpoints stay out of the backup.
2. After the backup finishes, choose **Check copy read-only**. Use the reading password for that backup, check the displayed path and enter an entry number. The window shows the range decrypted and verified from the first entry through the selected one. Checking leaves the original, backup, current journal, draft, location list, folder association and comparison history unchanged. Keep the complete backup separately with access to its original password.
3. To restore or change devices, copy the entire backup to a separate folder and open it. Check its contents and integrity before resuming writing. Restoring only one file can break the pair. Older copies of a known archive can trigger a rollback warning in the original Windows user environment. If that happens, keep both folders and compare them with a trusted backup.

## Migrate an older archive

Valid v1 journals remain readable and writable in their original format using Open Sealing. Existing v1 and v2 archives can stay in use after updating the app.

To use v2 titles or Authenticated Sealing, first verify a backup of the source journal. Choose **Tools → Journal migration** and use the current v1 journal or select another v1 source folder. Select the v2 destination protocol and a new folder. Choose the destination sealing mode, set the destination reading password and any writing password it needs, then enter the source reading password. The app re-encrypts and verifies the copy and leaves the source files in place. Check the new archive before switching to it. Imported v1 entries appear as Untitled and are marked as migrated history. Migration is available from v1 to v2 only. Older app versions may be unable to open v2.

## Security and privacy

- **Journal → Verify integrity** reports file pairing, record order and applicable signatures, comparison with this PC’s earlier history, and the entries decrypted and verified during this check. Locked checks skip decryption. Verify again after unlocking to check all entries regardless of filters.
- DPAPI checkpoints rely on the current Windows user's local trust history. On first use, on a new device, or after losing the local baseline, the archive alone cannot identify a complete older copy or wholesale replacement.
- Losing the reading password and any usable older copy and its password can make the journal permanently unreadable. Changing the reading password rewraps the keys. An older wrapper and its password may still unlock the same keys.
- Encryption cannot prevent deletion or protect a compromised system. Metadata such as file size, entry count, and file timestamps can remain visible. Keep and check encrypted backups regularly. [Security and recovery](SECURITY.md#english-security-summary)

## Documentation

- [Build guide](docs/BUILD.en.md) · [中文构建指南](docs/BUILD.md)
- [Security](SECURITY.md#english-security-summary) · [Testing and acceptance](TESTING.md) · [Changelog](CHANGES.md)
- [v1 archive specification](docs/protocol-v1.md) · [v2 archive specification](docs/protocol-v2.md) · [License](LICENSE)
