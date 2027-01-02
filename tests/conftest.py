"""The suite under pytest: tiers, enforced CPU budgets, hard bounds (xyf_bounds.py), what --testmon
cannot see (untraced). The commands and the policy: docs/operating/checks.md.

Tiers, each a marker on a test (the closest marker wins): `gate`, `sim` (the simulator core: each kept
test says why in its docstring) and `sweep` (simulator sweeps too long to share a run: `mise run test-sweeps`);
every other test is `fast`. `mise run test` runs the fast tier (named tests: any tier), `mise run check` and
`mise run test-all` every tier but `sweep`.

Budgets: one test's, and the sum of a tier's tests'. On macOS they are on instructions retired (INSTRUCTIONS), by this
process, the commands a test ran and the simulators it stopped: a busy Mac stretches the CPU time of the same work by
half and more (slower cores, contended caches: the sim tier's 15.5 s read 18-22 s, past what the probe below allows
for). Its instructions grow with how much runs at once: the kernel's work to switch between a simulator's processes.
The sim tier's total is about 5% higher with six workers than with one. What those commands started themselves (a
compiler's own steps, a nested run's commands) counts by its CPU time, scaled as below, at INSTRUCTIONS_PER_S: the kernel keeps no count of it.
Elsewhere (CI's Linux) they are on CPU time (BUDGETS). A test's CPU time sums its setup,
call and teardown: this process (every thread) and the child processes it waited for (a simulator it stopped,
a binary it ran); the host C++ is built before the run (`uv sync`), never in a test. A busy machine stretches wall
time; CPU time grows with the tests running at once, so `-n auto` runs at most WORKERS (auto_workers). Every CPU limit
scales by probe_s() against PROBE_S, at most MAX_SCALE: slower hardware raises them (never below the table); with
xdist, the probe is also run in the controller every PROBE_EVERY_S while the workers run, and the median of those
counts when higher: a busy machine raises the tests' CPU time (other runs, this run's own workers), which a probe on
an idle controller before and after the run misses. XYF_BUDGETS_SCALE=N fixes the scale instead. --testmon's
coverage tracing scales them by TRACING. Going over fails the run, everywhere (CI too), and names the test or tier:
make the test faster, or move it to a slower tier. Wall time is only reported (the run's, against its tiers' wall
figures): the hard bounds (xyf_bounds.py) end a hang. XYF_BUDGETS=off only reports.
"""

import hashlib
import os
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

try:
    import resource
except ImportError:  # Windows: the CPU time of child processes is not counted
    resource = None

import pytest
import xyf_bounds

from xy_forever import bounds, no_device
from xyf_dev import instructions, paths
from xyf_dev.build import container

ROOT = Path(__file__).resolve().parents[1]

no_device.switch_on()  # every test and every process it starts: no real device
os.chdir(ROOT)

# tier: (the CPU seconds of all its tests, one test's CPU seconds, the run's wall seconds: reported only). The
# limits are about 1.3x what -n auto measured on the reference machine (fast 3.8 s, slowest 0.2; gate 77 s, slowest
# 5.5; sim 9.5 s, slowest 0.35; sweep 22 s, slowest 5.2: a class's setup runs once in each worker that takes one
# of its tests), and hold beside a second such run (sim 11 s at most). A fast test's 0.3 s is the tier's definition.
BUDGETS = {
    'fast': (5.0, 0.3, 3.0),
    'gate': (100.0, 7.5, 15.0),
    'sim': (12.5, 1.0, 5.0),  # the simulator core; hard-killed at bounds.SIM_TEST_S
    'sweep': (29.0, 7.0, 15.0),  # each a 3-9 s serial chain of simulator restarts: alone, not in a shared run
}
# macOS: tier: (the instructions of all its tests, one test's). Leave about a quarter of each tier free for
# additions, measured with six workers: one worker reads about 5% less. Allow for a fresh worktree searching
# shared builds. The sim tier reads about 84 G, its costliest test 2.1 G.
INSTRUCTIONS = {
    'fast': (65e9, 2e9),
    'gate': (800e9, 38e9),
    'sim': (130e9, 3.25e9),
    'sweep': (110e9, 36e9),
}
INSTRUCTIONS_PER_S = 6e9  # a CPU second of the sim and gate tiers' tests on the quiet reference machine
COUNTED = instructions.retired(os.getpid()) is not None  # the budgets are on instructions here
if COUNTED:
    instructions.count_commands()
