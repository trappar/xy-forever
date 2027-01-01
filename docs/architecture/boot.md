# XY Forever architecture: boot

Part of [XY Forever architecture](../ARCHITECTURE.md).

- [Boot chain and flows](boot/chain.md) covers the processors, boot flows and boot model v3.
- [Memory map](boot/memory.md) covers the module, stack, staging and other reserved windows.
- [Boot convergence](boot/convergence.md) covers the fingerprint, first-start adoption and recovery.
- [The mods of a build tried once](boot/dev-mods.md) covers the set of its own that `xyf dev` gives an Open-XY ZIP.
- [The start of an installed version without a restart](boot/hand-over.md) covers its steps, its fallbacks and the rules between versions.
- [STOP and resume](boot/stop-resume.md) covers STOP in the boot plan and how the next start continues it.
- [Boot writes](boot/writes.md) covers state and the stock boot partition writer.
