// The Install page: the live checklist (install/checklist.ts) in one instance kept for the document, and
// the app's side of it: the connection it may lend, find or open, and the switch to Manage (link/detect.ts).
import { useEffect, useRef } from 'react';
import { PlayKey } from '@/components/play-key.tsx';
import { COLUMN_TITLE } from '@/components/site-header.tsx';
import type { ReactNode } from 'react';
import { useStore } from 'zustand';
import { grantedPorts, webSerial } from 'xy-forever';
import { RELEASE_FILTERS } from 'xy-forever/app';
import type { Client } from 'xy-forever';
import { Button } from '@/components/ui/button.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { FIND_MY_OP_XY, IN_USE, OpXy } from '@/components/op-xy.tsx';
import { channelOf } from '@/install/release.ts';
import type { Channel } from '@/install/release.ts';
import { Bar, Disclosure, Do, Dos, StallHelp, Step, Steps, Tick, Ticks } from '@/components/checklist.tsx';
import type { StepState } from '@/components/checklist.tsx';
import { explorerSize } from '@/lib/size.ts';
import { remembered, useConnection } from '@/link/connection.ts';
import { findDevice, toManage } from '@/link/detect.ts';
import { askNotice, canConnect, openDevice } from '@/link/device.ts';
import { OFFICIAL_121_TFW, STOCK_PATH, computerOf } from '@/install/checks.ts';
import { STALL_MS, installFlow } from '@/install/checklist.ts';
import type { Group, InstallDeps, InstallFlow, Lease, StepNumber, View } from '@/install/checklist.ts';
import { useFrom } from '@/app/back.tsx';
import { simPort } from '@/app/routing.ts';

/** This app's connection, lent (close keeps it): while it holds the port, the Install page uses it and never opens a
 * second link (two readers on one OP-XY split its replies). */
function own(): Lease | null {
  const { client } = useConnection.getState();
  return client?.connected ? { client, close: async () => {} } : null;
}
/** A connection the page found or opened. While the OP-XY asks to allow this computer, the notice says so, as for
 * the app's own (otherwise the page would wait on the question with nothing on screen). */
const lease = (found: Client): Lease => {
  const stop = found.onAsk(askNotice);
  return {
    client: found,
    close: async () => {
      stop();
      await found.close();
    },
  };
};

function appDeps(): InstallDeps {
  const nav = navigator as Navigator & {
    requestMIDIAccess?: (o: { sysex: boolean }) => Promise<unknown>;
    usb?: unknown;
    userAgentData?: { platform?: string };
    serial?: { addEventListener?: (type: string, listener: () => void) => void };
  };
  return {
    midi: nav.requestMIDIAccess ? nav.requestMIDIAccess.bind(nav) : null,
    usb: nav.usb ?? null,
    computer: computerOf(nav),
    serial: canConnect(),
    connect: async () => own() ?? lease(await openDevice({ filters: RELEASE_FILTERS })), // a click: the chooser when needed
    find: async () => {
      // never the chooser: this app's connection, else a granted port that answers (or the simulator)
      const mine = own();
      if (mine) return mine;
      const found = await findDevice(RELEASE_FILTERS);
      return found && lease(found);
    },
    granted: async () => {
      if (simPort() !== null || remembered()) return true;
      const serial = webSerial();
      if (!serial) return false;
      const ports = await grantedPorts(serial).catch(() => []);
      return ports.some((port) => {
        const info = port.getInfo();
        return RELEASE_FILTERS.some((f) => f.usbVendorId === info.usbVendorId && f.usbProductId === info.usbProductId);
      });
    },
    handoff: (found, installed) => toManage(found?.client ?? null, installed),
    inUse: () => useConnection.getState().inUse,
    onPort: (listener) => nav.serial?.addEventListener?.('connect', listener),
  };
}

let flow: InstallFlow | null = null;
const theFlow = (): InstallFlow => (flow ??= installFlow(appDeps()));
// Uninstalled: the install starts over.
useConnection.subscribe((now, before) => {
  if (now.restoredOs !== null && before.restoredOs === null) flow?.reset();
});

