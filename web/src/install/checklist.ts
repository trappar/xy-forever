// The Install page's live checklist (../pages/install.tsx shows it): one page with every step, in seven groups,
// each ticked off when the page sees it happen or the owner says so, and help that opens when a step stalls. The
// owner's presses are those of Open-XY's builder flow (builder/wizard.mjs, https://github.com/etcetc000/open-xy, MIT,
// see ../vendor/open-xy/LICENSE). The groups:
//   1. Switch on the dev menu: a new OP-XY's te-boot list has no "3. dev menu". Over Web MIDI te-boot's identity is
//      checked (a 1.2.5 bootloader or unknown firmware is refused, nothing changed) and the dev menu switched on (never
//      off); te-boot answers nothing, so the owner redraws the list (8, then 8) and says "3. dev menu" is there. Who
//      sees it already goes straight on, with no MIDI at all.
//   2. Open file transfer from that list (3, then 2 on a Mac or 3 on Windows, taken from the browser's platform), then
//      install (Mac: the page verifies the stock os.ldr and the free storage over WebUSB, copies our os.ldr and reads it
//      back: ticks) or copy (Windows: a download and a drag in Explorer; the owner says so).
//   3. Write it: 2 leaves file transfer (on a Mac WebUSB's disconnect event ticks it), 5 writes. The page sees nothing
//      of the write: the owner says that "firmware written ok!" shows.
//   4. Switch the OP-XY off and on: the owner says it is back on. No event tells the page: te-boot's MIDI port is there
//      only for who allowed MIDI, and it goes away for a pulled cable, or a switch-off before the write, just the same.
//   5. Connect: XY Forever answers, from the owner's click in the browser's chooser, or by itself with a grant.
//   6. XY Forever sets itself up: its first start runs the setup in its menu (finish.ts), followed over
//      job.status.
//   7. Learn XY Forever: the OP-XY then offers its tutorial, once (docs/storage/onboarding.md). The page asks how far it
//      is (menu.tutorial) until it is over there, the owner skips it here, or the OP-XY is gone. Only right after an
//      install, and only an XY Forever that answers it. Then the page hands the connection to the app (the "installed"
//      dialog, then Manage's Device page) while the OP-XY stays in its menu.
// XY Forever answering ends 3 to 5 at once, whichever the owner was at.
// The page looks for XY Forever (a port this browser was given before, never the chooser unasked) on load, when a port
// appears and every few seconds once the copy is done (or while looks fail: an unexpected error shows after FAIL_MS);
// never while a te-boot check or the MTP copy runs (it looks once that ends). Found before anything was copied, XY Forever was already there: Manage's Device page. "Connect"
// (the chooser, from a click) shows only when this computer has no grant. Each step's help opens by itself
// after STALL_MS on the same step. What the page knows is kept in sessionStorage for a reload; the release chosen
// (Stable or Canary) stays fixed once the copy is done, so a newer deploy never changes the image mid-install.
import { endTutorial, isXyfError, tutorialState, tutorialSupported } from 'xy-forever';
import type { Client, TutorialState } from 'xy-forever';
import { create } from 'zustand';
import type { Computer, Verdict } from '@/install/checks.ts';
import { installState, otherImage } from '@/install/finish.ts';
import type { Setup } from '@/install/finish.ts';
import { BUSY, InstallStop, TeBoot, copyOverMtp } from '@/install/installer.ts';
import type { MidiAccess } from '@/install/installer.ts';
import { channelOf, fetchAhead, pinned, releaseImage, siteCanary, validPin } from '@/install/release.ts';
import type { Channel, ReleasePin } from '@/install/release.ts';
import { downloadBlob } from '@/lib/download.ts';
import { SETUP_MS, barFraction } from '@/lib/job-bar.ts';
import { AFTER_PORT_MS, INSTALL_KEPT } from '@/link/connection.ts';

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
   * installed: the owner was installing (false: XY Forever was already there). */
  readonly handoff: (lease: Lease | null, installed: boolean) => void;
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
}

/** 1 the dev menu, 2 copy, 3 write, 4 off and on, 5 connect, 6 the setup, 7 the tutorial. */
export type StepNumber = 1 | 2 | 3 | 4 | 5 | 6 | 7;
/** A step's group; 0: above them (finding an installed OP-XY). */
export type Group = 0 | StepNumber;

/** Something the owner must deal with, shown in its group. verdict: a refusal's kind (official links for update and
 * reinstall); final: nothing to retry here. */
