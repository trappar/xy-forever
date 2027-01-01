// The Install page's live checklist (../pages/install.tsx shows it): one page with every step, ticked off when the
// page sees it happen or the owner says so. The owner's presses are those of Open-XY's builder flow (builder/wizard.mjs,
// https://github.com/etcetc000/open-xy, MIT, see ../vendor/open-xy/LICENSE). The steps:
//   1. Switch on the dev menu: a new OP-XY's te-boot list has no "3. dev menu". Over Web MIDI te-boot's identity is
//      checked (a 1.2.5 bootloader or unknown firmware is refused, nothing changed) and the dev menu switched on (never
//      off); te-boot answers nothing, so the owner redraws the list (8, then 8) and says "3. dev menu" is there. Who
//      sees it already goes straight on, with no MIDI at all.
//   2. Copy XY Forever: file transfer from that list (3, then 2 on a Mac or 3 on Windows, taken from the browser's
//      platform), then the copy (Mac: the page verifies the stock os.ldr and the free storage over WebUSB, copies our
//      os.ldr and reads it back) or a download and a drag in Explorer (Windows; the owner says so).
//   3. Write it: 2 leaves file transfer (on a Mac WebUSB's disconnect event ticks it), 5 writes. The page sees nothing
//      of the write: the owner says that "firmware written ok!" shows, or that it is stuck (TE Boot can freeze in it
//      after file transfer): then once more from TE Boot's start, without file transfer.
//   4. Switch the OP-XY off and on, and connect: XY Forever answers, from the owner's click in the browser's chooser, or
//      by itself with a grant.
//   5. XY Forever sets itself up: its first start runs the setup in its menu (finish.ts), followed over
//      job.status. Meanwhile the owner can choose OP-XY 1.2.6 (newer-os.ts); a setup that ends first waits here for the
//      file, or for its skip.
//   6. Learn XY Forever: the browser tutorial (../tutorial/lesson.ts), once, and OP-XY 1.2.6 is added behind it. The OP-XY
//      is asked for its tutorial from the setup on: without that, it shows the address of the tutorial's page. An OP-XY
//      that goes away is waited for: the step lasts until the tutorial is over or skipped, and the file added. A release
//      without the tutorial has no step 6: the file is added at the end of step 5.
//      Then the page hands the connection to the app (the "installed" dialog, then Manage's Device page) while the OP-XY
//      stays in its menu.
// XY Forever answering ends 3 and 4 at once, whichever the owner was at.
// The page looks for XY Forever (a port this browser was given before, never the chooser unasked) on load, when a port
// appears and every few seconds once the copy is done (or while looks fail: an unexpected error shows after FAIL_MS);
// never while a te-boot check or the MTP copy runs (it looks once that ends). Found before anything was copied, XY Forever was already there: Manage's Device page. "Connect"
// (the chooser, from a click) shows only when this computer has no grant. What the page knows is kept in sessionStorage
// for a reload; the release chosen (Stable or Canary) stays fixed once the copy is done, so a newer deploy never changes
// the image mid-install.
import { followTutorial, isXyfError, tutorialSupported } from 'xy-forever';
import type { Client, FileSender } from 'xy-forever';
import { create } from 'zustand';
import type { Computer, Verdict } from '@/install/checks.ts';
import { installState, otherImage } from '@/install/finish.ts';
import type { Setup } from '@/install/finish.ts';
import { BUSY, InstallStop, TeBoot, copyOverMtp } from '@/install/installer.ts';
import type { MidiAccess } from '@/install/installer.ts';
import { newerOs } from '@/install/newer-os.ts';
import type { NewerOs } from '@/install/newer-os.ts';
import { channelOf, fetchAhead, pinned, releaseImage, siteCanary, teaches, validPin } from '@/install/release.ts';
import type { Channel, ReleasePin } from '@/install/release.ts';
import { downloadBlob } from '@/lib/download.ts';
import { SETUP_MS, barFraction } from '@/lib/job-bar.ts';
import { AFTER_PORT_MS, INSTALL_KEPT } from '@/link/connection.ts';
import { ASK_MS, GONE_MS, OVER, lessonFlow, pacer } from '@/tutorial/lesson.ts';
import type { LessonView } from '@/tutorial/lesson.ts';

