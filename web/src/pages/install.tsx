// The Install page: the live checklist (install/checklist.ts) in one instance kept for the document, and
// the app's side of it: the connection it may lend, find or open, and the switch to Manage (link/detect.ts).
import { useEffect, useRef, useState } from 'react';
import { PlayKey } from '@/components/play-key.tsx';
import { COLUMN_TITLE } from '@/components/site-header.tsx';
import type { ReactNode } from 'react';
import { useStore } from 'zustand';
import { grantedPorts, webSerial } from 'xy-forever';
import { RELEASE_FILTERS } from 'xy-forever/app';
import type { Client } from 'xy-forever';
import { Button } from '@/components/ui/button.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { IN_USE, NoBreak, OpXy, kept } from '@/components/op-xy.tsx';
import { channelOf } from '@/install/release.ts';
import { Bar, Do, Dos, Help, Next, Step, Steps } from '@/components/checklist.tsx';
import { Cable, Download, Power } from '@/components/icons.tsx';
import type { StepState } from '@/components/checklist.tsx';
import { explorerSize } from '@/lib/size.ts';
import { remembered, useConnection } from '@/link/connection.ts';
import { findDevice, toManage } from '@/link/detect.ts';
import { askNotice, canConnect, openDevice } from '@/link/device.ts';
import { OFFICIAL_121_TFW, computerOf } from '@/install/checks.ts';
import { installFlow } from '@/install/checklist.ts';
import type { InstallDeps, InstallFlow, Lease, StepNumber, View } from '@/install/checklist.ts';
import { NEWER_TFW } from '@/install/newer-os.ts';
import { uploadSender } from '@/link/fast-upload.ts';
import { ChooseFile } from '@/components/kit.tsx';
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
    sender: () => uploadSender(),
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

/** Step 4's button; the OP-XY's waiting screen names it (target/ui/frame.hpp waiting_line). */
const CONNECT = 'Connect';

/** A few words that do something, inside a line or below a step. */
const TextButton = ({
  onClick,
  disabled,
  children,
}: {
  onClick: () => void;
  disabled?: boolean;
  children: ReactNode;
}) => (
  <button
    type="button"
    disabled={disabled}
    className="w-fit cursor-pointer border-0 bg-transparent p-0 text-primary underline disabled:opacity-50"
    onClick={onClick}
  >
    {children}
  </button>
);
/** A step's way past something, below it. */
const Skip = ({ onClick, children }: { onClick: () => void; children: ReactNode }) => (
  <button
    type="button"
    className="min-h-11 w-fit cursor-pointer border-0 bg-transparent p-0 text-sm text-muted-foreground underline"
    onClick={onClick}
  >
    {children}
  </button>
);

const P = ({ children }: { children: ReactNode }) => <p className="m-0">{children}</p>;

/** Back to TE Boot's list, for an OP-XY that left it. */
const BackToTeBoot = ({ done = false }: { done?: boolean }) => (
  <>
    <Do icon={Power} done={done}>
      Switch your <OpXy /> off.
    </Do>
    <Do k="COM" done={done}>
      Hold it and switch your <OpXy /> on.
    </Do>
  </>
);

/** teenage engineering's own OS 1.2.1, named exactly. */
const Official = () => (
  <p data-official="1.2.1" className="m-0 text-sm">
    <ExternalLink href={OFFICIAL_121_TFW} newTab className="text-primary underline">
      Download official OS 1.2.1 (.tfw)
    </ExternalLink>
  </p>
);