interface Problem {
  readonly group: Group;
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
  readonly step: number;
  readonly steps: number;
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
  readonly verifiedStock: boolean;
  readonly downloaded: boolean;
  readonly leftTransfer: boolean;
  /** The owner says: "firmware written ok!" shows; the OP-XY is back on. */
  readonly written: boolean;
  readonly switched: boolean;
  /** Writing again: the OP-XY is no longer in file transfer, so the write starts from TE Boot. */
  readonly rewrite: boolean;
  /** XY Forever answered after the copy: written and started. */
  readonly found: boolean;
  readonly setup: SetupView | null;
  /** XY Forever answers how far its tutorial is: the list has step 7. */
  readonly teaches: boolean;
  /** Step 7: the tutorial's steps run on the OP-XY (else it is offered). */
  readonly practicing: boolean;
  /** Skip was pressed; the tutorial on the OP-XY ends first. */
  readonly skipping: boolean;
  /** The group the owner is at; 8: every step done (the page shows it once XY Forever is installed and handed over). */
  readonly current: StepNumber | 8;
  /** When the current group (or its step) became current: its help opens by itself STALL_MS later. */
  readonly since: number;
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
 * setup that has not started is waited for; after how long on one step its help opens by itself. */
const LOOK_MS = 3000;
export const POLL_MS = 700,
  WAIT_START_MS = 60_000,
  STALL_MS = 20_000;
/** How often the page asks how far the tutorial is; how long an OP-XY may give no answer before the page goes on. */
export const TUTORIAL_MS = 1000,
  GONE_MS = 5000;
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
    verifiedStock = kept['verifiedStock'] === true,
    downloaded = kept['downloaded'] === true,
    leftTransfer = kept['leftTransfer'] === true,
    written = kept['written'] === true,
    switched = kept['switched'] === true,
    rewrite = kept['rewrite'] === true,
    found = false,
    handed = false;
  /** The tutorial after this install: now (step 7 waits for it) or over (never waited for again); null: not yet. */
  let lesson: 'now' | 'over' | null = kept['lesson'] === 'now' || kept['lesson'] === 'over' ? kept['lesson'] : null;
  let teaches = lesson === 'now',
    practicing = false,
    skipping = false;
  /** Ends the pause between two questions about the tutorial; since when the OP-XY gives no answer at step 7. */
  let wake = (): void => {};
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
  let since = Date.now();
  /** Since when every look failed unexpectedly (null: the last one did not), and the problem shown for it. */
  let failingSince: number | null = null,
    failure: Problem | null = null;
  /** A look in progress (the probe, then following the setup); the probe alone; a look asked for while busy. */
  let detecting: Promise<void> | null = null,
    probing: Promise<unknown> | null = null,
    later = false;
  const teBoot = deps.midi ? new TeBoot(deps.midi) : null;