export default function InstallPage() {
  const f = theFlow();
  useEffect(() => {
    f.setShown(true);
    return () => f.setShown(false);
  }, [f]);
  return <InstallView flow={f} />;
}

/** Step 5's button; the OP-XY's waiting screen names it (target/ui/frame.hpp waiting_line). */
const CONNECT = 'Connect';

/** The write from TE Boot, with no file transfer before it: os.ldr is on the OP-XY already. */
const WriteFromTheStart = () => (
  <Dos>
    <Do>
      Switch your <OpXy /> off.
    </Do>
    <Do k="COM">
      Hold it and switch your <OpXy /> on.
    </Do>
    <Do k="3">Open the dev menu.</Do>
    <Do k="5">
      Write, and wait for “firmware written ok!”. Don’t open file transfer this time: os.ldr is already there.
    </Do>
  </Dos>
);

/** The usual OS after the restart: XY Forever is there and already set up (PLAY opens it), or was never written. */
const UsualOs = ({ f }: { f: InstallFlow }) => (
  <p className="m-0">
    Your usual OS started instead? Hold <PlayKey /> and switch your <OpXy /> on. No XY Forever menu? Then it wasn’t
    written:{' '}
    <button type="button" className="text-primary underline" onClick={f.writeAgain}>
      go back to step 3
    </button>
    .
  </p>
);

/** teenage engineering's own OS 1.2.1, named exactly (1.2.5 cannot be undone). */
const Official = () => (
  <p data-official="1.2.1" className="m-0 text-sm">
    <ExternalLink href={OFFICIAL_121_TFW} newTab className="text-primary underline">
      Download official OS 1.2.1 (.tfw)
    </ExternalLink>{' '}
    <span className="text-primary">Never install 1.2.5: it can’t be undone, and XY Forever can’t run on it.</span>
  </p>
);

/** A problem in its group: the device's or the page's words, and the way on. */
function ProblemBox({ v, group, f }: { v: View; group: Group; f: InstallFlow }) {
  const p = v.problem;
  if (!p || p.group !== group) return null;
  return (
    <div
      role="alert"
      data-problem={p.kind ?? 'error'}
      className="flex w-full flex-col gap-3 border border-destructive px-6 py-5"
    >
      <div className="flex flex-col gap-1">
        <h3 className="m-0 text-lg font-normal text-destructive">{p.title}</h3>
        <p className="m-0 text-soft">{p.detail}</p>
      </div>
      {(p.kind === 'update' || p.kind === 'reinstall') && <Official />}
      <div>
        <Button size="sm" onClick={p.final ? f.startOver : f.dismiss}>
          {p.final ? 'Start again' : 'OK'}
        </Button>
      </div>
    </div>
  );
}

function stateOf(v: View, group: StepNumber): StepState {
  if (v.problem?.group === group) return 'bad';
  if (v.current > group) return 'done';
  if (v.current < group) return 'todo';
  return v.work || v.setup ? 'work' : 'now';
}

/** Another tab or app has the OP-XY: in place of how to connect it. */
const InUse = () => (
  <p role="status" data-testid="in-use" className="m-0 border-l-2 border-primary pl-4 text-soft">
    {IN_USE}. Close it there: this page then goes on by itself.
  </p>
);

/** Stable or Canary/Preview: a two-way switch, shown only when the site offers a canary or preview build. */
function Build({ v, f }: { v: View; f: InstallFlow }) {
  const from = useFrom();
  if (!v.release) return null;
  const selected = channelOf(v.release);
  const offered = v.canary ? channelOf(v.canary) : null;
  if (from && offered !== 'preview') return null; // the stable release, nothing to choose
  const option = (value: Channel, label: string) => (
    <button
      type="button"
      aria-pressed={selected === value}
      disabled={v.busy}
      onClick={() => f.choose(value)}
      className="min-h-9 cursor-pointer border-0 bg-transparent px-3.5 text-sm text-soft aria-pressed:bg-foreground aria-pressed:text-background disabled:cursor-default"
    >
      {label}
    </button>
  );
  return (
    <div className="flex flex-wrap items-center gap-x-5 gap-y-3">
      <span data-testid="release-identity" data-image={v.release.image}>
        XY Forever {v.release.version}
      </span>
      {f.stable && v.canary && offered && offered !== 'stable' && !v.copied && (
        <fieldset data-testid="channel" className="m-0 flex min-w-0 border border-line p-0">
          <legend className="sr-only">Build</legend>
          {option('stable', 'Stable')}
          {option(offered, offered === 'preview' ? 'Preview' : 'Canary')}
        </fieldset>
      )}
      {selected === 'canary' && <span className="text-sm text-primary">Experimental</span>}
      {selected === 'preview' && <span className="text-sm text-primary">Preview build</span>}
    </div>
  );
}