/** A problem in its step: the device's or the page's words, and the way on. */
function ProblemBox({ v, step, f }: { v: View; step: StepNumber; f: InstallFlow }) {
  const p = v.problem;
  if (!p || p.group !== step) return null;
  return (
    <div
      role="alert"
      data-problem={p.kind ?? 'error'}
      className="flex w-full flex-col gap-3 border border-destructive px-6 py-5"
    >
      <div className="flex flex-col gap-1">
        <h3 className="m-0 text-lg font-normal text-destructive">{kept(p.title)}</h3>
        <p className="m-0 text-soft">{kept(p.detail)}</p>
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

function stateOf(v: View, step: StepNumber): StepState {
  if (v.problem?.group === step) return 'bad';
  if (v.current > step) return 'done';
  if (v.current < step) return 'todo';
  return v.work || v.setup ? 'work' : 'now';
}

/** Another tab or app has the OP-XY: in place of how to connect it. */
const InUse = () => (
  <p role="status" data-testid="in-use" className="m-0 border-l-2 border-primary pl-4 text-soft">
    {IN_USE}. Close it there: this page then goes on by itself.
  </p>
);

/** The release this page installs, and the way to the other build when the site offers a canary or preview one. */
function Build({ v, f }: { v: View; f: InstallFlow }) {
  const from = useFrom();
  if (!v.release) return null;
  const selected = channelOf(v.release);
  const offered = v.canary ? channelOf(v.canary) : 'stable';
  const other = selected === 'stable' ? offered : 'stable';
  // a visitor from another site gets the stable release, but for trying a preview
  const choice = f.stable && !v.copied && other !== selected && (!from || offered === 'preview');
  return (
    <p className="m-0 text-sm text-muted-foreground">
      <span data-testid="release-identity" data-image={v.release.image}>
        XY Forever {v.release.version}
        {selected !== 'stable' && ` (${selected} build)`}
      </span>
      {choice && (
        <>
          {' · '}
          <button
            type="button"
            data-testid="channel"
            disabled={v.busy}
            onClick={() => f.choose(other)}
            className="cursor-pointer border-0 bg-transparent p-0 text-inherit underline hover:text-foreground disabled:opacity-50"
          >
            Install the {other} build instead
          </button>
        </>
      )}
    </p>
  );
}

function InstallView({ flow: f }: { flow: InstallFlow }) {
  const from = useFrom();
  const installed = useConnection((s) => s.installed || s.ready !== null);
  const inUse = useConnection((s) => s.inUse);
  const flowView = useStore(f.view);
  const v: View = installed ? { ...flowView, current: 7, work: null, problem: null } : flowView;
  const { deps } = f;
  // a new step comes into view (not on load: the browser keeps the place)
  const { current: stepNow } = v;
  const shownStep = useRef(stepNow);
  useEffect(() => {
    useConnection.setState({ installStep: stepNow });
    if (shownStep.current === stepNow) return;
    shownStep.current = stepNow;
    document.querySelector(`[data-step="${stepNow}"]`)?.scrollIntoView({ block: 'nearest' });
  }, [stepNow]);
  const missing = [!deps.serial && 'Web Serial', v.computer === 'mac' && !deps.usb && 'WebUSB'].filter(Boolean);
  /** A step: its title, and while it is current what to do, the page's own work and what went wrong. */
  const step = (n: StepNumber, title: ReactNode, body: () => ReactNode, tag?: string) => (
    <Step n={n} state={stateOf(v, n)} title={title} tag={tag}>
      {v.current === n ? body() : <ProblemBox v={v} step={n} f={f} />}
    </Step>
  );
  const now = (n: StepNumber) => (
    <>
      {v.work && <Bar label={v.work.label} fraction={v.work.fraction} />}
      <ProblemBox v={v} step={n} f={f} />
    </>
  );
  return (
    <section id="page-install" data-current={v.current} aria-busy={v.busy} className="flex flex-col gap-8">
      <header className="flex flex-col gap-4">
        <h1 className={COLUMN_TITLE}>Install XY Forever</h1>
        <p className="m-0 text-lg text-pretty text-soft">
          For an <OpXy /> with teenage engineering’s OS 1.2.1. You need Chrome or Edge on a Mac or Windows computer, and
          a USB-C data cable. Back up your projects first.
        </p>
        {from && (
          <p data-testid="from" className="m-0 text-lg text-pretty">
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
      <div className="flex flex-col gap-5">
        <Steps label="Install steps">
          {step(1, 'Switch on the dev menu', () => (
            <DevMenu v={v} f={f} now={now(1)} />
          ))}
          {step(2, 'Copy XY Forever', () => (
            <Copy v={v} f={f} now={now(2)} />
          ))}
          {step(3, 'Write XY Forever', () => (
            <Write v={v} f={f} inUse={inUse} now={now(3)} />
          ))}
          {step(
            4,
            <>
              Switch your <OpXy /> off and on
            </>,
            () => (
              <Restart v={v} f={f} inUse={inUse} now={now(4)} />
            ),
          )}
          {step(
            5,
            'XY Forever sets itself up',
            () => (
              <>
                {v.setup && <Bar label={v.setup.label} fraction={v.setup.fraction} />}
                {v.setup?.note && (
                  <p data-testid="setup-note" className="m-0 text-sm text-muted-foreground">
                    {v.setup.note}
                  </p>
                )}
                {v.setUp && (
                  <Dos>
                    <Do done>XY Forever is set up.</Do>
                  </Dos>
                )}
                {now(5)}
                <Newer v={v} f={f} />
                {v.setup && (
                  <Help>
                    <P>
                      The bar stopped? Switch your <OpXy /> off and on, without holding any key. The setup goes on by
                      itself.
                    </P>
                  </Help>
                )}
              </>
            ),
            v.setUp && v.newer?.state !== 'adding' ? undefined : ON_IT,
          )}
          {v.teaches &&
            step(
              6,
              'Learn XY Forever',
              () => (
                <>
                  {v.tutorial !== 'over' && (
                    <p role="status" className="m-0">
                      {v.tutorial === 'running' ? (
                        <>
                          The tutorial is running on your <OpXy />. This page goes on when it ends.
                        </>
                      ) : (
                        <>
                          Your <OpXy /> is asking if you want to learn the controls. It takes about a minute.
                        </>
                      )}
                    </p>
                  )}
                  <Newer v={v} f={f} />
                  {v.tutorial !== 'over' && <Skip onClick={f.skipTutorial}>Skip the tutorial</Skip>}
                </>
              ),
              v.tutorial === 'over' && v.newer?.state !== 'adding' ? undefined : ON_IT,
            )}
        </Steps>
        <Build v={v} f={f} />
      </div>
    </section>
  );
}

const ON_IT = 'On your OP-XY';

/** Step 1: te-boot's list, then "3. dev menu" switched on over Web MIDI, or there already. */
function DevMenu({ v, f, now }: { v: View; f: InstallFlow; now: ReactNode }) {
  const enabled = v.devMenu === 'enabled';
  const refused = v.problem?.group === 1 && v.problem.final;
  return (
    <>
      <Dos>
        <Do icon={Cable} done={enabled}>
          Connect your <OpXy /> to this computer by USB.
        </Do>
        <Do k="COM" done={enabled}>
          Hold it and switch your <OpXy /> on. TE Boot appears.
        </Do>
        {enabled && <Do done>The dev menu is on.</Do>}
        {!f.switchDevMenuOn && (
          <Do>No “3. dev menu”? This browser can’t switch it on: open this page in Chrome or Edge.</Do>
        )}
      </Dos>
      {enabled && (
        <Next testid="dev-menu">
          <P>Now refresh TE Boot:</P>
          <Dos>
            <Do k="8">Open the system menu.</Do>
            <Do k="8">Go back. “3. dev menu” is there now.</Do>
          </Dos>
        </Next>
      )}
      {now}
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
      {!enabled && (
        <Help>
          <P>
            No TE Boot? Switch your <OpXy /> off, then hold COM and switch it on. Keep holding until it shows. Use a
            data cable, not a charge-only one.
          </P>
        </Help>
      )}
    </>
  );
}

/** Step 2: over WebUSB on a Mac, by hand elsewhere. */
function Copy({ v, f, now }: { v: View; f: InstallFlow; now: ReactNode }) {
  const mac = v.computer === 'mac';
  return (
    <>
      <Dos>
        {v.leftList && <BackToTeBoot />}
        <Do k="3">Open the dev menu.</Do>
        {mac ? (
          <Do k="2">Open file transfer (Mac). “mtp mode active” appears.</Do>
        ) : (
          <Do k="3">
            Open file transfer (Windows). Your <OpXy /> appears in File Explorer.
          </Do>
        )}
        {!v.sendsDirectly && v.release && (
          <Do icon={Download}>
            Download os.ldr and drag it to the top folder. The copy shows about{' '}
            <NoBreak>{explorerSize(v.release.bytes)}</NoBreak>.
          </Do>
        )}
      </Dos>
      {!v.sendsDirectly && (
        <p className="m-0 text-sm text-muted-foreground">
          An os.ldr is there already? Rename it to previous-os.ldr first, and XY Forever keeps it.
        </p>
      )}
      {now}
      {v.release && (
        <div className="flex flex-wrap items-center gap-3">
          {v.sendsDirectly ? (
            <Button id="mtp-send" variant="default" disabled={v.busy} onClick={f.send}>
              Copy XY Forever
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
      <Help>
        <P>
          {mac ? (
            'No “mtp mode active”? Use a data cable. Quit Field Kit, OpenMTP and Android File Transfer.'
          ) : (
            <>
              No <OpXy /> in File Explorer? Use a data cable, and press 3 in the dev menu, not 2.
            </>
          )}
        </P>
        <P>Switched off? Hold COM and switch it on to get back to TE Boot.</P>
        <P>
          No “3. dev menu”?{' '}
          <TextButton disabled={v.busy} onClick={() => f.devMenuSeen(false)}>
            Go back to step 1
          </TextButton>
          .
        </P>
      </Help>
    </>
  );
}

/** Step 3: the write, which only the owner sees. TE Boot can freeze in it after file transfer: once more without. */
function Write({ v, f, inUse, now }: { v: View; f: InstallFlow; inUse: boolean; now: ReactNode }) {
  return (
    <>
      <Dos>
        {v.rewrite ? (
          <>
            <BackToTeBoot done={v.stuck} />
            <Do k="3" done={v.stuck}>
              Open the dev menu.
            </Do>
          </>
        ) : (
          <Do k="2" done={v.stuck || (v.sendsDirectly && v.leftTransfer)}>
            Leave file transfer.
          </Do>
        )}
        <Do k="5" done={v.stuck}>
          Write, and wait for “firmware written ok!”.
        </Do>
      </Dos>
      {v.stuck && (
        <Next testid="stuck">
          <Dos>
            <BackToTeBoot />
            <Do k="3">Open the dev menu.</Do>
            <Do k="5">Write again. Don’t open file transfer this time.</Do>
          </Dos>
        </Next>
      )}
      <div className="flex flex-wrap items-center gap-3">
        <Button id="written" variant="default" onClick={f.writtenOk}>
          It says “firmware written ok!”
        </Button>
        {!v.stuck && (
          <Button id="stuck" variant="outline" onClick={f.writeStuck}>
            It’s stuck
          </Button>
        )}
      </div>
      {v.stuck && (
        <p className="m-0 text-sm text-muted-foreground">
          Stuck again? <TextButton onClick={f.startOver}>Copy it again</TextButton>.
        </p>
      )}
      {inUse && <InUse />}
      {now}
    </>
  );
}

/** Step 4: the restart, then the browser's list of devices, which it opens only on a click; none with a grant. */
function Restart({ v, f, inUse, now }: { v: View; f: InstallFlow; inUse: boolean; now: ReactNode }) {
  const connect = (
    <div>
      <Button id="serial-connect" variant={v.granted ? 'outline' : 'default'} disabled={v.busy} onClick={f.connect}>
        {CONNECT}
      </Button>
    </div>
  );
  return (
    <>
      <Dos>
        <Do>Switch it off, then on. Don’t hold any key.</Do>
        <Do>
          {v.granted ? (
            'When it says “almost there”, this page connects by itself.'
          ) : (
            <>
              When it says “almost there”, click {CONNECT} and choose your <OpXy />. It’s called{' '}
              <NoBreak>“OP-XY (XY Forever)”</NoBreak> or <NoBreak>“OP-XY Boot”</NoBreak>.
            </>
          )}
        </Do>
      </Dos>
      {inUse ? <InUse /> : f.deps.serial && !v.granted && connect}
      {now}
      <Help>
        <P>
          Your usual OS started instead? Hold <PlayKey /> and switch your <OpXy /> on. No XY Forever menu? Then it
          wasn’t written: <TextButton onClick={f.writeAgain}>go back to step 3</TextButton>.
        </P>
        {f.deps.serial && v.granted && !inUse && (
          <>
            <P>XY Forever is on its screen, but this page doesn’t go on? Connect it here.</P>
            {connect}
          </>
        )}
      </Help>
    </>
  );
}

/** OP-XY 1.2.6 beside the setup (step 5) or the tutorial (step 6): its file asked for, ready, added, or what stopped it. */
function Newer({ v, f }: { v: View; f: InstallFlow }) {
  const { newer } = v;
  const [downloaded, setDownloaded] = useState(false);
  if (!newer) return null;
  const skip = <Skip onClick={f.skipNewer}>Skip 1.2.6</Skip>;
  if (newer.state === 'adding' || (newer.state === 'ready' && v.setUp))
    return (
      <div data-testid="newer" data-state="adding">
        <Bar
          label={`Adding OP-XY 1.2.6${v.current === 6 && v.tutorial !== 'over' ? ' meanwhile' : ''}`}
          fraction={newer.fraction}
        />
      </div>
    );
  return (
    <section
      data-testid="newer"
      data-state={newer.state}
      className="flex flex-col gap-3 border border-line px-6 pt-5 pb-3"
    >
      {newer.state === 'ready' && (
        <>
          <h3 className="m-0 text-lg font-normal">
            ✓ <NoBreak>OP-XY 1.2.6</NoBreak> is ready to add
          </h3>
          <p className="m-0 pb-2 text-sm text-muted-foreground">
            Leave this page open. It’s added {v.teaches ? 'during the tutorial' : 'after the setup'}.
          </p>
        </>
      )}
      {newer.state === 'failed' && (
        <>
          <h3 className="m-0 text-lg font-normal">
            <NoBreak>OP-XY 1.2.6</NoBreak> was not added
          </h3>
          <p role="alert" className="m-0 text-destructive">
            {kept(newer.reason)}
          </p>
          <div>
            <Button onClick={f.retryNewer}>Try again</Button>
          </div>
          {skip}
        </>
      )}
      {newer.state === 'ask' && (
        <>
          <h3 className="m-0 text-lg font-normal">
            {kept(v.setUp ? 'Get OP-XY 1.2.6' : 'While you wait: get OP-XY 1.2.6')}
          </h3>
          <P>
            It’s teenage engineering’s newest OS, beside your 1.2.1. Newer Open-XY versions will need it. It takes 2.4
            MB on your <OpXy />.
          </P>
          {newer.reason && (
            <p role="alert" className="m-0 text-destructive">
              {kept(newer.reason)}
            </p>
          )}
          <div className="flex flex-wrap items-center gap-3">
            <Button asChild variant={downloaded ? 'outline' : 'default'} className="max-w-full py-2 whitespace-normal">
              <ExternalLink href={NEWER_TFW} newTab onClick={() => setDownloaded(true)}>
                Download it from teenage engineering
              </ExternalLink>
            </Button>
            <ChooseFile primary={downloaded} label="Choose the file" accept=".tfw" onFile={f.chooseNewer} />
          </div>
          <p className="m-0 text-sm text-primary">
            Don’t install it with TE Boot. That can’t be undone, and XY Forever can’t run after it.
          </p>
          {skip}
        </>
      )}
    </section>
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