  const current = (): StepNumber => {
    if (lesson === 'now') return 7;
    if (found || setup) return 6;
    if (copied) return !written ? 3 : !switched ? 4 : 5;
    return devMenu === 'seen' ? 2 : 1;
  };
  function snapshot(): View {
    return {
      computer,
      sendsDirectly,
      release,
      canary,
      copied,
      verifiedStock,
      downloaded,
      leftTransfer,
      written,
      switched,
      rewrite,
      found,
      setup,
      teaches,
      practicing,
      skipping,
      current: current(),
      since,
      work,
      devMenu,
      leftList,
      problem,
      granted,
      busy,
    };
  }
  const view = create<View>(() => snapshot());
  /** Renders; a new current group (or step), or a setup that moved, starts its stall time again. */
  const render = (): void => {
    const was = view.getState();
    if (
      was.current !== current() ||
      was.setup?.step !== setup?.step ||
      was.setup?.fraction !== setup?.fraction ||
      was.devMenu !== devMenu
    )
      since = Date.now();
    view.setState(snapshot());
  };
  function save(): void {
    try {
      sessionStorage.setItem(
        INSTALL_KEPT,
        JSON.stringify({
          copied,
          verifiedStock,
          leftTransfer,
          written,
          switched,
          rewrite,
          downloaded,
          release,
          chose,
          devMenu,
          leftList,
          lesson,
        }),
      );
    } catch {
      /* private mode: kept in this page only */
    }
  }
  const stop = (verdict: Verdict, group: Group): void => {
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
        else if (lesson === 'now') silent();
        failingSince = null;
        if (failure && problem === failure) {
          problem = null;
          render();
        }
        failure = null;
      } catch (e) {
        if (e instanceof InstallStop) {
          if (shown) stop(e.verdict, 6);
        } else if (lesson === 'now') silent();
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
      group: 6,
      title: "This page can't read your OP-XY",
      detail: `${message.replace(/\.$/, '')}. Switch your OP-XY off and on, then reload this page; if it happens again, report it on GitHub.`,
    };
    render();
  }
  /** Step 7 is over: the "installed" dialog, with the connection if there is one still. */
  function learned(lease: Lease | null): void {
    lesson = 'over';
    practicing = skipping = false;
    handed = true;
    save();
    render();
    deps.handoff(lease, true);
  }
  /** No answer at step 7 (after a reload, too): the page goes on after GONE_MS, or at once when the owner skips. */
  function silent(): void {
    if (!shown || handed) return;
    silentSince ??= Date.now();
    if (skipping || Date.now() - silentSince >= GONE_MS) learned(null);
  }
  /**
   * The setup of this install ended: step 7 while the tutorial is offered or runs on the OP-XY. Returns once that is
   * over, the OP-XY is gone, or the page was left (it comes back to the step).
   */
  async function learn(client: Client): Promise<void> {
    silentSince = null;
    while (shown) {
      let state: TutorialState | null = null;
      try {
        if (skipping) return await endTutorial(client, { timeoutMs: GONE_MS });
        state = await tutorialState(client, { timeoutMs: GONE_MS });
        silentSince = null;
      } catch {
        silentSince ??= Date.now();
        if (skipping || !client.connected || Date.now() - silentSince >= GONE_MS) return;
      }
      if (!lesson && state !== 'offered' && state !== 'running') {
        teaches = state === 'last page';
        return;
      }
      if (state === 'none' || state === 'last page') return;
      if (state) practicing = state === 'running';
      if (!lesson) {
        lesson = 'now';
        setup = null;
        save();
      }
      render();
      if (!skipping)
        await new Promise<void>((resolve) => {
          wake = resolve;
          setTimeout(resolve, TUTORIAL_MS);
        });
      if (!client.connected) return;
    }
  }
  /** Step 7's Skip: also ends the tutorial on the OP-XY, so that it is not open there later. */
  function skipTutorial(): void {
    if (lesson !== 'now' || skipping) return;
    skipping = true;
    render();
    wake();
    if (!detecting) void detect(); // no connection now: one look for it, then on
  }

  deps.onPort?.(() => {
    checkGrant();
    for (const ms of AFTER_PORT_MS) setTimeout(() => void detect(), ms);
  });
  setInterval(() => {
    if ((copied || lesson === 'now' || failingSince !== null || deps.inUse?.()) && !handed) void detect();
  }, LOOK_MS);

  /** The setup as the page shows it: one bar for all its steps, which never goes back. An older XY Forever's setup has
   * other steps: each its own bar. */
  function setupView(state: Setup): SetupView {
    if (state.kind === 'onboarding') {
      const { step, steps, label, done, total } = state;
      let fraction = total > 0 ? done / total : null;
      if (steps === SETUP_MS.length)
        fraction = setupBar = Math.max(setupBar, barFraction(SETUP_MS, step - 1, done, total));
      return { step, steps, label, fraction, note: '' };
    }
    const label = state.kind === 'adopting' ? 'Adding firmware to the library' : 'About to add firmware to the library';
    const fraction = state.kind === 'adopting' && state.total > 0 ? state.done / state.total : null;
    return { step: 0, steps: 0, label, fraction, note: '' };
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
      teaches = tutorialSupported(lease.client);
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
        if (state.kind === 'installed') {
          const here = copied || found || setup !== null || lesson === 'now';
          if (here && teaches && lesson !== 'over') await learn(lease.client);
          if (!shown) return;
          kept = lease.client.connected;
          if (here) return learned(kept ? lease : null);
          handed = true;
          deps.handoff(lease, false);
          return;
        }
        if (state.kind === 'refused') {
          stop(state.verdict, 6);
          return;
        }
        found = true;
        if (problem?.group !== 0 && problem?.group !== 6) problem = null;
        if (state.kind !== 'waiting') waitingSince = Date.now(); // it runs, or did until just now
        if (state.kind === 'waiting' && Date.now() - waitingSince > WAIT_START_MS) {
          if (state.other) stop(otherImage(lease.client.info.image, release!), 6);
          else
            problem = {
              group: 6,
              title: 'The setup has not started',
              detail: 'XY Forever runs, but has not started adding OS 1.2.1. Switch your OP-XY off and on.',
            };
          render();
          return;
        }
        setup = setupView(state);
        render();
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
                detail: 'Press 3, then 2, until your OP-XY shows "mtp mode active". Then try again.',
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
    verifiedStock = await copyOverMtp(deps.usb, data, (text, f) =>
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
      problem = copied
        ? {
            group: 5,
            title: 'No XY Forever answered',
            detail:
              'Nothing on its screen yet? Wait for XY Forever, then connect again. If your usual OS started, hold PLAY and switch your OP-XY on, then connect again.',
          }
        : {
            group: 0,
            title: 'No XY Forever found',
            detail:
              'Hold PLAY and switch your OP-XY on, then find it again. Not installed yet? Follow the steps below.',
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

  /** What the owner says of the steps the page cannot see; then a look at once. */
  function said(isWritten: boolean, isSwitched: boolean, again: boolean): void {
    if (busy || !copied || found) return;
    written = isWritten;
    switched = isSwitched;
    rewrite = again;
    problem = null;
    save();
    render();
    if (isSwitched) void detect();
  }

  /** Starts over. Past the dev menu's step, its marker stays on the OP-XY: back to the copy, not to that step (all:
   * there too, after an uninstall). */
  function startOver(all = false): void {
    if (busy) return;
    const past = !all && current() > 1;
    devMenu = past ? 'seen' : null;
    leftList = past;
    copied = verifiedStock = downloaded = leftTransfer = written = switched = rewrite = found = false;
    chose = false;
    lesson = null;
    teaches = practicing = skipping = false;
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
    writtenOk: (): void => said(true, false, rewrite),
    /** The owner switched the OP-XY off and on. */
    switchedOn: (): void => said(true, true, rewrite),
    /** Not written after all: back to the write, now from TE Boot. */
    writeAgain: (): void => said(false, false, true),
    connect: () => void act(connectChosen),
    skipTutorial,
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
