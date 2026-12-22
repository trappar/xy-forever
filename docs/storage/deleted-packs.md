# Deleted packs

Part of [Package transactions](package-transactions.md).

A boot plan that deletes packs, and neither imports nor deletes a firmware, only renames their folders and records
into `tmp/pkg-v1-delete-<n>`, the first free number. The menu does the rest once it sits idle for a second: the
[collection](package-transactions.md#content-retention-and-collection), in slices of 3 ms, then those folders. The
folders go last, so one that is left says there is still something to collect, to an older version too. A key, a knob
or a request comes first. Any job, upload or storage request stops the collection, and it starts over with every list
read again. It waits while `tmp/` holds any other folder (a paused import, a computer's staging), whose blobs no list
names yet.

The plan does it all itself ("Freeing space") when less than 288 MiB would stay free: the largest `.tfw`, and some
room. Free space running low later, an upload (answered `busy` until then), an import or a plan that doesn't fit runs
the cleanup on that screen first. Too little space is said only after it. Low space alone waits for a second without
requests, and for 5 s after the last MTP operation: the idle cleanup goes on between the files of a copy.

A cleanup that fails is tried again 30 s later; until then nothing waits for it. Nor does anything while a content
journal, which keeps every stored file, is there.
