# Files

These are the file methods of `Client` (`src/client.ts`, in [the client](../README.md)). Their tests are in
`test/files.spec.ts`.

Paths are absolute, on the OP-XY's two storages: `/yaffs2` (system) and `/fat32` (user). You can change files only under
`WRITE_ROOTS` (`/yaffs2/`, `/fat32/`). You can never change `PROTECTED_NAMES` (`/yaffs2/bootloader.dev`, and `/yaffs2/upgrade`
with everything in it). Before a destructive call, show the user the path and ask first.

`inWriteArea(path)` checks the path of each change. It fails for a path outside the roots, a protected name, or an empty, `.`,
or `..` part. The client then throws `refused` with the device's reason and `status: null`, and sends nothing. The device
checks the path again.

| Method | Does |
|---|---|
| `listDir(path)` | gives every entry `{ name, nameBytes, kind: 'file' \| 'folder' \| 'other', size }`, from all pages, in the device's order |
| `readFile(path, { onProgress })` | reads the whole file in pieces of up to 4 KiB, with `onProgress(done, null)`. If a streamed reply is lost, the client can resume at the missing byte in pieces of up to 1 KiB |
| `writeFile(path, data, { onProgress })` → `{ written, readbackCrc, hashed }` | creates or replaces a file, and makes missing folders. It streams pieces of up to 4 KiB. If one is lost, it resumes at the missing byte in pieces of up to 1 KiB. It then checks the file by read-back CRC. `hashed` is always true: the read-back also gave the SHA-256 of the data, so you don't need `fileSha256` |
| `deleteFile(path)`, `removeDir(path)`, `makeDir(path)` | delete one file, delete one empty folder (`state` if it isn't empty), make one folder (`not_found` if there is no parent, `storage` if the folder exists) |
| `renamePath(source, target)` | renames or moves a file or a whole folder (1.8). It never replaces a file. Errors: `state` if the target exists, `not_found` if there is no source or target folder, and `storage` for a move of a folder into itself |
| `copyFile(source, target, { size })` → `{ bytes }` | copies one file on the device (1.9). Errors: `too_large` above `info.limits.stage` bytes, and `state` if the target exists. It waits 60 s, and 1 s more for each 10000 bytes of `size` (by default, from the list of the source folder). It discards a staging |
| `copyTree(source, target, { onProgress })` → `{ files, bytes }` | copies a file or a folder, as `uv run xyf-host cp -r` does. For a folder, it uses `makeDir` and one `copyFile` for each file, recursively. It stops at the first failure. If the target is inside the source, it throws `RangeError` and sends nothing |
| `libraryBoot(id, { confirm: true })` | boots a library entry once and leaves XY Forever, so the link disconnects. Without `confirm: true`, it throws a `TypeError` and sends nothing |

A device error is an `XyfError`:

- `code` is the status (`refused`, `not_found`, `state`, `storage`, ...).
- `fields.error` is the file system's error number.
- The message is `command path: reason`, with the reason in plain words (`fileReason(error)`).
