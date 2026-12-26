# Operating the device

How to build, install and test XY Forever on an OP-XY, and how to work with the person
at the device. The rules in [SAFETY.md](SAFETY.md) are binding for everything here.

## Contents

- [First device install](operating/first-install.md): stock files off the OP-XY, the first install through the dev menu, the first device pass
- [Build, verify, install](operating/build-install.md): build, verify and install XY Forever, every build
- [Checks](operating/checks.md): tests, tiers, budgets, the PR gate (`mise run check`), the firmware cache, no real device in tests
- [CI](operating/ci.md): the GitHub Actions workflows, what runs when, the one required check, publishing environments
- [Device pass](operating/device-pass.md): `scripts/device/device_pass.py`: stages, flags, NEED/exit 3, recovery
- [Host tool](operating/host-tool.md): `uv run xyf-host` and its file commands
- [Automatic menu restart](operating/menu-restart.md) with `xyf menu` or `xyf dev` on macOS and Windows
- [Importing Open-XY builder ZIPs](operating/open-xy-zip.md): website Firmware page, `xyf add`, `xyf dev <zip>`, and automatic content switching
- [One Open-XY that loads mods](operating/one-open-xy.md): which entry an update takes, what stays, after a cut
- [Frame log and paces](operating/paces.md): the menu loop's timing (`xyf-host frames`), `scripts/device/paces.py` timing every operation
- [At the device](operating/at-the-device.md): taking control of the device, timing, reports, the dev menu, working with the person at the device
- [Device lease](operating/device-lease.md): holding the OP-XY for a whole session (`xyf_dev.device_session`), the device lock
- [Host C++](operating/host-build.md): the one CMake build of the tests', host tools' and simulator's C++ (`host/`)
- [Development tools](operating/dev-tools.md): mise, uv, pnpm, the private folder (`xyf.local.json`), Docker and the build image, Open-XY upstream
- [xyf logs and xyf settings](operating/xyf-commands.md): what each prints and means
- [The developer package](operating/pypi.md): `xy-forever` on PyPI (`xyf`): what goes in, its check, versions and publishing
- [The TypeScript client on npm](operating/npm.md): `xy-forever` on npm (`clients/ts`): what goes in, its check, publishing on a tag
