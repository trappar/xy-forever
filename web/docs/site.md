# Home and the site's flow

How the web app's pages join up; the summary is in [the web app's README](../README.md#pages).

## Home

`src/pages/home.tsx`: owners first, then For developers. Its boot diagram goes from stock to XY Forever's menu once
half in view, then boots each firmware in turn, the menu showing it (`src/assets/firmware-*.png`, rendered from the device
code by `mise run web-menu`; a test fails while one is stale). Replay starts over; it resets once offscreen. Its dot
pictures move only in view; reduced motion stills them.

The feature cards come in multiples of three. The site never claims that packs install faster than with TE Boot.

## Between the pages

The site opens on Home. When a granted port (or the simulator) answers as XY Forever, on load, after the install's
copy or when a port appears, the app takes the connection and switches to Manage (`src/link/detect.ts`). A Manage address
without a connection leads Home, and connecting there returns to it (a bookmark, a reload). An update's or an
uninstall's restart keeps its page: they wait for the OP-XY in place. **Disconnect** leads Home; nothing reconnects
without a click until a reload.

## Sent here by Open-XY

Open-XY links to `/install/?from=open-xy` (its beta: `open-xy-beta`). The name is looked up in `src/app/from.ts`, which
holds the only addresses this site leads back to; any other name is dropped. It stays in the address through navigation
and reloads, and changes this, in the same tab:

- Install says so at the top, without the header's Connect device.
- "XY Forever is installed" has **Configure and install Open-XY** as its button. XY Forever there already: a dialog with the same button at once. Older than this site: the Device page's
  update, then the button.
- Manage has **Back to Open-XY** in its sidebar.
- Open-XY's name in Home's first lines is a link there, and the Firmware and Mods pages each have a line with one. For
  anyone else only the tutorial's end links to Open-XY (**Open-XY and mods**); this visitor has the way back there.

Leaving closes the connection first (`src/app/back.tsx`), so that the other site can open the port at once;
nothing leaves while something is written to the OP-XY.

## The tutorial

`/tutorial` (`src/pages/tutorial.tsx`) and the Install page's last step show one lesson: `src/tutorial/lesson.ts` (where it
is, and why) and `lesson.tsx` (its steps, texts and messages). The OP-XY shows the practice pages and ends steps 2 to 7 by
itself; the page asks it about every 100 ms ([`menu.tutorial`](../../docs/protocol/cmd-tutorial.md)), the next request once
the last is answered, and begins steps 1 and 2. What the person just did, or a control the step has no use for, is what
changed between two answers.

- **An OP-XY that went away** is looked for every second. It answers with the step it is at; one that was switched off has
  no tutorial open, and the page begins the same step again.
- **Step 8** switches the OP-XY off on purpose: two requests without an answer in 250 ms say that it is off, also while its
  USB connection is still up (the other steps wait 5 s before they say so). No tutorial open is how the page knows that
  XY Forever started again; after 20 s without it, the page says so. The step is kept in `sessionStorage`, for a reload meanwhile.
- **A hidden tab**: browsers slow its timers to once a second, or once a minute. After 10 s without a request the OP-XY
  shows the page's address; the page asks at once when it is shown again, and goes on.
- **Opened on the OP-XY** while the app is connected on another page: that page goes here (`watchTutorial` in
  `src/tutorial/page.ts`). It looks twice a second with action 3, which does not count as a page that follows, and goes
  when the OP-XY's count of openings changed, or when the tutorial is open there as it connects: once, so Back stays
  back. It waits while the app works with the OP-XY, a dialog is open, a name is being typed or a chosen firmware
  is not added yet (`data-unsaved`). The Install page does not look: the tutorial is its last step.
- **The page** connects by itself in a browser that was given the OP-XY before, else with **Find my OP-XY**. An XY Forever
  before protocol 1.62 has to be updated first. Settings' **Start the tutorial** leads here; it shows only for
  an XY Forever with the tutorial.

The picture of the OP-XY is `src/components/op-xy-picture.tsx`; buttons in a text are `DeviceButton`, as everywhere.

## The header

Home, Install and the tutorial share one header (`src/components/site-header.tsx`): the logo to Home, the link's state (on Install and the tutorial only once connected), and one
button ("Connect device", or "Open my OP-XY" once this browser has connected). Install has the button at its first step only, the tutorial none. Connected, it leads to Manage; else it
connects in place: an OP-XY this browser was given that answers, otherwise a dialog with what to do at the device and
**Find my OP-XY** (the browser's chooser; `src/components/connect-dialog.tsx`). The app's shell holds that
dialog, so it stays when a page that was still loading at the click arrives; going to another page closes it. While
another tab or app has the OP-XY's port, the dialog and Install say so (`inUse`) and look again every few seconds until
it is closed there. The sidebar shows only while connected; the Device page links to Firmware and Sound packs.