TIERS = tuple(BUDGETS)
PROBE_S = 0.015  # probe_s() on the reference machine (Apple M5 Max): more scales the limits
PROBE_EVERY_S = 0.5  # the controller's probe while xdist workers run the tests (Budgets.sample)
MAX_SCALE = 3.0  # CI's Linux runners probe at about 2x
FAILURES = ROOT / 'build' / 'test-failures.log'  # every run's failures, appended (FailureLog)
TRACING = 2.5  # --testmon: coverage tracing took 1.6x a test's CPU time (median), 2.2x at worst

# The Python that builds the C++, or that a test runs as a subprocess: --testmon sees only what a test executes itself.
UNTRACED = (
    'host/',
    'tests/native/',
    'tests/conftest.py',
    'tests/xyf_bounds.py',
    'scripts/gen/',
    'scripts/dev/xyf_dist.py',
    'xyf_dev/sim_sources.py',
)
# What no change of reruns the suite: the Python testmon sees, documents, and the TypeScript Vitest selects itself.
UNRELATED = ('docs/', 'web/', 'clients/ts/')


def reruns_all(name):
    """Whether a change to the file reruns every test under --testmon. Nearly all of the suite's time is in tests that
    run or read the C++, so which of them a C++ file reaches is not worked out."""
    return name.startswith(UNTRACED) or not (name.startswith(UNRELATED) or name.endswith(('.py', '.md')))


def untraced():
    """A digest of the reruns_all() files. It names testmon's environment: testmon keeps each one's results apart, so a
    test counts as passed only with the files it passed with."""
    listed = subprocess.run(
        ['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard'],
        cwd=ROOT,
        capture_output=True,
        check=True,
    ).stdout
    digest = hashlib.sha256()
    for name in sorted(set(os.fsdecode(listed).split('\0')) - {''}):
        if reruns_all(name) and (ROOT / name).is_file():  # a deleted file is still in the index
            digest.update(os.fsencode(name) + b'\0' + hashlib.sha256((ROOT / name).read_bytes()).digest())
    return digest.hexdigest()


def testmon_on(config):
    return bool(config.getoption('testmon', False) or config.getoption('testmon_forceselect', False))


def verified_build(test):
    """The verified product build of this checkout's sources (paths.verified_build()). Without one, test is
    skipped naming why, or failed when XYF_REQUIRE_BUILD is set (mise run check sets it: its verify step has
    just made one, so a build it cannot use is a bug)."""
    build, why = paths.verified_build()
    if build is None:
        (test.fail if os.environ.get(paths.REQUIRE_BUILD) else test.skipTest)(why)
    return build


def blackfin(test, commands, work):
    """container.blackfin(commands, work), every command passing (the toolchain is in the build image). Without
    Docker or the image the test is skipped naming why, or failed when XYF_REQUIRE_CONTAINER is set (mise run check
    and CI set it)."""
    try:
        results = container.blackfin(commands, work)
    except container.ContainerError as e:
        (test.fail if os.environ.get(paths.REQUIRE_CONTAINER) else test.skipTest)(str(e))
    for command, (status, _, err) in zip(commands, results):
        if status:
            test.fail('%s: exit %d\n%s' % (' '.join(map(str, command)), status, err))
    return results


def tier_of(item):
    """The tier of the closest marker: the test's own, its class's, the base classes' in their order, then the module's.
    (item.iter_markers() has a base class's before the class's own.)"""
    classes = item.cls.__mro__ if getattr(item, 'cls', None) else ()
    marks = [*item.own_markers, *(m for c in classes for m in vars(c).get('pytestmark', ())), *item.iter_markers()]
    return next((m.name for m in marks if m.name in TIERS), 'fast')


def own_temp_folder(config):
    """Every temporary file of a run in one folder of its own, gone at its end: a stopped test's too. A run that was
    killed leaves its folder; the next one deletes it. On a Mac in /private/tmp, not in the user's own temporary folder
    (/var/folders/...): what a file costs there to make, rename or delete grows with the depth of its path, by a fifth."""
    parent = Path('/private/tmp' if sys.platform == 'darwin' else tempfile.gettempdir())
    for left in parent.glob('xyf-run-*-*'):
        try:
            os.kill(int(left.name.split('-')[2]), 0)
        except ProcessLookupError:
            shutil.rmtree(left, ignore_errors=True)
        except PermissionError, ValueError:
            pass
    folder = tempfile.mkdtemp(prefix='xyf-run-%d-' % os.getpid(), dir=parent)
    before, path = os.environ.get('TMPDIR'), os.environ['PATH']

    def end():
        tempfile.tempdir = None
        os.environ.pop('TMPDIR') if before is None else os.environ.update(TMPDIR=before)
        os.environ['PATH'] = path
        shutil.rmtree(folder, ignore_errors=True)

    tempfile.tempdir, os.environ['TMPDIR'] = folder, folder  # the workers and what the tests start inherit it
    if sys.platform == 'darwin':
        plain_git(folder)
    config.add_cleanup(end)


