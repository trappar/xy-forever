# Bluetooth identity and owner decisions

Part of [Bluetooth update recovery](bluetooth-update.md). All Bluetooth programming and
identity capture described here run on the simulator only. **No physical writer is linked.**

## One decision per erase

In About, a completed physical m2 hold creates one local decision. Host keys cannot supply it.
The final send path spends it before sending prepare, even if delivery or acknowledgement fails.
The decision cannot be copied or saved. A restart always loses it. A clean candidate and power
are checked again at confirmation. The [storage rehearsal](bluetooth-rehearsal.md) runs the
same checks on inert data and exercises the refusal of a second use without a new hold.

A loader reporting no application after a cut can require another hold to repair, but only
with an independently preserved original. The menu offers a distinct action for an installed
1.0.2 that must be started and checked after interruption. This hold never permits an erase.
If the version changes between the decision and the check, stop. A file purporting to show
a failed launch cannot make a known 1.0.2 eligible for rewriting.

The ordinary user volume is writable. No extra file or directory is protected. Old, deleted,
damaged and replayed files must never request an erase on startup. Automatic write retries are
isolated in the protocol fault harness, enabled only at simulator process creation.
Neither an old harness job nor a copied card can select this option. A simulator restart with only an orphaned chip and
no other history must not select that harness. If absolutely all evidence is lost, a healthy
pre-existing target cannot be distinguished from a target someone previously updated.

## What each file proves

The simulated board has an independent private directory, beside its boot image and outside
the volume the computer can edit through XY Forever. It assumes that the host running the
simulator and its private directory are trustworthy. A person with control of that host can
alter or remove its files. File modes and checksums are not a hardware trust boundary.

1. The application identifying itself as 1.0.1 supplies the original reply. Require its
   expected product, version, module serial and name. Both versions can include an
   eight-byte `product_serial` between `serial` and `name`. It cannot replace the module
   serial. Hash the entire suffix, including that optional field and the unescaped
   name, so a missing or changed field fails comparison. The simulator captures the raw reply
   with its SHA-256 in `.ble-original`. It syncs a private read-only file, publishes it
   without overwriting an earlier capture, syncs the parent and reads back the result.
   A later capture must match. Malformed, writable or aliased backups stop the attempt.
   No raw reply belongs in a log or in the public job.
2. `/yaffs2/xy-forever/bluetooth.job` contains the 64-byte XBLE record followed by a
   32-byte SHA-256 of the suffix after the version. The record checksum includes this
   digest and the pinned image digest. Phase 1 also carries the application. The public
   digest must agree with the independent original. A missing public job with an intact
   backup allows an explicit check or repair only. An old format 3 repair had no original.
   It cannot provide verified identity, and a new owner update cannot create one.
3. Before a new attempt, remove the previous independent comparison receipt. Only an
   application that reports 1.0.2 and repeats the original identity can complete. After
   reading the public completion back, save its exact 96 bytes as `.ble-compared` and
   verify them separately. A valid-looking public receipt cannot replace this comparison.
   An old comparison cannot excuse a new mismatch, an absent chip or an unknown reply.
   The comparison is evidence for deciding whether an ordinary boot may continue.
   Neither private file can stand in for a hold.

The simulator's [card checkpoint](bluetooth-durability.md) protects the order of publication.
It grants no permission to the owner path. Inspection of the simulated flash contents is a
test assertion only. The updater must make decisions from the replies available to the host.

## Why a hardware update is still blocked

The target application can rewrite identity data on its first start. Power loss then can
destroy the original serial or name even if every byte of the application reached flash.
A digest can detect this and cannot restore it. The simulated backup preserves a reply for
comparison. There is no qualified way to recover an identity page from that reply. Stock can
also issue a launch before XY Forever gets control.

Before a real attempt, establish independently protected backup and comparison storage,
a demonstrated identity-preserving recovery path, card durability and safe handling of an
interrupted launch on expendable hardware. Neither a status reply nor a clean storage trial
establishes any of those conditions. Do not write OTP, SPI, bootloader metadata or an
unqualified partition for this purpose.
