# The first start's setup

Part of [content jobs](jobs.md). The adoption it runs is described there; the content set in
[content-set.md](content-set.md).

A first start is a fresh install: no OS in the library. A's check of the default then reports
`doubt_onboard` (`converge.hpp`), and B opens the menu whatever Menu at power-on says; with PLAY held it opens
anyway. Once the menu has read the library and the record, it runs the setup as the converge sequence (`why_adopt`,
`mods_io.hpp`), in steps that `job.status` reports (`plan_step` of `plan_steps` 6, `plan_label`) and the menu
log names (`setup: step | i/6 | label`):

1. "Checking the OS": first `xy-forever/onboarding.json` (`state` `running`, written as `config.json` is), then the
   adoption below hashes the stock image.
2. "Adding firmware to the library": the stock adoption (OP-XY 1.2.1 from `upgrade/`) and the previous OS's
   adoption. No stock `os.ldr`, or not OP-XY 1.2.1: no OP-XY 1.2.1 entry, and the setup goes on. The previous OS,
   when there is one, becomes the default. Otherwise the device uses OP-XY 1.2.1 when present.
   With neither OS, setup finishes with an empty startup choice and leaves the menu open.
   The owner can add firmware later.
3. "Reading content": the content found ([content-set.md](content-set.md#what-the-first-start-keeps)), its own
   step so its MiB count has its own bar.
4. "Saving stock recovery files": the [stock recovery](stock-recovery.md) check, which saves OS 1.2.1 and its
   factory files (over a minute, most of the setup). Missing files do not prevent setup from finishing.
5. "Reading sound packs": the sound packs on the device (the boot plan's pack scan).
6. "Saving settings": `config.json` with the default as its base (read back from the record, never a
   constant), the default and the fingerprint. The plan ends (`plan_steps` 0), `onboarding.json` says `done` and the menu
   stays.

While no client has said hello since the start, the screen shows "almost there" and sends the owner back to the install
page in place of the progress (`mods_io.hpp` `page_waits`, `screen.hpp` `waiting`); the steps run the same behind it. It
ends when a client says hello (the progress, wherever it is, or home once the setup ended), at m4 ("skip connecting"), and
by itself when home has something to say: a failure, no OP-XY 1.2.1 found, a lost link. After the setup it stays.
The screen saver never starts before the menu shows, and no key stops the setup. Nothing is stored: a setup resumed after a cut waits again, and a page that was
connected ends that by itself. The menu log has its start and its end with the reason.

It asks nothing: no `settings.json` is written, so Menu at power-on stays PLAY held and Ask before USB control off
(their defaults). With that setting on (a `settings.json` already there), the computer connected during this boot is
still not asked "Let this computer control your OP-XY?": its first connection is allowed at once, and once that cable is out the next
one is asked (`usb_menu_entry.cpp`).

While `onboarding.json` says `running`, A reports `doubt_onboard` again and the menu runs the setup again: each
step skips what is done (a power cut after the copy goes on at its content set), so a cut setup resumes. An OP-XY updated from an earlier XY Forever has an OS in the library and no
`onboarding.json`: it starts as it did, and the menu log says `setup: not due: | <base> | is in the library`.
The line the setup leaves: "<name> <version> starts next, OP-XY 1.2.1 is on Firmware." (or "no OP-XY 1.2.1
found."), or "OP-XY 1.2.1 is in the library and starts next." with no previous OS. It shows once the tutorial is over.

**The tutorial** ([menu guide](../guide/menu.md#the-tutorial), `ui/tutorial.hpp`) is offered each time a setup ends well,
with or without OP-XY 1.2.1 found, and at no other time: `setup_ended` is its only trigger. On screen it comes after "almost there". Nothing is recorded, so a power cut on
the offer skips it.

- Its ten steps follow real use: PLAY held for 0.9 s, the logo, Home, Sound packs, Review, the boot, which leads to its last page.
  The steps name their control the first time. After that the band names it after 6 s without a move (`help_ms`), or after a
  press that doesn't help.
- It ends by itself only for a lost storage link, storage that is gone, a change a computer has to repeat, or a boot a
  computer asked for that failed: Home says which. A stuck USB link waits until it is over.
- The Install page follows it: `menu.tutorial` says how far it is, and can end it as STOP does (the page's **Skip the tutorial**).
  Asked within the last 10 s (`follow_ms`), its last page also says "Continue on your computer."
  The request counts as no USB use: no USB mark, and the battery's `usb_quiet` goes on.
- Its last page also ends once a computer sends data, so that Home shows it (`lesson_step`). Not while the Install page
  follows it: that page sends OP-XY 1.2.6 meanwhile.
- The screen saver never starts while it shows, its offer and its last page included (`saver_step`).
- "done" on its last page and "boot" on Home are the same button. So, however it ended, a press that boots counts only
  from 400 ms after Home is on the display, as an answer to the USB question does (`home_gate`). Earlier ones are dropped.
- A firmware's import that a computer asked for at the menu (`menu.converge` mode 4) runs under it: the tutorial keeps the
  screen, the keys and the knobs (`plan_covers`), and its times go on while B waits for A (`lesson_time`). Once it is over, the import's progress shows if it still runs, and STOP
  there stops it. Every other plan covers the tutorial.
- The USB question and an uninstall a computer started cover it and take the keys and turns. The step then comes back as
  it was, without a hold of PLAY.