function InstallView({ flow: f }: { flow: InstallFlow }) {
  const from = useFrom();
  const installed = useConnection((s) => s.installed || s.ready !== null);
  const inUse = useConnection((s) => s.inUse);
  const flowView = useStore(f.view);
  const v: View = installed ? { ...flowView, current: 8, work: null, problem: null } : flowView;
  const { deps } = f;
  // a new step comes into view (not on load: the browser keeps the place)
  const { current: stepNow } = v;
  const shownStep = useRef(stepNow);
  useEffect(() => {
    if (shownStep.current === stepNow) return;
    shownStep.current = stepNow;
    document.querySelector(`[data-step="${stepNow}"]`)?.scrollIntoView({ block: 'nearest' });
  }, [stepNow]);
  /** The browser opens its list of devices only on a click, so step 5 is one. */
  const connects = v.current === 5 && deps.serial && !v.granted && !inUse;
  const mac = v.computer === 'mac';
  const missing = [!deps.serial && 'Web Serial', mac && !deps.usb && 'WebUSB'].filter(Boolean);
  const bar = (group: StepNumber) =>
    v.work && v.current === group ? <Bar label={v.work.label} fraction={v.work.fraction} /> : null;
  const help = (group: StepNumber, children: ReactNode) =>
    v.current === group || v.problem?.group === group ? (
      <StallHelp key={`${group}-${v.devMenu}-${v.setup?.step}`} since={v.since} stallMs={STALL_MS}>
        {children}
      </StallHelp>
    ) : null;
  return (
    <section id="page-install" data-current={v.current} aria-busy={v.busy} className="flex flex-col gap-8">
      <header className="flex flex-col gap-4">
        <h1 className={COLUMN_TITLE}>Install XY Forever</h1>
        <p className="m-0 max-w-[640px] text-lg text-pretty text-soft">
          For an <OpXy /> with teenage engineering’s OS 1.2.1. You need Chrome or Edge on a Mac or Windows computer, and
          a USB-C data cable.
        </p>
        {from && (
          <p data-testid="from" className="m-0 max-w-[640px] text-lg text-pretty">
            Once it’s installed, you’ll go back to {from.name} to pick your instruments and effects.
          </p>
        )}
      </header>
      <StockRestoredNotice />
      {!v.release && (
        <p role="alert" data-refusal="no-release" className="m-0 border border-destructive px-6 py-4">
          This copy of the web app has no XY Forever release to install.
        </p>
      )}
      {missing.length > 0 && (
        <p role="alert" data-refusal="browser" className="m-0 border border-destructive px-6 py-4">
          This browser lacks {missing.join(' and ')}. Open this page in Chrome or Edge on a Mac or Windows computer.
        </p>
      )}
      {inUse && v.current < 3 && <InUse />}
      {!v.copied && !v.found && !inUse && (
        <section
          aria-label="Already have XY Forever?"
          data-testid="already-installed"
          className="flex flex-wrap items-center justify-between gap-x-6 gap-y-4 border border-line px-6 py-5"
        >
          <p className="m-0 flex-[1_1_420px]">
            Already have XY Forever? Hold <PlayKey /> and switch your <OpXy /> on. Connect it by USB
            {v.granted || !deps.serial ? ': this page finds it.' : `, then select ${FIND_MY_OP_XY}.`}
          </p>
          {deps.serial && !v.granted && v.release && (
            <Button id="serial-find" disabled={v.busy} onClick={f.connect}>
              {FIND_MY_OP_XY}
            </Button>
          )}
          <ProblemBox v={v} group={0} f={f} />
        </section>
      )}
      {!v.copied && <Build v={v} f={f} />}
      <Steps label="Install steps">
        <DevMenuStep
          v={v}
          f={f}
          help={help(
            1,
            <p className="m-0">
              No TE Boot? Switch your <OpXy /> off, then hold COM and switch it on. Keep holding until it shows. Use a
              data cable, not a charge-only one.
            </p>,
          )}
        />
        <Step
          n={2}
          state={stateOf(v, 2)}
          title={v.sendsDirectly ? 'Open file transfer, then install' : 'Open file transfer, then copy'}
        >
          {v.current <= 2 && (
            <Dos>
              {v.leftList && (
                <>
                  <Do>
                    Switch your <OpXy /> off.
                  </Do>
                  <Do k="COM">
                    Hold it and switch your <OpXy /> on.
                  </Do>
                </>
              )}
              <Do k="3">Open the dev menu.</Do>
              <Do k={mac ? '2' : '3'}>Open file transfer ({mac ? 'Mac' : 'Windows'}).</Do>
              {!v.sendsDirectly && (
                <>
                  <Do>
                    Before replacing anything, save copies of os.ldr and previous-os.ldr from the top folder on your
                    computer if present. Rename the old os.ldr to previous-os.ldr on your <OpXy />. If that name is
                    taken, move the earlier backup to your computer first.
                  </Do>
                  <Do>
                    Also keep a copy of {STOCK_PATH.split('/').join(' › ')} if present. Leave the original in place.
                  </Do>
                  <Do>
                    Drag the downloaded os.ldr to the top folder. Check that the copy shows{' '}
                    {v.release ? `about ${explorerSize(v.release.bytes)}` : 'more than 0 KB'}.
                  </Do>
                </>
              )}
            </Dos>
          )}
          {v.current === 2 && v.sendsDirectly && (
            <p className="m-0 text-sm text-muted-foreground">
              When your <OpXy /> shows “mtp mode active”, install XY Forever. Your current OS file is saved first. Step
              3 writes it.
            </p>
          )}
          {v.copied && !installed && (
            <Ticks>
              <Tick ok note={v.sendsDirectly ? undefined : 'you said so'}>
                {v.sendsDirectly ? 'Copied and read back' : 'Copied'}
              </Tick>
            </Ticks>
          )}
          {bar(2)}
          <ProblemBox v={v} group={2} f={f} />
          {v.current === 2 && v.release && (
            <div className="flex flex-wrap items-center gap-3">
              {v.sendsDirectly ? (
                <Button id="mtp-send" variant="default" disabled={v.busy} onClick={f.send}>
                  Install XY Forever
                </Button>
              ) : (
                <>
                  <Button
                    id="download"
                    variant={v.downloaded ? 'outline' : 'default'}
                    disabled={v.busy}
                    onClick={f.download}
                  >
                    Download os.ldr
                  </Button>
                  <Button
                    id="copied"
                    variant={v.downloaded ? 'default' : 'outline'}
                    disabled={v.busy || !v.downloaded}
                    onClick={f.copiedByHand}
                  >
                    I copied it
                  </Button>
                </>
              )}
            </div>
          )}
          {v.current === 2 && (
            <p data-testid="list-again" className="m-0 text-sm text-muted-foreground">
              {!v.leftList && 'Switched off? Hold COM and switch it on to get back to TE Boot. '}
              No “3. dev menu”?{' '}
              <button
                type="button"
                disabled={v.busy}
                className="text-primary underline disabled:opacity-50"
                onClick={() => f.devMenuSeen(false)}
              >
                Go back to step 1
              </button>
            </p>
          )}
          {help(
            2,
            <>
              <p className="m-0">
                {mac
                  ? 'No “mtp mode active”? Use a data cable, not a charge-only one, and hold COM until TE Boot shows. Field Kit, OpenMTP or Android File Transfer open? Quit them.'
                  : 'No OP-XY in File Explorer? Use a data cable, and press 3 in the dev menu, not 2.'}
              </p>
              {!mac && (
                <p className="m-0">
                  os.ldr goes in the top folder. Leave upgrade alone. The write (5) installs XY Forever.
                </p>
              )}
              <p data-testid="mtp-faq" className="m-0">
                The copy keeps failing? Quit other file apps and try again. Still failing: back up your files, press 5
                “format drive” in TE Boot, reinstall OS 1.2.1, then install again.
              </p>
            </>,
          )}
        </Step>
        <Step n={3} state={stateOf(v, 3)} title="Write XY Forever">
          {v.current === 3 && (
            <>
              {!v.verifiedStock && (
                <p role="status" className="m-0 border-l-2 border-primary pl-4 text-soft">
                  {v.sendsDirectly ? 'No verified copy of OS 1.2.1 found.' : 'This page can’t verify a manual copy.'}{' '}
                  You can continue. Without a saved OS, your <OpXy /> will open the menu until you add firmware.
                  Uninstall needs OS 1.2.1 and its factory files to restore stock operation. Keep the original 1.2.1
                  .tfw if you have it.
                </p>
              )}
              {v.rewrite ? (
                <WriteFromTheStart />
              ) : (
                <Dos>
                  <Do k="2">Leave file transfer.</Do>
                  <Do k="5">Write, and wait for “firmware written ok!”.</Do>
                </Dos>
              )}
              {v.sendsDirectly && !v.rewrite && (
                <Ticks>
                  <Tick ok={v.leftTransfer}>Left file transfer</Tick>
                </Ticks>
              )}
              <div>
                <Button id="written" variant="default" onClick={f.writtenOk}>
                  It says “firmware written ok!”
                </Button>
              </div>
              {inUse && <InUse />}
              {!v.rewrite && (
                <Disclosure summary="Stuck on “looking for /os.ldr”?" testId="stuck-help">
                  <WriteFromTheStart />
                </Disclosure>
              )}
            </>
          )}
          <ProblemBox v={v} group={3} f={f} />
          {help(
            3,
            <>
              <p className="m-0">Once it writes, never switch off before “firmware written ok!”.</p>
              {v.current === 3 && (
                <div>
                  <button type="button" className="text-primary underline" onClick={f.startOver}>
                    Copy it again
                  </button>
                </div>
              )}
            </>,
          )}
        </Step>
        <Step
          n={4}
          state={stateOf(v, 4)}
          title={
            <>
              Switch your <OpXy /> off and on
            </>
          }
        >
          {v.current === 4 && (
            <>
              <p className="m-0">Don’t hold any key this time.</p>
              <div>
                <Button id="switched-on" variant="default" onClick={f.switchedOn}>
                  It’s back on
                </Button>
              </div>
              {inUse && <InUse />}
            </>
          )}
          {help(4, <UsualOs f={f} />)}
        </Step>
        <Step
          n={5}
          state={stateOf(v, 5)}
          title={
            <>
              Connect to your <OpXy />
            </>
          }
        >
          {v.current === 5 && !deps.serial && (
            <p className="m-0 text-sm">This browser has no Web Serial: open this page in Chrome or Edge to go on.</p>
          )}
          {connects && (
            <>
              <p className="m-0">
                Click Connect, then choose your <OpXy />. It’s called “OP-XY (XY Forever)” or “OP-XY Boot”.
              </p>
              <div>
                <Button id="serial-connect" variant="default" disabled={v.busy} onClick={f.connect}>
                  {CONNECT}
                </Button>
              </div>
            </>
          )}
          {v.current === 5 && v.granted && !inUse && (
            <p className="m-0">This page connects by itself. It can take a few seconds.</p>
          )}
          {v.current === 5 && inUse && <InUse />}
          {bar(5)}
          <ProblemBox v={v} group={5} f={f} />
          {help(
            5,
            <>
              <UsualOs f={f} />
              {deps.serial && v.granted && (
                <div>
                  <Button id="serial-connect" size="sm" disabled={v.busy} onClick={f.connect}>
                    {CONNECT}
                  </Button>
                </div>
              )}
            </>,
          )}
        </Step>
        <Step n={6} state={stateOf(v, 6)} title="XY Forever sets itself up" tag="On your OP-XY">
          {v.setup && (
            <>
              <Bar
                label={v.setup.label}
                fraction={v.setup.fraction}
                {...(v.setup.steps > 0 ? { detail: `step ${v.setup.step} of ${v.setup.steps}` } : {})}
              />
              {v.setup.note && (
                <p data-testid="setup-note" className="m-0 text-sm text-muted-foreground">
                  {v.setup.note}
                </p>
              )}
            </>
          )}
          {bar(6)}
          <ProblemBox v={v} group={6} f={f} />
          {help(
            6,
            <p className="m-0">
              The setup takes a few minutes. While it moves, leave your <OpXy /> on. If it really stops, switch your{' '}
              <OpXy /> off and on. You don’t need to hold anything: the setup goes on by itself. It may check its
              storage first, which can take a while.
            </p>,
          )}
        </Step>
        {v.teaches && (
          <Step n={7} state={stateOf(v, 7)} title="Learn XY Forever" tag="On your OP-XY">
            {v.current === 7 && (
              <>
                <p role="status" className="m-0">
                  {v.practicing ? (
                    <>
                      The tutorial is running on your <OpXy />. This page goes on when it ends.
                    </>
                  ) : (
                    <>
                      Your <OpXy /> is asking if you want to learn the controls. It takes about a minute.
                    </>
                  )}
                </p>
                <button
                  type="button"
                  disabled={v.skipping}
                  className="min-h-11 w-fit cursor-pointer border-0 bg-transparent p-0 text-sm text-muted-foreground underline disabled:opacity-50"
                  onClick={f.skipTutorial}
                >
                  Skip
                </button>
              </>
            )}
          </Step>
        )}
      </Steps>
    </section>
  );
}

