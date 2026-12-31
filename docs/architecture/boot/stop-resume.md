# STOP and resume in the boot plan

Part of [boot architecture](../boot.md).

The boot plan ([convergence](convergence.md)) runs its steps in order: the content pack steps, the mods to switch
(Open-XY's `settings.json`, one write), the content switch, the record and the fingerprint. STOP (or m1) on the progress screen stops the running step at once and the
menu stays. What is done stays done.

## The plan's record

A plan with a step that STOP can stop at once (a pack step) first replaces `converged.json` with
`"plan":"running"` (`converge.hpp` `plan_running_text`). Its end writes the fingerprint, as before. A
STOP or a power cut leaves the record:

- a plain power-on finds no fingerprint, so A doubts and the plan runs before the OS boots
  (`why_power_on`);
- a start holding PLAY, or Menu at power-on set to Always, opens the menu, which runs the plan at once
  (`why_resume`, "Finishing stopped changes") and stays.

Each step skips what is done (the plan is computed again from what is on disk). A failure that is not a STOP
replaces the record with `"plan":"failed"`, so a failing plan does not run again by itself. The menu says why, and
m4 tries again.

SHIFT + m4 (apply, no boot) keeps the same record and stops, resumes and fails the same way.

A boot once (`library.boot`, `menu.converge` mode 2) runs the saved pack changes as its
plan but converges nothing for the default, so its end writes `"plan":"once"` instead of the fingerprint: the
menu start does not resume it, and a plain power-on converges the default as usual. From the Firmware page (m4,
`Action::boot_once`) with changes waiting, SHIFT + m4's plan runs first, then this one; a STOP or failure in the first
stays in the menu.

## What each step does on STOP

- **Pack import**: pauses after the member it is writing (`usb_menu_pack_import.cpp`). Its staging folder
  `tmp/pkg-r-<16 hex of the .tfw's identity>/` and its progress records (`.p0`, `.p1`) are kept. The resume
  extracts from the member the record names (records every 8 MiB or 256 members, at the end of the extraction
  and at a pause). In the blob phase it skips the members already linked to their blob. The records and the
  publish are redone whole. The code comment that owns the record lists its layout and points.
- **Removing a pack, freeing space**: ends at once; the next plan does what is left. After a cut or a
  failure the delete marks are still saved: a marked pack with records and no folder is deleted on; one whose
  `.tfw` was turned on and is used up is the new copy, and stays.
- **The content set** (a base's `content.sha256`): its reading ends, and the next plan reads it again (one pass).
- **Switching mods, installing content, saving**: these go on to the plan's end. Then the menu stays, with no boot. The bottom line says so.

The startup sweep keeps `tmp/pkg-r-*` (with its records) only while the plan's record says
running, and skips the idle blob collector on that start. Every other start removes them as leftovers.

Tests: `tests/test_sim_stop_resume.py` (STOP and a cut in each import phase and between steps).
