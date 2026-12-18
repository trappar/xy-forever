# STOP and resume in the boot plan (#291)

Part of [boot architecture](../boot.md).

The boot plan ([convergence](convergence.md)) runs its steps in order: the content pack steps, the build, the
content switch, the record and the fingerprint. STOP (or m1, #187) on the progress screen stops the running step at once and the
menu stays. What is done stays done.

## The plan's record

A plan with a step that STOP can stop at once (a pack step or a build) first replaces `converged.json` with
`"plan":"running"` (`xyf_converge.hpp` `plan_running_text`). Its end writes the fingerprint, as before. A
STOP or a power cut leaves the record:

- a plain power-on finds no fingerprint, so A doubts and the plan runs before the OS boots
  (`why_power_on`);
- a start holding PLAY, or Menu at power-on set to Always, opens the menu, which runs the plan at once
  (`why_resume`, "Finishing stopped changes") and stays.

Each step skips what is done (the plan is computed again from what is on disk). A failure that is not a STOP
replaces the record with `"plan":"failed"`, so a failing plan does not run again by itself. The menu says why, and
PLAY on the first row tries again.

A boot once (PLAY on another firmware, `library.boot`, `menu.converge` mode 2) runs the saved pack changes as its
plan but converges nothing for the default, so its end writes `"plan":"once"` instead of the fingerprint (#455): the
menu start does not resume it, and a plain power-on converges the default as usual.

## What each step does on STOP

- **Pack import**: pauses after the member it is writing (`usb_service_pack_import.ipp`). Its staging folder
  `tmp/pkg-r-<16 hex of the .tfw's identity>/` and its progress records (`.p0`, `.p1`) are kept. The resume
  extracts from the member the record names (records every 8 MiB or 256 members, at the end of the extraction
  and at a pause). In the blob phase it skips the members already linked to their blob. The records and the
  publish are redone whole. The code comment that owns the record lists its layout and points.
- **Removing a pack, freeing space**: ends at once; the next plan does what is left.
- **The content set** (a base's `content.sha256`): its reading ends, and the next plan reads it again (one pass).
- **The build**: pauses (`mod_job.cpp` `pause`) and keeps its output `tmp/job-r-<16 hex of the inputs' digest>/`.
  The resumed build runs the steps that work in RAM again (they are deterministic). Then it keeps every output
  whose `.part` (or a finished file) has the expected size, and writes the rest. Verify reads every output
  back, as always. The menu log says `build: outputs kept | <kept> | <outputs>`.
- **The library commit, installing content, saving**: these go on to the plan's end (stopping there would leave a
  build that the record does not name). Then the menu stays, with no boot. The bottom line says so.

The startup sweep keeps `tmp/job-r-*` and `tmp/pkg-r-*` (with its records) only while the plan's record says
running, and skips the idle blob collector on that start. Every other start removes them as leftovers.

Tests: `tests/test_sim_stop_resume.py` (STOP and a cut in each import phase, between steps and in a build).
`host/mod_assemble.cpp` checks a pause at every step, then a resume.