def plain_git(folder):
    """git itself first in PATH, for the tests and what they start: a Mac's /usr/bin/git looks for it at every call, at a
    third of the call's cost."""
    found = subprocess.run(['/usr/bin/xcrun', '-f', 'git'], capture_output=True, text=True).stdout.strip()
    if found and shutil.which('git') == '/usr/bin/git':
        home = Path(folder) / 'git'
        (home / 'bin').mkdir(parents=True)
        (home / 'bin/git').symlink_to(found)
        for rest in 'libexec', 'share':  # git looks for them beside itself
            (home / rest).symlink_to(Path(found).parents[1] / rest)
        os.environ['PATH'] = '%s/bin:%s' % (home, os.environ['PATH'])


def pytest_configure(config):  # a conftest's runs before pytest-timeout's, which reads the setting
    if testmon_on(config) and not hasattr(config, 'workerinput'):
        config.option.environment_expression = untraced()
    if config.getoption('timeout') is None:  # --timeout=N wins
        config.option.timeout = bounds.TEST_S  # past it, HUNG (xyf_bounds.py)
    config.addinivalue_line('markers', 'fast: the fast tier (every test not gate or sim)')
    config.addinivalue_line('markers', 'gate: the gate tier: run by mise run check, not mise run test')
    config.addinivalue_line('markers', 'sim: the simulator core: mise run test-all and CI')
    config.addinivalue_line('markers', 'sweep: a long simulator sweep, in no shared run: mise run test-sweeps')
    config.addinivalue_line('markers', 'toolchain: runs Blackfin tools in the build container (conftest.blackfin)')
    config.pluginmanager.register(xyf_bounds, 'xyf-bounds')
    config.pluginmanager.register(CpuClock(), 'xyf-cpu')
    if not hasattr(config, 'workerinput'):
        own_temp_folder(config)
        config.pluginmanager.register(Budgets(config), 'xyf-budgets')
        if config.rootpath == ROOT:  # not a planted run (test_budgets, test_hang_bounds)
            config.pluginmanager.register(FailureLog(), 'xyf-failures')


@pytest.hookimpl(tryfirst=True)
def pytest_collection_modifyitems(items):
    for item in items:
        tier = tier_of(item)
        item.add_marker(tier)  # before -m filters (it selects by tier)
        item.user_properties.append(('xyf_tier', tier))


WORKERS = 6  # -n auto's most: the budgets are measured at this concurrency (auto_workers)


def auto_workers(cores, load):
    """`-n auto`: the cores not busy with other work (1-minute load), at least 2 and at most WORKERS. A test's CPU
    time grows with the number of tests running beside it (kernel contention: file and process work costs several
    times the system time when many run at once; the slower cores), so a run's CPU time is only comparable at a
    fixed concurrency. Measured on the reference machine (18 cores, every tier but the sweeps, the same tree, load
    6-13): 4 workers gate 67-72 s, sim 8.9-9.6 s, wall 31 s; 6: 78-80, 10.7-11.0, 25 s; 9: 90-91, 13.1-13.2, 22 s;
    14: 100-101, 14.7-14.8, 22 s. More workers than free cores inflate it further."""
    return max(2, min(cores, WORKERS, round(cores - load)))


@pytest.hookimpl(optionalhook=True)
def pytest_xdist_auto_num_workers(config):
    if os.environ.get('PYTEST_XDIST_AUTO_NUM_WORKERS'):
        return None  # an explicit count wins (xdist's own hook reads it)
    try:
        load = os.getloadavg()[0]
    except AttributeError, OSError:
        return None
    return auto_workers(os.process_cpu_count() or 1, load)


@pytest.hookimpl(tryfirst=True)
def pytest_sessionstart(session):
    """Quiet runs (-q, the default): no xdist "bringing up nodes..." lines (twice when not on a terminal)."""
    dsession = session.config.pluginmanager.getplugin('dsession')
    if dsession is not None and session.config.get_verbosity() < 0:
        dsession.trdist.ensure_show_status = lambda: None


