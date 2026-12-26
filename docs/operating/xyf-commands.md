# xyf logs, xyf settings and xyf old-mods

[← The xyf reference](../../clients/python/README.md)

Three `xyf` commands in full: what they print and what each line means. Both wait for the XY Forever menu as every
command does (`--wait`, the power line).

## xyf logs

`xyf logs` copies the OS's logs (the stock OS writes one per start, `/yaffs2/logs`) and XY Forever's reports of the
last boot that are new into `./xyf-logs`, then prints the last 40 lines of the OS's newest log (`--all`: every line)
and says whether that start was your last `xyf dev` boot (noted on this computer). Lines read
`seconds.ms.us: I module[line]: text` (`bfm` instead of `I`: the OS's other processor). After `xyf menu` it ends with
`[close log file]` (the OS's restart; its last seconds' lines can be missing); your machine's lines appear there when
it calls the OS's logger. Then the XY Forever menu's log (its boot decision, screen, jobs, restarts).

## xyf settings

The OP-XY's own settings (its Settings pages), the same the website's Settings page changes.

```sh
xyf settings                    # each setting, its value and what that value does
xyf settings set saver off      # change one: in effect at once, saved by the OP-XY a moment later
xyf settings -h                 # every setting and value, with what each does
```

A setting and a value can be given by name (`power_on`, `usb`, `confirm`, `saver`, `workspaces`; `mtp_serial`, `off`, `10`) or as
the OP-XY's pages name them (`"menu at power-on"`, `"MTP + serial"`). The names and words are the protocol
spec's (`protocol/v1.json` `settings`), the same the website shows.

| Output | Meaning, and what to do |
|---|---|
| `menu at power-on   play held    hold PLAY at power-on to open it` | One line per setting: its name on the OP-XY, its value, a few words on what that value does. |
| `Not saved yet: …` | A change waits for the OP-XY's quiet moment, or its write failed (it says which); it is in effect either way. |
| `xyf settings: workspaces is now off: every firmware opens the same project` | The change is in effect on the OP-XY and shows on its Settings page; it saves it by itself. |
| `refused: no setting 'foo': one of power_on, usb, confirm, saver, workspaces` or `refused: saver takes 1, 2, 5, 10, off` (exit 2) | Nothing was sent: use a name or value the line lists (a value by its word or label, never its number). |
| `refused: USB mode MTP turns serial off … Add --yes to do it.` (exit 2) | `usb mtp_only` needs `--yes`: after it no tool reaches the OP-XY until USB mode is changed back on the OP-XY itself (Settings → USB → USB mode, MTP + serial). |
| `Serial is off on your OP-XY: …` (exit 2, any xyf command) | USB mode is MTP: change it back on the OP-XY itself, as the line says. |
| `refused: The settings are from a newer XY Forever.` (exit 2) | The OP-XY keeps that file unchanged and runs on the defaults, asking before control: update XY Forever, or change nothing. |
| `the OP-XY speaks XY Forever protocol X; xyf needs 1.48 …` | Update XY Forever at the website first. |

**Ask before control** (`confirm`, off by default) can be turned on or off here too, as on the OP-XY. Off, any
computer plugged in controls it without the question.

## xyf old-mods

The mod files an older Open-XY install left in `content/` that no firmware in the library uses
([how they are recognised](../storage/old-mod-files.md)), as the website's Mods page offers them.

```sh
xyf old-mods            # how many there are; --verbose names each
xyf old-mods --remove   # delete them, and the folders left empty
```

| Output | Meaning, and what to do |
|---|---|
| `an older Open-XY left 42 mod files that nothing uses. --remove deletes them.` | Nothing was changed. |
| `removed 42 mod files` | Done. Cut short, run it again: it finishes. |
| `2 changed files stay` | At a mod's path but not as published: yours, or a test version's. Delete them by hand if you don't want them. |
| `failed: NAME may use them: it starts with the files as they are` (exit 1) | A custom firmware is in the library. Nothing was changed. |
| `failed: a content switch is unfinished: …` (exit 1) | Start the OP-XY once, then run it again. |
