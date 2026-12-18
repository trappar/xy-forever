# XY Forever storage layout: pack take-over

Part of [Package transactions](package-transactions.md) (#424).

A pack put in `content/dlc/` some other way (teenage engineering's updater: no records) is taken over in place when
it is turned off (#424, `usb_service_pack_take.ipp`), as the plan's step before its turn-off. It walks the folder
(regular files and folders only, at most 4,096 files and 160-byte paths), then for each file: B reads it, hashing, and
puts it into a new read-only file A creates under `tmp/pkg-take/`, which one rename makes `blobs/<sha256>`. An
existing blob is kept and read back instead; a writable one is replaced. The blob is linked as a staged alias, and one
rename puts the alias over the live name. A file already sealed is hashed first: when it is its blob's own file, it is
done. The live name is the found file or a link to the same bytes at every point, and the free space needed is one
file. The records are written last and published by one rename, so a cut leaves the pack with no records: the next
plan takes it over again, skipping the files already linked. A delete takes nothing over: the folder goes by one
rename into `tmp/`, as any pack's.
