# Sealed Journal archive protocol v2

This document specifies suite 1 for the two-file archive directory. All integers are fixed width and unsigned little-endian unless written as `i32` (two's complement). Lengths count bytes. Fixed byte strings have no terminator or implicit padding. The application version is independent of the archive version. The historical [v1 specification](protocol-v1.md) remains valid.

## Dispatch and file header

Read exactly the first eight bytes. `SJAF` identifies the versioned family. The next `u32` selects the version. This implementation supports 2 and rejects all other values. The only legacy data/key candidates begin with `EJD1`/`EJK1` and have version 1. They must pass the existing v1 checks. There is no fallback from a failed v2 or unknown-version parser into v1. An archive is admitted only when both files pass their format checks and their versions and identities agree.

Both files start with the same 128-byte schema.

| Offset | Bytes | Field |
|---:|---:|---|
| 0 | 4 | ASCII `SJAF` |
| 4 | 4 | Protocol version = 2 |
| 8 | 4 | File kind, 1 for `journal.dat`, 2 for `keys.dat` |
| 12 | 4 | Header length = 128 |
| 16 | 4 | Cryptographic suite = 1 |
| 20 | 4 | Flags = 0 |
| 24 | 32 | Random, nonzero archive ID |
| 56 | 32 | Recipient X25519 public key |
| 88 | 32 | Owner Ed25519 public key |
| 120 | 8 | Reserved = 0 |

Suite 1 fixes all algorithms and roles. It uses libsodium X25519 sealed boxes (Curve25519/XSalsa20-Poly1305), XChaCha20-Poly1305-IETF, Argon2id 1.3, `crypto_kdf_derive_from_key` (BLAKE2b), pure Ed25519 detached signatures, and unkeyed BLAKE2b-256. The Windows host uses user-scope DPAPI for local anchors. Unknown suites or record types are rejected. Reserved values must equal zero. The initial policy is carried by a mandatory signed genesis frame instead of a mutable file-header flag.

Below, `H` is the canonical header with file kind 1. `AID` is BLAKE2b-256(`H`). Files compare the decoded archive ID and both public keys, plus the separately validated version, suite, and fields. Owner and writer keys must be valid prime-order Ed25519 points under libsodium validation. A writer key in an authenticated era must differ from the owner key.

## Password envelopes

Each envelope starts with Argon2id operations `u64`, memory in bytes `u64`, random salt[16], and nonce[24]. These precede the XChaCha20-Poly1305 ciphertext and 16-byte tag. A fresh salt and nonce are generated per envelope. Writers use 3 operations and 67,108,864 bytes. Readers accept 3–6 operations and 64–256 MiB, with memory a multiple of 1024 bytes. Passwords are supplied as 1–4096 UTF-8 bytes without normalization. The Win32 entry limit is 1024 UTF-16 code units.

Derive a 32-byte Argon2id output from the password and encoded parameters. Derive the 32-byte AEAD key from that output using libsodium `crypto_kdf_derive_from_key` with the exact eight-byte context `SJ2PWKEY` and subkey ID equal to the role. For the AEAD associated data, concatenate in order:

1. ASCII `SJ2/WRAP` and `H`.
2. Role `u32`, epoch `u64` and bound public key[32].
3. The encoded 32-byte operations, memory and salt fields.

| Role | Epoch | Bound key | Plaintext | Envelope size |
|---|---:|---|---|---:|
| 1, reading and administration | 0 | Owner | X25519 private key[32], independently generated Ed25519 owner seed[32] | 136 |
| 2, individual sealing | Active policy epoch | Writer | Independently generated Ed25519 writer seed[32] | 104 |

On unlock, recompute the public keys from all decoded secrets and compare with the bound keys. The reading envelope is the only payload of `keys.dat`, followed by a 32-byte BLAKE2b checksum of the preceding 264 bytes. The exact file length is 296. The public checksum detects storage corruption. AEAD authenticates the envelope on unlock and binds it to both public keys and the archive identity.

Reading-password changes re-encrypt the same reading and owner secrets and atomically replace `keys.dat`. Writing-password changes generate a new writer seed and append an owner-signed policy frame. Access to historical writer envelopes is possible from old passwords or backups. A retired key cannot sign an entry in a subsequent epoch with a different writer public key.

## Journal frames

After `H`, `journal.dat` contains a sequence of frames. Read the first 12 bytes to obtain the total length before allocating. Every frame starts with the following 64 bytes.

| Offset | Bytes | Field |
|---:|---:|---|
| 0 | 4 | ASCII `SJRF` |
| 4 | 4 | Protocol version = 2 |
| 8 | 4 | Entire frame length |
| 12 | 4 | Kind: 1 genesis, 2 policy, 3 entry, 4 imported entry |
| 16 | 8 | Sequence starting at 1, incremented by one per frame |
| 24 | 8 | Policy epoch, starting at 0 |
| 32 | 32 | Previous frame hash, zero in genesis |

The variable body is followed by signature[64] and hash[32]. The signature message is ASCII `SJ2/SIGN` followed by `H`, the entire frame prefix, and the frame body. It excludes the signature and hash. The final hash is BLAKE2b-256 of the entire frame through the last byte of the signature slot. Include the slot even when it is all zero. Verify the link, hash, chronological policy and required signature against the exact bytes before accepting each frame.

### Kind 1 and kind 2

A policy body contains previous mode `u32`, new mode `u32`, writer public key[32], and writer envelope[104]. Mode 0 (Open Sealing) requires all-zero writer and envelope. Mode 1 (Authenticated Sealing) requires a valid writer and a well-formed role-2 envelope bound to the frame epoch. The actual envelope AEAD is checked at writer unlock. Both kinds always require an owner signature.

- Genesis is frame 1, epoch 0, with previous mode 0 and the signed source descriptor below. Its total length is 380.
- A policy transition is 304 bytes. It is legal only after genesis and any pending imported frames. It increases the epoch by exactly one, reports the verified prior mode, and changes the writer identity. Open to open and authenticated transitions retaining the same key are invalid. Disabling zeroes the writer slot. Re-enabling, changing the writing password, and resetting the writing password create fresh signing keys.
- A reader never presents these control frames as diary entries. A mode change leaves all previous verification requirements attached to their original epochs.

Genesis appends a source descriptor to the 144-byte policy body. It is source protocol `u32`, source entry count `u64`, source archive fingerprint[32], source chain head[32]. A new archive uses zero in every source field. The only supported migration source is v1. Its fingerprint is BLAKE2b-256 of the original 52-byte v1 data header. A nonempty source uses its validated final BLAKE2b-256 block hash. An empty source uses the v1 zero head. The descriptor contains no original title, text, entry time or filesystem path. The descriptor does expose a public link to the source and its entry count.

### Kind 3 and kind 4

Entry body offsets, relative to byte 64 of the frame, are as follows.

| Offset | Field |
|---:|---|
| 0 | Sealed per-entry DEK[80], a random 32-byte symmetric key encrypted to the recipient |
| 80 | Random XChaCha20-Poly1305 nonce[24] |
| 104 | Ciphertext length `u32`, including 16-byte tag |
| 108 | Ciphertext of exactly the encoded length |

Entry associated data is ASCII `SJ2/DATA`, `H`, the 64-byte frame prefix and the first 108 bytes of its body. The decrypted payload contains `u32=2`, UTC FILETIME `u64`, minutes east of UTC `i32`, title length `u32`, title bytes, body length `u32`, body bytes, and extension length `u32=0`. The parser rejects trailing bytes. The UTC timestamp and its local representation must be valid Windows FILETIME conversions. The offset must lie in ±1440 minutes.

Body contains 1–1,048,576 bytes of strict UTF-8 without NUL. Title contains zero to 1024 bytes of strict UTF-8, without NUL or control/line separator characters. A whitespace-only input is serialized as empty. The whitespace set is U+0009–000D, U+0020, U+0085, U+00A0, U+1680, U+2000–200A, U+2028–2029, U+202F, U+205F and U+3000. Nonempty titles cannot consist only of these characters. Otherwise accepted title bytes are preserved. Empty is displayed in the chosen UI language. Total entry frame length is 313–1,049,912 bytes. Entry time, time zone offset, title and body all remain inside the AEAD, without separate public indexing or padding.

Kind 3 requires the active epoch. It uses either a zero signature slot (mode 0) or the active writer's Ed25519 signature (mode 1). Kind 4 is legal only in the immediate migration run after genesis, exactly as many times as the source count, and at epoch 0. It requires the owner signature and means verified import. It makes no claim of historic author authentication. V1 imports use an empty title. The reader rejects missing imports as incomplete and additional imported frames as invalid.

## Local checkpoint and commit

V2 uses the existing per-user DPAPI directory and transaction lock. The data anchor uses a separate `.v2-checkpoint` filename derived from BLAKE2b-256(`AID`). Its protected plaintext is ASCII `EJCP`, `u32=2`, AID[32], data byte boundary `u64`, frame count `u64`, chain head[32], entry count `u64`, epoch `u64`, policy frame start `u64`, remaining import count `u64=0`, and writer public key[32]. A protected `.identity` record contains ASCII `EJLP` for a committed binding or `EJPN` for a provisional publication reservation, `u32=2`, BLAKE2b-256 of the normalized Windows directory path bytes (UTF-16LE) and AID[32]. This separate association detects replacements even when the entire archive is substituted at a known path. Identity and frame boundary are both compared on reopen. Earlier copies with the same identity are recognized across locations sharing the checkpoint store. A v2 anchor cannot be replaced through the v1 trust-reset action in this version of the application.

Creation and migration save the initial cursor and an `EJPN` reservation before renaming the staging directory. A failed rename removes only that unfinished reservation, allowing the same vacant target to be retried. If the directory was published but finalizing the binding failed, reopening and verifying the same archive commits its `EJLP` binding. A committed binding is never replaced by creation or migration, and a reservation also rejects a different archive identity.

The application’s separate .location record is local metadata only. The DPAPI plaintext uses EJLC, u32 format 1, u32 archive protocol, 32-byte identity (v1 public key or v2 AID), 16-byte per-open generation, u32 pending local cleanup (0 or 1), u32 UTF-16 code unit count and normalized UTF-16LE path without a terminator. The filename uses the same path digest as .identity. Forgetting a path removes that record and its matching committed binding only. Neither the checkpoint nor either archive file format changes.

Normal append validates the chain and pins any previously verified extension, then writes and flushes the frame. A checkpoint update failure after confirmed flush is reported separately. If write or flush is uncertain, the draft is retained and the writer is blocked until reopen and verification. A truncated ordinary frame is reported and preserved for recovery.

For a policy transition, first flush the complete, already signed frame to an atomic sibling `policy.pending`. Then pin the exact expected new boundary and policy in DPAPI **before** appending it to the archive. After flush, remove the candidate. On reopen, a missing or partially written policy may be resumed only when the existing valid prefix plus the signed candidate matches the exact protected new boundary, and every already present tail byte matches. The operation appends missing bytes and never deletes committed rows. Without the candidate or a trusted complete copy that agrees with the protected boundary, writing remains blocked. An unanchored candidate is never applied.

Creation and migration use the same-directory staging and publish rules in the [security and recovery guide](../SECURITY.md#english-security-summary). A complete compatible representation, including the respective header, sequence, signature and BLAKE2b hash, is fixed by the test vectors in [v2_codec_tests.cpp](../tests/v2_codec_tests.cpp). See [SECURITY.md](../SECURITY.md) for trust and recovery limits.