@pytest.hookimpl(tryfirst=True)
def pytest_report_teststatus(report, config):
    """A passing subtest counts in the summary, without a progress mark of its own unless verbose (-v)."""
    if hasattr(report, 'context') and report.passed and config.get_verbosity() < 1:
        return 'subtests passed', '', ''
    return None


@pytest.hookimpl(trylast=True)
def pytest_runtest_teardown(item):
    """A host command run in-process with --sim (xyf_host.run) leaves device_client.SIM naming its simulator, gone
    after the test: a later test in the same worker would pause on that dead address instead of sleeping."""
    client = sys.modules.get('xy_forever.device_client')
    if client is not None:
        client.SIM = os.environ.get('XYF_SIM') or None


def cpu_s():
    """CPU seconds of this process (every thread) and of the child processes it has waited for."""
    children = resource.getrusage(resource.RUSAGE_CHILDREN) if resource else None
    return time.process_time() + (children.ru_utime + children.ru_stime if children else 0.0)


def work():
    """(instructions, CPU seconds) so far: where instructions are counted, those of this process, of the commands it
    waited for (instructions.COMMANDS) and of the simulators it stopped (sim.WORK), and the CPU time of what those
    commands started themselves; else 0 and cpu_s()."""
    if not COUNTED:
        return 0, cpu_s()
    sims = getattr(sys.modules.get('xyf_dev.sim'), 'WORK', {'instructions': 0, 'cpu_s': 0.0})
    children = resource.getrusage(resource.RUSAGE_CHILDREN)
    commands = instructions.COMMANDS
    other = children.ru_utime + children.ru_stime - sims['cpu_s'] - commands['cpu_s']
    return instructions.retired(os.getpid()) + sims['instructions'] + commands['instructions'], other


def probe_once():
    """CPU seconds of a fixed workload (Python and hashing, as the fast tests mix them), on this thread: PROBE_S on
    the reference machine, more on slower hardware or slower cores. CPU time, as the budgets: a wall-time probe read
    a busy machine's queueing as up to 9x."""
    start, total = time.thread_time(), 0
    for i in range(50_000):
        digest = hashlib.sha256(struct.pack('<II', i, total & 0xFFFFFFFF)).digest()
        total += sum(digest[:8]) + len({i: digest})
    return time.thread_time() - start


def probe_s():
    """The least of three probe_once(): the hardware's speed, before and after the run."""
    return min(probe_once() for _ in range(3))


class CpuClock:
    """Worker side (or the only process): each phase's work(), in its report's user_properties."""

    @pytest.hookimpl(wrapper=True)
    def pytest_runtest_setup(self, item):
        return (yield from self.timed())

    @pytest.hookimpl(wrapper=True)
    def pytest_runtest_call(self, item):
        return (yield from self.timed())

    @pytest.hookimpl(wrapper=True)
    def pytest_runtest_teardown(self, item):
        return (yield from self.timed())

    def timed(self):
        start = work()
        try:
            return (yield)
        finally:
            self.phase = [after - before for before, after in zip(start, work())]

    @pytest.hookimpl(wrapper=True)
    def pytest_runtest_makereport(self, item, call):
        report = yield
        report.user_properties.append(('xyf_work', self.phase))
        return report


