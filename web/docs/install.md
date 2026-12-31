# The Install page

The web app's **Install** page (`src/pages/install.tsx`, `src/install/`), in full; the summary is in
[the web app's README](../README.md#pages).

It installs XY Forever on a stock OP-XY, with nothing else to install, as one live checklist (`src/install/checklist.ts`): seven
steps, each ticked when the page sees it happen or the owner says so, with a "Taking a while?" help that opens by itself after 20 s on the
same step (`src/components/checklist.tsx`). Its wording, MTP FAQ and "start fresh with OS 1.2.1" path come from
Open-XY's builder flow, and its te-boot (Web MIDI) and dev-menu MTP (WebUSB) code is Open-XY's `ferret.mjs` and
`mtp.mjs` (`src/vendor/open-xy/`, MIT, notices kept; the Ferret copy has no disable command).

1. **Switch on the dev menu.** COM held at power-on shows te-boot's list, which has no "3. dev menu" on a new OP-XY.
   **Switch on the dev menu** reads te-boot's identity over Web MIDI (a 1.2.5 bootloader or unknown firmware is
   refused; older than 1.2.1: the official 1.2.1 update, named exactly) and switches the dev menu on (never off).
   te-boot confirms nothing, so the owner redraws the list (8 "system menu", 8 "back") and says whether it is there.
   **I see "3. dev menu"** also goes straight on for an OP-XY that has it already, with no MIDI: the only way on in a
   browser without it. Blocked MIDI and an OP-XY that does not answer each say what to do.
2. **Open file transfer, then install (or copy).** From that list: 3 (dev menu), then 2 (Mac) or 3 (Windows); the computer
   comes from the browser. A quiet line says how to get the list back, or back to step 1. On a Mac, **Install XY Forever** reads the top folder's
   `os.ldr` over WebUSB and keeps another OS (not stock 1.2.1, not an XY Forever) as `previous-os.ldr`, read back;
   with no OS kept it checks that the stock `upgrade/firmware/blackfin/bin/os.ldr` is there (by its stock
   1.2.1 size). Then the free storage; it copies our `os.ldr` to the top folder and reads it back: "Copied and read back" ticks. Field Kit, OpenMTP or
   Android File Transfer holding USB shows as an error there, nothing copied. On Windows the owner checks that stock
   file in Explorer (about 2,318 KB; "missing or another size" stops with the official 1.2.1 download), renames
   another OS's `os.ldr` to `previous-os.ldr`, downloads `os.ldr`, drags it in and says so.
3. **Write XY Forever.** 2 leaves file transfer (a Mac ticks it from WebUSB's disconnect event), 5 writes. The page
   can't see the write: **It says "firmware written ok!"** goes on. A write stuck on "looking for /os.ldr" after file
   transfer has its own help (closed until asked): off, then COM, 3, 5 without file transfer.
4. **Switch your OP-XY off and on.** **It's back on** goes on. No event is taken for the restart: te-boot's MIDI port
   needs the MIDI permission (step 1 can be passed without it), and it would go away for a pulled cable, or for a
   switch-off before the write, just the same.
5. **Connect to your OP-XY.** **Connect** opens the browser's chooser. With a port this browser was granted before
   (remembered in `localStorage`, since Chrome lists the port only while it is there), the page connects by itself. The
   help of steps 4 and 5 covers the usual OS starting instead: PLAY at power-on opens a menu that is there, else **go back
   to step 3**, which then begins with COM at power-on. The OP-XY's waiting screen names this button.

   XY Forever answering ends steps 3 to 5 at once, whichever the owner is at; only the current step shows its
   instructions, and it scrolls into view.
6. **XY Forever sets itself up.** Its first start opens its menu and runs [the setup](../../docs/storage/onboarding.md)
   there, asking nothing (the step and the installed notice say to hold PLAY for the menu). The page follows it over `job.status` (`plan_step` of
   `plan_steps`, its label, its job's `done` of `total`; one bar for all six steps, each its expected time's share, as on
   the OP-XY's screen: `src/lib/job-bar.ts`), shows the device's allow question if it asks, and goes on once the setup ended and
   the default is a library entry; nothing is removed. A refusal shows the device's own words (`src/install/finish.ts`); an older XY
   Forever that never starts the setup is named.
7. **Learn XY Forever.** The OP-XY offers its [tutorial](../../docs/storage/onboarding.md) as the setup ends. The page
   asks how far it is once a second (`menu.tutorial`) and waits, however long, until it reached its last page or was
   skipped or stopped on the OP-XY. **Skip** ends it there too. An OP-XY that is unplugged, or gives no answer for 5 s,
   ends the step as well. Only right after an install by this page: an XY Forever found there already goes on at
   once, also while somebody runs the tutorial from Settings. An XY Forever without the request has no such step.

Then the page hands the connection to the app: every step done and an "XY Forever is installed" notice (how to open the
menu, and that it is connected now), whose **Manage device** leads to Manage's **Device** page, while the OP-XY stays in
its menu (no second power cycle). With the OP-XY gone the notice only has **Close**, or the way back to the site that
sent the visitor.

The page never reads or moves the stock OS, and never touches the content itself. It looks for XY Forever on ports
Chrome already granted (on load, when a port appears, and every few seconds after the copy), never opening the
chooser unasked, and never while a te-boot check or the MTP copy runs; found before any copy, or older than this site,
it switches to Manage's Device page (no notice). A visitor from Open-XY: [the way back](site.md#sent-here-by-open-xy). What the page knows (the dev menu on or seen, the copy done, the
download, the chosen release, the tutorial's step) is kept in `sessionStorage` for a reload. **Copy it again** and a later step's **Start
again** go back to step 2, which then begins with COM at power-on; an uninstall starts at step 1. The pure checks: `src/install/checks.ts`.

When the site offers a canary or preview build ([release](release.md#canary-and-preview-builds)), the page shows a
build selector before the copy: Stable (the default) or Canary on the live site, and Stable or Preview (selected by
default) on PR preview deployments. The choice, its pin, is kept with the rest and stays fixed for the rest of the
install: a reload or a newer deployment never swaps the image, and bytes that differ from the kept pin are refused.
