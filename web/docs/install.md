# The Install page

The web app's **Install** page (#178, #283, `src/pages/install.tsx`, `src/install/`), in full; the summary is in
[the web app's README](../README.md#pages).

It installs XY Forever on a stock OP-XY, no other apps, as one live checklist (`src/install/checklist.ts`): three
steps, each ticked when the page sees it happen, with a "Taking a while?" help that opens by itself after 20 s on the
same step (`src/components/checklist.tsx`). Its wording, MTP FAQ and "start fresh with OS 1.2.1" path come from
Open-XY's builder flow, and its te-boot (Web MIDI) and dev-menu MTP (WebUSB) code is Open-XY's `ferret.mjs` and
`mtp.mjs` (`src/vendor/open-xy/`, MIT, notices kept; the Ferret copy has no disable command).

1. **Open file transfer, then send (or copy).** The dev menu is assumed on: hold COM at power-on, then 3 (dev menu)
   and 2 (Mac) or 3 (Windows); the computer comes from the browser. On a Mac, **Send XY Forever** reads the top folder's
   `os.ldr` over WebUSB and keeps another OS (not stock 1.2.1, not an XY Forever) as `previous-os.ldr`, read back
   (#407); with no OS kept it checks that the stock `upgrade/firmware/blackfin/bin/os.ldr` is there (by its stock
   1.2.1 size). Then the free storage; it copies our `os.ldr` to the top folder and reads it back: "Copied and read back" ticks. Field Kit, OpenMTP or
   Android File Transfer holding USB shows as an error there, nothing copied. On Windows the owner checks that stock
   file in Explorer (about 2,318 KB; "missing or another size" stops with the official 1.2.1 download), renames
   another OS's `os.ldr` to `previous-os.ldr`, downloads `os.ldr`, drags it in and says so. Web MIDI is used only behind **I don't see "3. dev menu"**: te-boot's identity
   is read (a 1.2.5 bootloader or unknown firmware is refused; older than 1.2.1: the official 1.2.1 update, named
   exactly), the dev menu switched on (never off), and the 8·8 redraw explained.
2. **Write, then restart.** 2 leaves file transfer (a Mac ticks it from WebUSB's disconnect event), 5 writes, then
   a power cycle. "Written and started" ticks when XY Forever answers. With a port this browser was granted before
   (remembered in `localStorage`, since Chrome lists the port only while it is there), the page connects by itself;
   otherwise **Connect to your OP-XY** opens the chooser. A write that did not happen cannot be seen (the usual OS
   has no serial port): the step's help says how to tell, and a Connect that finds no XY Forever after the copy says
   so. A write stuck on "looking for /os.ldr" after file transfer has its own help (closed until asked): off, then COM,
   3, 5 without file transfer; the looks then find XY Forever as usual.
3. **XY Forever sets itself up.** Its first start opens its menu and runs the setup there (#289): it adopts that
   stock file (hashed, copied into library entry `opxy-121`; `docs/storage/jobs.md`) and the previous OS (entry
   `previous` with the content as found, the default; #407), reads the add-ons and saves the base, asking nothing
   (#407: power-on stays PLAY held; the step and the installed notice say to hold PLAY for the menu, and the
   installing computer is not asked to be allowed). The page follows it over `job.status` (`plan_step` of
   `plan_steps`, its label, the copy's bytes), shows the device's allow question if it asks, and once the setup ended and
   the default is a library entry, hands the connection to the app: the page shows every step done and an "XY Forever is installed" notice
   (how to open the menu, and that it is connected now), whose **Open Device** leads to Manage's **Device** page
   (**Mods** while mods are on, #393), while the OP-XY stays in its menu (no second power cycle); nothing is removed. A refusal shows the device's own words (`src/install/finish.ts`); an older XY
   Forever that never starts the setup is named.

The page never reads or moves the stock OS, and never touches the content itself. It looks for XY Forever on ports
Chrome already granted (on load, when a port appears, and every few seconds after the copy), never opening the
chooser unasked, and never while a te-boot check or the MTP copy runs; found before any copy, it switches to Manage's
Device page (no notice). What the page knows (the copy done, the download, the chosen release) is kept in
`sessionStorage` for a reload. The pure checks: `src/install/checks.ts`. The earlier per-stage links
(`/install/<stage>/`) lead to the one page.

When the site offers a canary or preview build ([release](release.md#canary-and-preview-builds)), the page shows a
build selector before the copy: Stable (the default) or Canary on the live site, and Stable or Preview (selected by
default) on PR preview deployments. The choice, its pin, is kept with the rest and stays fixed for the rest of the
install: a reload or a newer deployment never swaps the image, and bytes that differ from the kept pin are refused.
