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

- Install says so at the top, without the Stable/Canary choice and the header's Connect device.
- "XY Forever is installed" has **Configure and install Open-XY** (also beside the offer of original firmware, in place of Skip
  for now). XY Forever there already: a dialog with the same button at once. Older than this site: the Device page's
  update, then the button.
- Manage has **Back to Open-XY** in its sidebar.

Leaving closes the connection first (`src/app/back.tsx`), so that the other site can open the port at once.

## Links to Open-XY

For every visitor, in Home's first lines and on the Firmware and Mods pages (`OpenXyLink` in `src/app/back.tsx`): to
Open-XY's front page, or while an OP-XY is connected to its connect step, the connection closed first. The link is off
while something is written to the OP-XY.

## The header

Home and Install share one header (`src/components/site-header.tsx`): the logo to Home, the link's state, and one
button ("Connect device", or "Open my OP-XY" once this browser has connected). Connected, it leads to Manage; else it
connects in place: an OP-XY this browser was given that answers, otherwise a dialog with what to do at the device and
**Find my OP-XY** (the browser's chooser; `src/components/connect-dialog.tsx`). The app's shell holds that
dialog, so it stays when a page that was still loading at the click arrives; going to another page closes it. While
another tab or app has the OP-XY's port, the dialog and Install say so (`inUse`) and look again every few seconds until
it is closed there. The sidebar shows only while connected; the Device page links to Firmware and Content.
