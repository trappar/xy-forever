# Host C++

All host C++ is one CMake build, `host/` (scikit-build-core, ninja); `uv sync` builds it in `build/hosttest` and
rebuilds only what an edit touched (`uv run` syncs first; `host/pyproject.toml` lists the files that count).
Objects go through ccache (`mise.toml`; `host/ccache.cmake`), so a fresh worktree or a simulator variant compiles
only what no other build has.

- **The extension:** one nanobind module, `xyf_hosttest.module(NAME)`, a submodule per `host/bind/NAME.cpp`.
- **The doctest binary:** the C++ unit tests in `tests/native/`, sanitized, run as one gate-tier test by
  `tests/test_doctest.py`.
- **Programs** (`xyf_program` in `host/CMakeLists.txt`, found by `xyf_hosttest.program(NAME)`): what one shared
  build cannot serve. A library each test loads from its own copy (fresh static state), a define's variants
  (`__bfin__`), sanitized programs (`FORK_EACH`: one sanitizer start for many
  runs, `tests/fork_each.py`), the host tools (tfw_extract; `XYF_SANITIZE=1` picks their
  sanitized builds) and the simulator's test variants (`xyf_dev/sim.py` `VARIANTS`).
- **Generated sources** (`host/sim/generate.py`): the simulator's source lists, its defines per variant and its
  trace fixture; each written only when its content changes. The device sources compile in place.
- **Another simulator variant** (`--version`, `--crash-trigger`) is built on first use by CMake into `build/sim/`
  (`host/sim/`), incrementally, one folder per variant.

`test-changed` selects a test again when the C++ it used changed: a module, doctest file or program reports its
sources to `tests/xyf_select.py`, which follows their includes.