/** A connection to XY Forever; close releases it (a no-op for the app's own). */
export interface Lease {
  readonly client: Client;
  close(): Promise<void>;
}

/** WebUSB as the page uses it: the chooser (copyOverMtp) and the disconnect event. */
type Usb = { addEventListener?: (type: string, listener: () => void) => void } | null;

export interface InstallDeps {
  /** navigator.requestMIDIAccess, or null without Web MIDI. */
  readonly midi: MidiAccess | null;
  /** navigator.usb, or null without WebUSB (a Mac then copies by hand, as Windows does). */
  readonly usb: unknown;
  /** The computer, from the browser's platform. */
  readonly computer: Computer;
  /** Web Serial (or the simulator) is available. */
  readonly serial: boolean;
  /** XY Forever over Web Serial on a click: this app's connection when it holds one, else a granted port or the
   * chooser (or the simulator). */
  readonly connect: () => Promise<Lease>;
  /** XY Forever is installed: the app takes the connection (kept open; null: the OP-XY is gone) and switches to Manage.
   * installed: the owner was installing (false: XY Forever was already there); practiced: and did the tutorial. */
  readonly handoff: (
    lease: Lease | null,
    installed: boolean,
    tutorial?: Pick<LessonView, 'skipped' | 'reopened'>,
  ) => void;
  /** XY Forever on a port already granted (never the chooser), or null when none answers. */
  readonly find?: () => Promise<Lease | null>;
  /** Whether this computer has a serial grant for the OP-XY (the simulator: always). */
  readonly granted?: () => Promise<boolean>;
  /** Another tab or app has the OP-XY's port: the page says so and looks until that ends. */
  readonly inUse?: () => boolean;
  /** Calls back when a serial port appears (Web Serial's connect event). */
  readonly onPort?: (listener: () => void) => void;
  /** The stable release (default: the pin), and the site's canary, if any (default: siteCanary). */
  readonly release?: ReleasePin | null;
  readonly canary?: () => Promise<ReleasePin | null>;
  /** A faster way for the OP-XY 1.2.6 file than serial, when this browser may use one (never asks). */
  readonly sender?: () => Promise<FileSender | undefined>;
}

/** 1 the dev menu, 2 copy, 3 write, 4 off, on and connect, 5 the setup, 6 the tutorial. */
export type StepNumber = 1 | 2 | 3 | 4 | 5 | 6;

/** Something the owner must deal with, shown in its step. verdict: a refusal's kind (official links for update and
 * reinstall); final: nothing to retry here. */
interface Problem {
  readonly group: StepNumber;
  readonly title: string;
  readonly detail: string;
  readonly kind?: Verdict['kind'];
  readonly final?: boolean;
}

/** Work the page does, with its bar (fraction null: no measure; undefined: the owner's turn, no bar). */
export interface Work {
  readonly label: string;
  readonly fraction: number | null | undefined;
}

/** The first start's setup as the page follows it. */
export interface SetupView {
  readonly label: string;
  readonly fraction: number | null;
  readonly note: string;
}

