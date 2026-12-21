# Operating the device

How to build, install and test XY Forever on the developer's OP-XY, and how to work
with the developer at the device. The rules in [SAFETY.md](SAFETY.md) are binding for everything here.

## Contents

- [First device install](operating/first-install.md): stock files off the OP-XY, host access for this device, the first install through the dev menu, the first device pass
- [Build, verify, install](operating/build-install.md): build, verify and install XY Forever, every build
- [Checks](operating/checks.md): tests, tiers, budgets, the PR gate (`mise run check`), the firmware cache, no real device in tests
- [CI](operating/ci.md): the GitHub Actions workflows, what runs when, the one required check, publishing environments
- [Device pass and mod boot](operating/device-pass.md): `scripts/device_pass.py` and `scripts/mod_boot.py`: stages, flags, NEED/exit 3, recovery
- [Host tool](operating/host-tool.md): `uv run xyf-host` and its file commands
- [Automatic menu restart](operating/menu-restart.md) with `xyf menu` or `xyf dev` on macOS and Windows
- [Importing Open-XY builder ZIPs](operating/open-xy-zip.md): website Firmware page, `xyf add`, `xyf dev <zip>`, and automatic content switching
- [Frame log and paces](operating/paces.md): the menu loop's timing (`xyf-host frames`), `scripts/paces.py` timing every operation
- [At the device](operating/at-the-device.md): taking control of the device, timing, reports, the dev menu, working with the developer at the device
- [Two agents at once](operating/two-agents.md): two agents on one machine: worktrees, the device lock
- [Host C++](operating/host-build.md): the one CMake build of the tests', host tools' and simulator's C++ (`hosttest/`)
- [Development tools](operating/dev-tools.md): mise, uv, pnpm, the private folder (`xyf.local.json`), Docker and the build image, Open-XY upstream
- [Mod package tools](mods-dev/packages.md) and [`mods dev`](mods-dev/try.md): building mods on the device (mods are off for launch, #393)
- [xyf logs and xyf settings](operating/xyf-commands.md): what each prints and means
- [The developer package](operating/pypi.md): `xy-forever` on PyPI (`xyf`): what goes in, its check, versions and publishing
- [The TypeScript client on npm](operating/npm.md): `xy-forever` on npm (`clients/ts`): what goes in, its check, publishing on a tag
