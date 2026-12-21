# Two agents at once

Part of [how the maintainer runs development with agents](workflow.md).

The maintainer runs two agents on one machine at the same time. They cannot message each other, so the
branch and the working tree say who has what.

- **One worktree per agent and item**, outside the workspace folder: from the main checkout,
  `git worktree add ../../<workspace>-worktrees/<N> -b <N>-<slug> origin/main`
  ([why outside](../operating/dev-tools.md#a-fresh-worktree)). Two agents never share a working tree. Both
  agents' branches and PRs are under one GitHub account: resume only the item whose worktree you are in; an
  item with a worktree is someone's.
- **Taking turns at the device:** one agent talks to the OP-XY at a time, under the
  [device lease](../operating/device-lease.md). A command started outside the lease gets "no live device
  lease": run it as a line of the lease's script, or take a new lease; never work around it. Coordinate manual
  tools with the holder before opening the device.