export interface View {
  readonly computer: Computer;
  /** A Mac with WebUSB: the page copies os.ldr itself. */
  readonly sendsDirectly: boolean;
  readonly release: ReleasePin | null;
  readonly canary: ReleasePin | null;
  readonly copied: boolean;
  readonly downloaded: boolean;
  readonly leftTransfer: boolean;
  /** The owner says: "firmware written ok!" shows. */
  readonly written: boolean;
  /** Writing again: the OP-XY is no longer in file transfer, so the write starts from TE Boot. */
  readonly rewrite: boolean;
  /** TE Boot froze in the write: once more from its start, without file transfer. */
  readonly stuck: boolean;
  /** XY Forever answered after the copy: written and started. */
  readonly found: boolean;
  readonly setup: SetupView | null;
  /** The setup is over. */
  readonly setUp: boolean;
  /** OP-XY 1.2.6 as far as the owner still has to do with it, else null. */
  readonly newer: NewerOs | null;
  /** It is being added, or the page does not know yet: the OP-XY stays on. */
  readonly adds: boolean;
  /** The release has a tutorial: the list has step 6. */
  readonly teaches: boolean;
  /** Step 6's tutorial; over (done or skipped) while OP-XY 1.2.6 is still to add. */
  readonly tutorial: LessonView;
  /** The step the owner is at; 7: every step done (the page shows it once XY Forever is installed and handed over). */
  readonly current: StepNumber | 7;
  readonly work: Work | null;
  /** "3. dev menu" in te-boot's list: null (not known), checking (te-boot over MIDI), enabled (switched on: redraw the
   * list now), seen (the owner says it is there). */
  readonly devMenu: null | 'checking' | 'enabled' | 'seen';
  /** Copying again: the OP-XY is no longer at te-boot's list, so opening file transfer starts by going back there. */
  readonly leftList: boolean;
  readonly problem: Problem | null;
  /** This computer has a serial grant: XY Forever is found without a click. */
  readonly granted: boolean;
  readonly busy: boolean;
}

/** How often the page looks for XY Forever once the copy is done; how often it reads a running setup; how long a
 * setup that has not started is waited for. */
const LOOK_MS = 3000;
export const POLL_MS = 700,
  WAIT_START_MS = 60_000;
/** How often the page asks about the tutorial before step 6 shows, and again about what else is open after it; how often it
 * looks for an OP-XY that went away in that step. */
export const TUTORIAL_MS = 1000;
/** How long looks may fail in a way the page does not expect (not a refusal, not "nothing found") before it shows the
 * error; it keeps looking meanwhile and after. */
export const FAIL_MS = 20_000;
/** The link dropped during the setup: switched off, or the cable. */
const DROPPED =
  'Your OP-XY disconnected. Switch it on again: the setup goes on by itself. It may check its storage first, which can take a while.';

export type InstallFlow = ReturnType<typeof installFlow>;