class Budgets:
    """Controller side: sums each test's phases (less compiles) and checks the tests and tiers at the end."""

    def __init__(self, config):
        self.mode = os.environ.get('XYF_BUDGETS', 'on')
        if self.mode not in ('on', 'off'):
            raise pytest.UsageError('XYF_BUDGETS=%s: on (the default) or off' % self.mode)
        self.fixed = float(os.environ['XYF_BUDGETS_SCALE']) if os.environ.get('XYF_BUDGETS_SCALE') else None
        self.tracing = TRACING if testmon_on(config) else 1.0
        self.probe = probe_s()  # before the workers start, and again after they end
        self.during, self.done = [], threading.Event()  # probes while xdist workers run the tests (sample)
        self.start, self.tests, self.lines, self.failed = time.monotonic(), {}, [], False

    def pytest_sessionstart(self, session):
        """With xdist the controller only collects reports: a thread there probes the machine as the tests find it.
        Never in a run without workers, where its CPU time would count in the tests' (cpu_s)."""
        if session.config.pluginmanager.getplugin('dsession') is not None and not self.fixed:
            threading.Thread(target=self.sample, name='xyf-probe', daemon=True).start()

    def sample(self):
        while not self.done.wait(PROBE_EVERY_S):
            self.during.append(probe_once())

    def pytest_runtest_logreport(self, report):
        if hasattr(report, 'context'):  # a subtest's report: its time is in its test's call phase
            return
        props = dict(report.user_properties)
        entry = self.tests.setdefault(report.nodeid, [props.get('xyf_tier', 'fast'), 0, 0.0])
        counted, cpu = props.get('xyf_work', (0, report.duration))
        entry[1] += counted
        entry[2] += cpu

    def pytest_sessionfinish(self, session):
        wall = time.monotonic() - self.start
        self.done.set()
        self.probe = max(self.probe, probe_s(), statistics.median(self.during) if self.during else 0.0)
        busy = self.fixed or min(MAX_SCALE, max(1.0, self.probe / PROBE_S))
        scale = busy * self.tracing
        if COUNTED:  # in 1e9 instructions; other commands' CPU time at the machine's speed now
            table, limits, unit = INSTRUCTIONS, self.tracing / 1e9, 'G instructions'
        else:
            table, limits, unit = BUDGETS, scale, 's of CPU'
        tiers = {}
        for nodeid, (tier, counted, cpu) in sorted(self.tests.items()):
            used = (counted + cpu / busy * INSTRUCTIONS_PER_S) / 1e9 if COUNTED else cpu
            tiers.setdefault(tier, []).append((used, nodeid))
            limit = table[tier][1] * limits
            if used > limit:
                self.over("%s took %.2f %s: over the %s tier's %.2f a test" % (nodeid, used, unit, tier, limit))
        shown = []
        for tier in (t for t in TIERS if t in tiers):
            total, (slowest, _) = sum(c for c, _ in tiers[tier]), max(tiers[tier])
            limit = table[tier][0] * limits
            if total > limit:
                self.over('the %s tier took %.1f %s: over its %.1f' % (tier, total, unit, limit))
            shown.append(
                '%s %.1f of %.0f (most in a test %.2f of %.2f)' % (tier, total, limit, slowest, table[tier][1] * limits)
            )
        if shown:
            self.lines.append('budgets, %s (CPU x%.2f): ' % (unit, scale) + '; '.join(shown))
            figure = sum(BUDGETS[t][2] for t in tiers) * scale
            if wall > figure:  # reported, never failed: a busy machine stretches wall time
                self.lines.append("wall time (reported only): %.1f s, over the tiers' %.1f s" % (wall, figure))
        if self.failed and session.exitstatus == 0:
            session.exitstatus = pytest.ExitCode.TESTS_FAILED

    def over(self, line):
        """Over a budget: fails the run unless XYF_BUDGETS=off."""
        self.failed |= self.mode == 'on'
        self.lines.append(('BUDGET: ' if self.mode == 'on' else 'budget (not enforced): ') + line)

    def pytest_terminal_summary(self, terminalreporter):
        for line in self.lines:
            terminalreporter.write_line(line, red=line.startswith('BUDGET'))


class FailureLog:
    """Controller side: every failure (a test, a subtest, a crashed worker, a budget) is appended, with its
    output, to FAILURES, so an intermittent one names its test after the terminal is gone."""

    def __init__(self):
        self.lines = []

    def pytest_runtest_logreport(self, report):
        if report.failed:
            context = getattr(report, 'context', None)  # a subtest's: its message or parameters
            sub = context and (context.msg or context.kwargs)
            name = report.nodeid + (' [subtest %s]' % (sub,) if context else '')
            self.lines.append('FAILED %s (%s)\n%s\n' % (name, report.when, report.longreprtext))

    def pytest_terminal_summary(self, terminalreporter, config):
        budgets = config.pluginmanager.get_plugin('xyf-budgets')
        self.lines += [line + '\n' for line in budgets.lines if line.startswith('BUDGET')]
        if self.lines:
            FAILURES.parent.mkdir(parents=True, exist_ok=True)
            with open(FAILURES, 'a') as f:
                f.write(
                    '== %s: pytest %s\n' % (time.strftime('%Y-%m-%d %H:%M:%S'), ' '.join(config.invocation_params.args))
                )
                f.writelines(self.lines)
            terminalreporter.write_line('failures logged: %s' % FAILURES.relative_to(ROOT), red=True)
