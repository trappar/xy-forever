# Home and the site's flow

How the web app's pages join up; the summary is in [the web app's README](../README.md#pages).

## Home

`src/pages/home.tsx`: owners first, then For developers. Its boot diagram goes from stock to XY Forever's menu once
half in view, then boots each firmware in turn, the menu showing it (`src/assets/firmware-*.png`, rendered from the device
code by `mise run web-menu`; a test fails while one is stale). Replay starts over; it resets once offscreen. Its dot
pictures move only in view; reduced motion stills them.

"Fewer steps" compares adding things with TE Boot and XY Forever: the steps, then the measured times (how: the comment
on `Times`). Installing a pack takes about as long in both, so the page never says XY Forever installs packs faster.

## Between the pages

The site opens on Home. When a granted port (or the simulator) answers as XY Forever, on load, after the install's
copy or when a port appears, the app takes the connection and switches to Manage (`src/link/detect.ts`). A Manage address
without a connection leads Home, and connecting there returns to it (a bookmark, a reload). An update's or an
uninstall's restart keeps its page: they wait for the OP-XY in place. **Disconnect** leads Home; nothing reconnects
without a click until a reload.

Home and Install share one header (`src/components/site-header.tsx`): the logo to Home, the link's state, and one
button ("Connect device", or "Open my OP-XY" once this browser has connected). Connected, it leads to Manage; else it
connects in place: an OP-XY this browser was given that answers, otherwise a dialog with what to do at the device and
**Find my OP-XY** (the browser's chooser; `src/components/connect-dialog.tsx`). The sidebar shows only while connected;
the Device page links to Firmware and Content.
