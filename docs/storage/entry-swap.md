# XY Forever storage layout: replacing an entry

Part of [Package transactions](package-transactions.md). A folder can't be renamed over another, so an entry that is
replaced (an update, a rename on the website, `xyf dev`) is away for a moment. Both clients (`clients/ts/src/package-store.ts`,
`clients/python/src/xy_forever/package_store.py`) do it in the same steps, inside one package session:

1. The complete new package, staged and checked in `tmp/`, is renamed to `firmware/<id>.new`.
2. `firmware/<id>` is renamed to `firmware/<id>.old`.
3. xyf only: files that stay the same are renamed from `.old` to `.new` (`keep_unchanged`), not sent.
4. `firmware/<id>.new` is renamed to `firmware/<id>`, and `.old` is erased.

The folder names are the record of the swap: each is written by one rename, whole or not at all, and says which entry it
is of and how far it got. A dot is in no firmware's id, so the menu's library passes over both folders. They are in the library
and not in `tmp/` because the OP-XY itself sweeps `tmp/pkg-*` 10 s after a cut and at every start, and its blob collection
keeps only what the lists of the folders in `firmware/` name, these two among them.

## After a cut

`recover` ends it, in a package session, before a client sweeps `tmp/`:

- `<id>` is there: the swap had not begun or is over. `.new` and `.old` are erased.
- `<id>` is away: `.new` takes its place once every file its `files.sha256` names is in it, those of step 3 fetched from
  `.old` (same path, same hash). If one is missing, `.old` gets its files back and returns. If neither is whole, nothing
  is touched.

Every reader of the library asks for it first (`libraryFolder`, `library`), so nothing is planned from a library without the
entry. It costs a listing of `tmp/` when nothing was cut. With something to end it waits up to 12 s for the package
session: the OP-XY drops a cut client's after 10 s without a file or session request (so it asks `job.status` meanwhile), and one
still held then is another client's, which is left alone. An add that finds
in its own session that an entry came back stops and asks to be run again.

The startup choice, the content's record and the parked workspace go by the id and are not touched. A menu that *starts* while the entry
is away drops its delete mark, as for any name it can't find; updates take the mark off before they begin.

## Earlier clients

npm up to 0.4.0 and xyf up to 0.4.1 kept the old package in `tmp/pkg-v1-<token>-old` (a rename on the website:
`tmp/rename-<token>-old`), where neither they nor the OP-XY spare it. A client of today puts one back if it comes before the
OP-XY's sweep: when the id its name gives is missing in the library and known to the saved setup, the workspace record or a parked
workspace. Else it leaves it alone.

They erase neither `.old` nor `.new`, but take them for firmwares, which the OP-XY can't start. The next current client
ends the swap.
