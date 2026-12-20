# Home and the site's flow

How the web app's pages join up; the summary is in [the web app's README](../README.md#pages).

## Home

`src/pages/home.tsx`: owners first, then For developers. Its boot diagram goes from stock to XY Forever's menu once
half in view, then boots each firmware in turn, the menu showing it (`src/assets/menu-*.png`, rendered from the device
code by `mise run web-menu`; a test fails while one is stale). Replay starts over; it resets once offscreen. Its dot
pictures move only in view; reduced motion stills them.

## Between the pages

The site opens on Home, or on Manage in a browser that connected before (the site's first load only: the logo and
Disconnect still show Home). When a granted port (or the simulator) answers as XY Forever, on load, after the install's
copy or when a port appears, the app takes the connection and switches to Manage (`src/detect.ts`). Without a
connection, Manage shows **Connect** (waiting for the OP-XY, in a browser that connected before) and looks the same
way. **Disconnect** leads Home; nothing reconnects without a click until a reload.

Home, Install and Connect share one header (`src/components/site-header.tsx`): the logo to Home, and one button to
Manage ("Connect device", or "Open my OP-XY" once this browser has connected). The sidebar shows only while connected;
the Device page links to Firmware and Content.