export function installFlow(deps: InstallDeps) {
  const stable = deps.release === undefined ? pinned() : deps.release;
  const computer = deps.computer;
  const sendsDirectly = computer === 'mac' && deps.usb !== null;
  /** The page is on screen: it looks for XY Forever only then. */
  let shown = false;
  const kept = ((): Record<string, unknown> => {
    try {
      return JSON.parse(sessionStorage.getItem(INSTALL_KEPT) ?? '{}');
    } catch {
      return {};
    }
  })();
  let release: ReleasePin | null = (stable && validPin(kept['release'])) || stable;
  let canary: ReleasePin | null = null;
  let chose = kept['chose'] === true;
  let copied = kept['copied'] === true,
    downloaded = kept['downloaded'] === true,
    leftTransfer = kept['leftTransfer'] === true,
    written = kept['written'] === true,
    rewrite = kept['rewrite'] === true,
    stuck = kept['stuck'] === true,
    found = false,
    setUp = false,
    handed = false;
  /** Step 6 of this install: now, or over (as the whole install: never waited for again); null: not yet. */
  let lesson: 'now' | 'over' | null = kept['lesson'] === 'now' || kept['lesson'] === 'over' ? kept['lesson'] : null;
  const course = lessonFlow({ kept: kept['at'], reopens: false });
  course.view.subscribe((now, before) => {
    if (now.step !== before.step) save();
    render();
  });
  const courseOver = (): boolean => course.view.getState().step === OVER;
  const newer = newerOs(
    () => {
      if (newer.is('over')) save();
      render();
    },
    async () => deps.sender?.(),
    kept['newer'] === 'over',
  );
  const pace = pacer();
  /** Since when no OP-XY is found after the setup. */
  let silentSince: number | null = null;
  let setup: SetupView | null = null;
  let setupBar = 0; // the setup's whole bar so far
  let work: Work | null = null;
  // kept over a reload, which leaves the OP-XY where it was; a check it cut short starts again
  let devMenu: View['devMenu'] = kept['devMenu'] === 'enabled' || kept['devMenu'] === 'seen' ? kept['devMenu'] : null;
  let leftList = kept['leftList'] === true;
  let problem: Problem | null = null;
  let granted = false;
  let busy = false;
  /** Since when every look failed unexpectedly (null: the last one did not), and the problem shown for it. */
  let failingSince: number | null = null,
    failure: Problem | null = null;
  /** A look in progress (the probe, then following the setup); the probe alone; a look asked for while busy. */
  let detecting: Promise<void> | null = null,
    probing: Promise<unknown> | null = null,
    later = false;
  const teBoot = deps.midi ? new TeBoot(deps.midi) : null;

  const current = (): StepNumber => {
    if (lesson === 'now') return 6;
    if (found || setup) return 5;
    if (copied) return written ? 4 : 3;
    return devMenu === 'seen' ? 2 : 1;
  };
  function snapshot(): View {
    return {
      computer,
      sendsDirectly,
      release,
      canary,
      copied,
      downloaded,
      leftTransfer,
      written,
      rewrite,
      stuck,
      found,
      setup,
      setUp,
      newer: newer.view(),
      adds: newer.adds(),
      teaches: teaches(release) || lesson === 'now',
      tutorial: course.view.getState(),
      current: current(),
      work,
      devMenu,
      leftList,
      problem,
      granted,
      busy,
    };
  }
  const view = create<View>(() => snapshot());
  const render = (): void => view.setState(snapshot());
  function save(): void {
    try {
      sessionStorage.setItem(
        INSTALL_KEPT,
        JSON.stringify({
          copied,
          leftTransfer,
          written,
          rewrite,
          stuck,
          downloaded,
          release,
          chose,
          devMenu,
          leftList,
          lesson,
          at: course.view.getState().step,
          newer: newer.is('over') ? 'over' : null,
        }),
      );
    } catch {
      /* private mode: kept in this page only */
    }
  }
  const stop = (verdict: Verdict, group: StepNumber): void => {
    problem = {
      group,
      title: verdict.title,
      detail: verdict.detail,
      kind: verdict.kind,
      final: verdict.kind !== 'space',
    };
    render();
  };

  /** Whether this computer has a grant: XY Forever is then found without a click. */
  function checkGrant(): void {
    void deps.granted?.().then((yes) => {
      if (yes !== granted) {
        granted = yes;
        render();
      }
    });
  }

  /**
   * Looks for XY Forever on a granted port (never the chooser); when it answers, follows its setup. While a te-boot
   * check or the MTP copy runs it waits for it.
   */
  function detect(): Promise<void> {
    if (!deps.find || !release || !shown || handed) return detecting ?? Promise.resolve();
    if (busy) {
      later = true;
      return detecting ?? Promise.resolve();
    }
    return (detecting ??= (async () => {
      try {
        const lease = await (probing = deps.find!().finally(() => {
          probing = null;
        }));
        if (lease) await follow(lease);
        else if (setUp || lesson === 'now') silent();
        failingSince = null;
        if (failure && problem === failure) {
          problem = null;
          render();
        }
        failure = null;
      } catch (e) {
        if (e instanceof InstallStop) {
          if (shown) stop(e.verdict, 5);
        } else if (setUp || lesson === 'now') silent();
        else failed(e);
      } finally {
        detecting = null;
      }
    })());
  }
  /** A look failed unexpectedly: looked at again every LOOK_MS, shown once it has failed for FAIL_MS. */
  function failed(e: unknown): void {
    failingSince ??= Date.now();
    if (!shown || Date.now() - failingSince < FAIL_MS) return;
    const message = e instanceof Error ? e.message : String(e);
    problem = failure = {
      group: 5,
      title: "This page can't read your OP-XY",
      detail: `${message.replace(/\.$/, '')}. Switch your OP-XY off and on, then reload this page; if it happens again, report it on GitHub.`,
    };
    render();
  }
  /** All over: the "installed" dialog, with the connection if there is one still. */
  function done(lease: Lease | null): void {
    lesson = 'over';
    setUp = false;
    handed = true;
    save();
    render();
    deps.handoff(lease, true, course.view.getState());
  }
  /** No OP-XY after the setup (after a reload at step 6, too): the tutorial waits for it, in its step, unless the owner
   * skips it. After GONE_MS OP-XY 1.2.6 is asked for, or can't be added. */
  function silent(): void {
    if (!shown || handed) return;
    silentSince ??= Date.now();
    course.lost();
    if (!lesson && !teaches(release)) course.none();
    if (!courseOver() && Date.now() - silentSince < GONE_MS) return;
    newer.gone();
    if (courseOver() && !newer.open()) return done(null);
    if (!courseOver() && !newer.is('ask')) learn();
    render();
  }
  /** Step 6 shows from now on. */
  function learn(): void {
    if (lesson) return;
    lesson = 'now';
    save();
  }
  /**
   * The setup of this install ended: OP-XY 1.2.6 is sent and unpacked once its file is chosen, and step 6 lasts until the
   * tutorial is over. Returns once both are, the OP-XY is gone, or the page was left (it comes back to the step).
   */
  async function finish(client: Client): Promise<void> {
    silentSince = null;
    found = setUp = true;
    setup = null;
    problem = null;
    render();
    let checked = false; // whether the OP-XY has OP-XY 1.2.6 is known
    const left = new AbortController();
    let adding: Promise<void> | null = null;
    try {
      while (shown) {
        if (!checked)
          checked = await newer.check(client, false).catch((e: unknown) => {
            if (client.connected) throw e;
            return false;
          });
        if (checked && newer.is('ready') && !adding)
          adding = newer.add(client, left.signal).finally(() => {
            adding = null;
            pace.wake();
          });
        if (!tutorialSupported(client)) course.none();
        else if (!course.told()) await course.ask(client);
        if (!client.connected) return course.lost();
        if (!courseOver() && checked && !newer.is('ask')) learn();
        render();
        if (course.done() && checked && !newer.open()) return;
        await pace.pause(lesson === 'now' && !courseOver() ? ASK_MS : TUTORIAL_MS);
      }
    } finally {
      left.abort();
      await adding;
    }
  }
  /** The owner's answer after the setup: acted on now; without a connection, one look for it first. */
  function answered(): void {
    render();
    pace.wake();
    if (!detecting && (setUp || lesson === 'now')) void detect();
  }
  /** What the owner chooses in step 6. */
  const choice = (act: () => void) => (): void => {
    if (lesson !== 'now') return;
    act();
    answered();
  };

  deps.onPort?.(() => {
    checkGrant();
    for (const ms of AFTER_PORT_MS) setTimeout(() => void detect(), ms);
  });
  setInterval(() => {
    if ((copied || setUp || lesson === 'now' || failingSince !== null || deps.inUse?.()) && !handed) void detect();
  }, LOOK_MS);
  setInterval(() => lesson === 'now' && !handed && void detect(), TUTORIAL_MS);

  /** The setup as the page shows it: one bar for all its steps, which never goes back. An older XY Forever's setup has
   * other steps: each its own bar. */
  function setupView(state: Setup): SetupView {
    if (state.kind === 'onboarding') {
      const { step, steps, label, done, total } = state;
      let fraction = total > 0 ? done / total : null;
      if (steps === SETUP_MS.length)
        fraction = setupBar = Math.max(setupBar, barFraction(SETUP_MS, step - 1, done, total));
      return { label, fraction, note: '' };
    }
    const label = state.kind !== 'waiting' ? 'Adding firmware to the library' : 'About to add firmware to the library';
    const fraction = state.kind === 'adopting' && state.total > 0 ? state.done / state.total : null;
    return { label, fraction, note: '' };
  }

  /**
   * XY Forever answered: installed hands the lease to the app; refused shows the device's reason; while it sets up
   * (or is about to), shows each step and asks again until it ends. Switched off or unplugged
   * meanwhile: says so, and the looks go on.
   */
  async function follow(lease: Lease): Promise<void> {
    let kept = false;
    let waitingSince = Date.now();
    try {
      if (lease.client.info.outdated) {
        // older than this site: it answers nothing but its update, which Manage's Device page offers
        if (!shown) return;
        kept = handed = true;
        deps.handoff(lease, false);
        return;
      }
      for (;;) {
        let state: Setup;
        try {
          state = await installState(lease.client, release!);
        } catch (e) {
          if (setup && !lease.client.connected) {
            setup = { ...setup, note: DROPPED };
            render();
            return;
          }
          throw e;
        }
        if (!shown) return;
        // at step 6 the setup is over: after a reload, a job that runs unpacks OP-XY 1.2.6
        const unpacks = lesson === 'now' && (state.kind === 'onboarding' || state.kind === 'busy');
        if (state.kind === 'installed' || unpacks) {
          const here = copied || found || setup !== null || lesson === 'now';
          if (here && lesson !== 'over') {
            await finish(lease.client);
            // gone before the tutorial was over, or OP-XY 1.2.6 known or added: the looks go on
            if (newer.open() || !courseOver()) return;
          }
          if (!shown) return;
          kept = lease.client.connected;
          if (here) return done(kept ? lease : null);
          handed = true;
          deps.handoff(lease, false);
          return;
        }
        if (state.kind === 'refused') {
          stop(state.verdict, 5);
          return;
        }
        // some job, and no setup of this install under way: whose it is shows once it ends, or says so
        if (state.kind === 'busy' && (!(copied || found) || setUp || lesson !== null)) {
          await new Promise((resolve) => setTimeout(resolve, POLL_MS));
          if (!lease.client.connected) return;
          continue;
        }
        found = true;
        if (problem?.group !== 5) problem = null;
        if (state.kind !== 'waiting') waitingSince = Date.now(); // it runs, or did until just now
        if (state.kind === 'waiting' && Date.now() - waitingSince > WAIT_START_MS) {
          if (state.other) stop(otherImage(lease.client.info.image, release!), 5);
          else
            problem = {
              group: 5,
              title: 'The setup has not started',
              detail: 'XY Forever runs, but has not started adding OS 1.2.1. Switch your OP-XY off and on.',
            };
          render();
          return;
        }
        setup = setupView(state);
        render();
        // its tutorial opens as the setup ends: with a page there already, it never shows the page's address
        if (tutorialSupported(lease.client)) await followTutorial(lease.client, { timeoutMs: 1000 }).catch(() => {});
        await newer.check(lease.client, true);
        await new Promise((resolve) => setTimeout(resolve, POLL_MS));
        if (!lease.client.connected) {
          setup = { ...setup, note: DROPPED };
          render();
          return;
        }
      }
    } finally {
      if (!kept) await lease.close().catch(() => {});
    }
  }

  const setWork = (next: Work | null): void => {
    work = next;
    render();
  };

  async function act(task: () => Promise<void>): Promise<void> {
    if (busy) return;
    busy = true;
    problem = null;
    render();
    try {
      await probing?.catch(() => {}); // a probe under way ends first: none beside te-boot or MTP
      await task();
    } catch (e) {
      if (e instanceof InstallStop) stop(e.verdict, current());
      else {
        const message = e instanceof Error ? e.message : String(e);
        problem =
          e instanceof DOMException && e.name === 'NotFoundError'
            ? {
                group: 2,
                title: 'No OP-XY in file transfer yet',
                detail:
                  'Press track button 3, then track button 2, until your OP-XY shows "mtp mode active". Then try again.',
              }
            : message === BUSY
              ? { group: 2, title: 'Another app is using your OP-XY', detail: `${message} Nothing was copied.` }
              : { group: current(), title: 'That did not work', detail: message };
      }
    } finally {
      busy = false;
      setWork(null);
      if (devMenu === 'checking') devMenu = null;
      render();
      if (later) {
        later = false;
        void detect();
      }
    }
  }
  const defaultRelease = (offered: ReleasePin | null = canary): ReleasePin | null =>
    offered && channelOf(offered) === 'preview' ? offered : stable;

  /** The channel, until the copy is done: from there on the chosen release is fixed. */
  function choose(channel: Channel): void {
    if (busy || copied || !stable) return;
    chose = true;
    const next = channel !== 'stable' && canary ? canary : stable;
    if (release && next.sha256 === release.sha256 && channelOf(next) === channelOf(release)) {
      save();
      return;
    }
    release = next;
    save();
    render();
  }
  /** The site's canary read: release is then the one offered. */
  const offers =
    stable &&
    (deps.canary ?? siteCanary)().then((offered) => {
      canary = offered;
      if (!copied) {
        if (offered && channelOf(offered) === 'preview' && !chose) {
          release = offered;
        } else if (release && ![stable.sha256, offered?.sha256].includes(release.sha256)) {
          // before the copy, a kept release the site no longer offers goes back to the default build
          release = defaultRelease(offered);
          save();
        }
      }
      render();
    });
  /** While the owner opens file transfer: the image, unless XY Forever answered or this browser cannot install. */
  async function getAhead(): Promise<void> {
    await Promise.all([detect(), offers]);
    if (release && deps.serial && shown && current() < 3 && !handed) fetchAhead(release);
  }

  /** The Mac copy over WebUSB: checks, copy, read-back; then leaving file transfer ticks on WebUSB's disconnect. */
  async function send(): Promise<void> {
    setWork({ label: 'Getting XY Forever', fraction: null });
    const data = await releaseImage(release!);
    setWork({ label: 'Choose your OP-XY when your browser asks', fraction: undefined });
    await copyOverMtp(deps.usb, data, (text, f) =>
      setWork({ label: text.replace(/\.\.\.$/, ''), fraction: f ?? null }),
    );
    copied = true;
    leftTransfer = false;
    save();
  }
  (deps.usb as Usb)?.addEventListener?.('disconnect', () => {
    if (copied && !leftTransfer && !found) {
      leftTransfer = true;
      save();
      render();
    }
  });

  async function download(): Promise<void> {
    downloadBlob(new Blob([(await releaseImage(release!)) as BlobPart]), 'os.ldr');
    downloaded = true;
    save();
  }

  /** te-boot over MIDI, checked, then the dev menu switched on (never off). */
  async function switchDevMenuOn(): Promise<void> {
    devMenu = 'checking';
    setWork({ label: 'Checking your OP-XY. Choose Allow if your browser asks about MIDI.', fraction: null });
    try {
      const { verdict } = await teBoot!.check();
      if (verdict.kind !== 'ok') throw new InstallStop(verdict);
      setWork({ label: 'Switching on the dev menu', fraction: null });
      await teBoot!.enableDevMenu();
    } catch (e) {
      if (e instanceof InstallStop) throw e;
      const denied = e instanceof DOMException && (e.name === 'NotAllowedError' || e.name === 'SecurityError');
      problem = denied
        ? {
            group: 1,
            title: 'Your browser blocked MIDI',
            detail:
              'This page needs MIDI to reach your OP-XY. Allow it in your browser’s settings for this site, reload the page, then try again.',
          }
        : {
            group: 1,
            title: 'Your OP-XY did not answer',
            detail:
              'No TE Boot on its screen? Switch it off, then hold COM and switch it on. Use a USB data cable, and quit any music app that may be using your OP-XY. Then try again.',
          };
      return;
    } finally {
      teBoot!.close();
    }
    devMenu = 'enabled';
    save();
  }

  /** The owner's click when this computer has no grant: the chooser, then XY Forever's setup. Nothing answering
   * after the copy: the write did not happen, or XY Forever is not started yet. */
  async function connectChosen(): Promise<void> {
    await detecting;
    setWork({ label: 'Looking for XY Forever', fraction: null });
    let lease: Lease;
    try {
      lease = await deps.connect();
    } catch (error) {
      if (isXyfError(error, 'in_use')) return checkGrant(); // chosen now; the page says who has it (deps.inUse)
      problem = {
        group: 4,
        title: 'No XY Forever answered',
        detail:
          'Nothing on its screen yet? Wait for XY Forever, then connect again. If your usual OS started, hold PLAY and switch your OP-XY on, then connect again.',
      };
      return;
    }
    checkGrant();
    busy = false; // follow shows the setup itself
    setWork(null);
    await (detecting = follow(lease).finally(() => {
      detecting = null;
    }));
  }

  /** What the owner says of the write, which the page cannot see; then a look at once. */
  function said(isWritten: boolean, again: boolean): void {
    if (busy || !copied || found) return;
    written = isWritten;
    rewrite = again;
    stuck = false;
    problem = null;
    save();
    render();
    if (isWritten) void detect();
  }

  /** Starts over. Past the dev menu's step, its marker stays on the OP-XY: back to the copy, not to that step (all:
   * there too, after an uninstall). */
  function startOver(all = false): void {
    if (busy) return;
    const past = !all && current() > 1;
    devMenu = past ? 'seen' : null;
    leftList = past;
    copied = downloaded = leftTransfer = written = rewrite = stuck = found = setUp = false;
    chose = false;
    lesson = null;
    course.reset();
    newer.reset();
    setup = null;
    setupBar = 0;
    problem = null;
    work = null;
    release = defaultRelease();
    teBoot?.close();
    save();
    render();
  }

  return {
    deps,
    stable,
    view,
    choose,
    send: () => void act(send),
    download: () => void act(download),
    /** Windows (or a Mac without WebUSB): the owner copied os.ldr in Explorer; the page cannot see it. */
    copiedByHand: (): void => {
      if (busy || !downloaded) return;
      copied = true;
      save();
      render();
    },
    /** Null without Web MIDI: only an OP-XY that shows "3. dev menu" already can go on. */
    switchDevMenuOn: teBoot && (() => void act(switchDevMenuOn)),
    /** The owner sees "3. dev menu" in te-boot's list (there), or not after all (back to its step). */
    devMenuSeen: (there: boolean): void => {
      if (busy || copied) return;
      devMenu = there ? 'seen' : null;
      leftList = false;
      problem = null;
      save();
      render();
    },
    /** The owner sees "firmware written ok!" (the page cannot). */
    writtenOk: (): void => said(true, rewrite),
    /** TE Boot froze in the write. */
    writeStuck: (): void => {
      if (busy || !copied || found) return;
      stuck = true;
      save();
      render();
    },
    /** Not written after all: back to the write, now from TE Boot. */
    writeAgain: (): void => said(false, true),
    connect: () => void act(connectChosen),
    lesson: {
      start: choice(course.start),
      next: choice(course.next),
      skip: choice(course.skip),
      later: choice(course.later),
    },
    /** OP-XY 1.2.6: its file, once more after a failure, or not at all. */
    chooseNewer: (file: File): void => void newer.choose(file).then(answered),
    retryNewer: (): void => {
      newer.retry();
      answered();
    },
    skipNewer: (): void => {
      newer.skip();
      answered();
    },
    startOver: () => startOver(),
    dismiss: (): void => {
      problem = null;
      render();
    },
    /** Shown (on) or left (off): it looks for XY Forever only while shown. */
    setShown: (on: boolean): void => {
      shown = on;
      if (on) {
        handed = false; // shown again: XY Forever found sends the owner to Manage again
        checkGrant();
        void getAhead();
      }
    },
    /** Resets: an uninstall restored the OS, so the install starts over. */
    reset: (): void => {
      handed = false;
      startOver(true);
    },
  };
}
