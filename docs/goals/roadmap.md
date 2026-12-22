# XY Forever goals: roadmap

Part of [XY Forever goals](../GOALS.md).

The roadmap is the repository's GitHub issues, in milestones (`gh issue list`); current safety lessons are in
[SAFETY.md](../SAFETY.md).

## Biggest unknowns

- **Running 1.2.5 on the 1.2.1 bootloader** works (booted from the library); not exercised in depth.
- **How 1.2.5 installs content packs** isn't investigated yet.
- **Per-firmware content:** older firmware such as 1.1.33 boots but is largely
  broken without its own content.
- **Updating the companion chips from XY Forever** (keyboard/backplane 1.0.8,
  Bluetooth 1.0.2) is untested, and it carries the highest risk.
- **Self-update** is safe against power loss, but it can't fall back from a new version that is valid but broken:
  slot 1 always wins.
- **A one-time storage scan:** the first mount after some changes can take a
  few seconds (4.6 s on a full scan). This needs a look for boot time.