/** Step 1: te-boot's list, then "3. dev menu" switched on over Web MIDI, or there already. Done, only its title stays:
 * the next step starts from that list. */
function DevMenuStep({ v, f, help }: { v: View; f: InstallFlow; help: ReactNode }) {
  const enabled = v.devMenu === 'enabled';
  const refused = v.problem?.group === 1 && v.problem.final;
  return (
    <Step n={1} state={stateOf(v, 1)} title="Switch on the dev menu">
      {v.current === 1 && (
        <>
          {enabled ? (
            <>
              <p data-testid="dev-menu" className="m-0">
                The dev menu is on. Now refresh TE Boot on your <OpXy />:
              </p>
              <Dos>
                <Do k="8">Open the system menu.</Do>
                <Do k="8">Go back. “3. dev menu” is there now.</Do>
              </Dos>
            </>
          ) : (
            <Dos>
              <Do>
                Connect your <OpXy /> to this computer via USB.
              </Do>
              <Do k="COM">
                Hold it and switch your <OpXy /> on. TE Boot appears.
              </Do>
              {!f.switchDevMenuOn && (
                <Do>No “3. dev menu”? This browser can’t switch it on: open this page in Chrome or Edge.</Do>
              )}
            </Dos>
          )}
          {v.work && <Bar label={v.work.label} fraction={v.work.fraction} />}
          <ProblemBox v={v} group={1} f={f} />
          {v.release && !refused && (
            <div className="flex flex-wrap items-center gap-3">
              {f.switchDevMenuOn && !enabled && (
                <Button id="dev-menu-on" variant="default" disabled={v.busy} onClick={f.switchDevMenuOn}>
                  Switch on the dev menu
                </Button>
              )}
              <Button
                id="dev-menu-seen"
                variant={enabled || !f.switchDevMenuOn ? 'default' : 'outline'}
                disabled={v.busy}
                onClick={() => f.devMenuSeen(true)}
              >
                {enabled ? 'I see “3. dev menu”' : 'I already see “3. dev menu”'}
              </Button>
              {f.switchDevMenuOn && enabled && (
                <Button id="dev-menu-again" variant="outline" disabled={v.busy} onClick={() => f.devMenuSeen(false)}>
                  It’s not there
                </Button>
              )}
            </div>
          )}
          {help}
        </>
      )}
    </Step>
  );
}

/** After an uninstall, until the next connection: which OS the OP-XY runs now. */
function StockRestoredNotice() {
  const restored = useConnection((s) => s.restoredOs);
  if (restored === null) return null;
  return (
    <p data-testid="stock-restored" role="status" className="m-0 border-l-2 border-primary pl-4 text-soft">
      Your <OpXy /> is running {restored}.
    </p>
  );
}
