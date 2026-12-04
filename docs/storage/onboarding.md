# The first start's setup (#289)

Part of [content jobs](jobs.md). The adoption it runs is described there; the content set in
[content-set.md](content-set.md).

A first start is a fresh install: no official firmware in the library. A's check of the default then reports
`doubt_onboard` (`xyf_converge.hpp`), and B opens the menu whatever Menu at power-on says; with PLAY held it opens
anyway. Once the menu has read the library and the record, it runs the setup as the converge sequence (`why_adopt`,
`xyf_mods_io.hpp`), in steps that `job.status` reports (`plan_step` of `plan_steps` 5, `plan_label`) and the menu
log names (`setup: step | i/5 | label`):

1. "Checking the OS": first `xy-forever/onboarding.txt` (`state=running`, written as `config.json` is), then the
   adoption below hashes the stock image.
2. "Adding OS 1.2.1 to the library": the adoption's copy, the light check and the base's content set
   ([content-set.md](content-set.md)).
3. "Reading add-ons": the content packs on the device (the boot plan's pack scan, #290).
4. "Saving the base": `config.json` with the entry as its base (read back from the record, never a constant: #188),
   the default and the fingerprint.
5. "Choosing what power-on does": the Settings page's Menu at power-on list opens. The pick is written to
   `settings.txt` (even when it is the value already there), then `onboarding.txt` says `state=done`, and the plan
   ends (`plan_steps` 0). The menu stays.

While `onboarding.txt` says `state=running`, A reports `doubt_onboard` again and the menu runs the setup again: each
step skips what is done (a power cut after the copy goes on at its content set), so a cut setup resumes and an
unanswered question is asked again. An OP-XY updated from an earlier XY Forever has official firmware and no
`onboarding.txt`: it starts as it did, and the menu log says `setup: not due: | <base> | is in the library`.
