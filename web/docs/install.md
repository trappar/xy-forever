# The Install page

The web app's **Install** page (`src/pages/install.tsx`, `src/install/`), in full; the summary is in
[the web app's README](../README.md#pages).

It installs XY Forever on a stock OP-XY, with nothing else to install, as one live checklist (`src/install/checklist.ts`): six
steps, each ticked when the page sees it happen or the owner says so. Only the current one shows more than its title, with
one closed "Need help?" (`src/components/checklist.tsx`). Whether there is a step 6 comes from the protocol of the release
it installs (`teaches`: 1.62). Its MTP help comes from
Open-XY's builder flow, and its te-boot (Web MIDI) and dev-menu MTP (WebUSB) code is Open-XY's `ferret.mjs` and
`mtp.mjs` (`src/vendor/open-xy/`, MIT, notices kept; the Ferret copy has no disable command).

1. **Switch on the dev menu.** COM held at power-on shows te-boot's list, which has no "3. dev menu" on a new OP-XY.
   **Switch on the dev menu** reads te-boot's identity over Web MIDI (a 1.2.5 bootloader or unknown firmware is
   refused; older than 1.2.1: the official 1.2.1 update, named exactly) and switches the dev menu on (never off).
   te-boot confirms nothing, so the owner redraws the list (track button 8 two times: "system menu", then "back") and says whether it is there.
   **I already see "3. dev menu"** also goes straight on for an OP-XY that has it already, with no MIDI: the only way on in a
   browser without it. Blocked MIDI and an OP-XY that does not answer each say what to do.
2. **Copy XY Forever.** From that list: track button 3 (dev menu), then 2 (Mac) or 3 (Windows); the computer
   comes from the browser. On a Mac, **Copy XY Forever** reads the top folder's
   `os.ldr` over WebUSB and keeps another OS (not stock 1.2.1, not an XY Forever) as `previous-os.ldr`, read back;
   with no OS kept it checks that the stock `upgrade/firmware/blackfin/bin/os.ldr` is there (by its stock
   1.2.1 size). Then the free storage; it copies our `os.ldr` to the top folder and reads it back. Field Kit, OpenMTP or
   Android File Transfer holding USB shows as an error there, nothing copied. On Windows the owner renames
   an `os.ldr` that is there to `previous-os.ldr`, downloads ours, drags it in and says so.
3. **Write XY Forever.** 2 leaves file transfer (a Mac ticks it from WebUSB's disconnect event), 5 writes. The page
   can't see the write: **It says "firmware written ok!"** goes on. TE Boot sometimes freezes here after
   file transfer: **It's stuck** adds the way out, off, then COM, 3, 5 without file transfer (a cut write is written again:
   [recovery ladder](../../docs/SAFETY.md#recovery-ladder)). Stuck again: **Copy it again**.
4. **Switch your OP-XY off and on.** **Connect** opens the browser's chooser. With a port this browser was granted before
   (remembered in `localStorage`, since Chrome lists the port only while it is there), the page connects by itself, and
   the button is in the help. The help also covers the usual OS starting instead: PLAY at power-on opens a menu that is
   there, else **go back to step 3**, which then begins with COM at power-on. The OP-XY's waiting screen names this button.

   XY Forever answering ends steps 3 and 4 at once, whichever the owner is at; the new step scrolls into view.
5. **XY Forever sets itself up.** Its first start opens its menu and runs [the setup](../../docs/storage/onboarding.md)
   there, asking nothing. The page follows it over `job.status` (`plan_step` of
   `plan_steps`, its label, its job's `done` of `total`; one bar for all six steps, each its expected time's share, as on
   the OP-XY's screen: `src/lib/job-bar.ts`), shows the device's allow question if it asks, and goes on once the setup ended and
   the default is a library entry; nothing is removed. A refusal shows the device's own words (`src/install/finish.ts`); an older XY
   Forever that never starts the setup is named. Meanwhile a card asks for OP-XY 1.2.6 (below); a setup that ends first
   waits here for the file or for **Skip 1.2.6**.
6. **Learn XY Forever.** The OP-XY offers its [tutorial](../../docs/storage/onboarding.md) as the setup ends. The page
   teaches it here, with [the tutorial page](site.md#the-tutorial)'s lesson, and asks for it during the setup already, so
   that the OP-XY never shows the address of that page in between. **Skip the tutorial** ends it there too. An OP-XY that
   is unplugged, or gives no answer for 5 s, is waited for: the same step goes on once it is back. Only right after an install by this page: an XY Forever found there already goes on at
   once, also while somebody runs the tutorial from Settings. OP-XY 1.2.6 is added meanwhile, and the step lasts until both are over.

**OP-XY 1.2.6** (`src/install/newer-os.ts`): the owner downloads the `.tfw` from teenage engineering (a direct link: their
download page tells how to install it with te-boot). After that click the card asks for the file.
**I have the file** opens the file chooser at once. In both states it can be dropped on the page or chosen, with the same checks. A file that is something else is named and asked for again. After the setup it goes to the inbox and is unpacked at the menu, as on the Firmware page (`addFirmwareTfw`,
`importQueuedFirmware`; [the tutorial keeps the screen](../../docs/storage/onboarding.md)), with one bar for both. The
startup firmware stays. A failure shows its reason, **Try again** and **Skip 1.2.6**. No card with 1.2.6 in the library
already, or an XY Forever before protocol 1.54. Without step 6 it is added at the end of step 5. The page alone keeps the
file: a reload asks for it again, unless it is in the inbox.

Then the page hands the connection to the app: every step done and an "XY Forever is installed" notice (where to add
firmware, sound packs and mods, and how to open XY Forever later), whose one button, **Manage device**, leads to Manage's **Device** page, while the OP-XY stays in
its menu (no second power cycle). With the OP-XY gone the notice only has **Close**, or the way back to the site that
sent the visitor.

The page never moves the stock OS, and never touches the content itself. It looks for XY Forever on ports
Chrome already granted (on load, when a port appears, and every few seconds after the copy), never opening the
chooser unasked, and never while a te-boot check or the MTP copy runs; found before any copy, or older than this site,
it switches to Manage's Device page (no notice). A visitor from Open-XY: [the way back](site.md#sent-here-by-open-xy). What the page knows (the dev menu on or seen, the copy done, a stuck write, the
download, the chosen release, the tutorial's step) is kept in `sessionStorage` for a reload. **Copy it again** and a later step's **Start
again** go back to step 2, which then begins with COM at power-on; an uninstall starts at step 1. The pure checks: `src/install/checks.ts`.

When the site offers a canary or preview build ([release](release.md#canary-and-preview-builds)), the line
below the steps, which names the version, offers the other build until the copy: Stable is the default on the live site,
Preview on PR preview deployments. The choice, its pin, is kept with the rest and stays fixed for the rest of the
install: a reload or a newer deployment never swaps the image, and bytes that differ from the kept pin are refused.
