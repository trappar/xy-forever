// The Install page (#178, #283): the live checklist (install/checklist.ts) in one instance kept for the document, and
// the app's side of it: the connection it may lend, find or open, and the switch to Manage (detect.ts).
import { useEffect } from 'react';
import type { ReactNode } from 'react';
import { useStore } from 'zustand';
import { CHOOSE_TEXT, RELEASE_FILTERS, grantedPorts, webSerial } from 'xy-forever-client';
import type { Client } from 'xy-forever-client';
import { Button } from '@/components/ui/button.tsx';
import { Card } from '@/components/ui/card.tsx';
import { ChannelChoice, ReleaseIdentity } from '@/components/channel-choice.tsx';
import { Bar, Key, StallHelp, Step, Steps, Tick, Ticks } from '@/components/checklist.tsx';
import type { StepState } from '@/components/checklist.tsx';
import { PageHeader } from '@/components/page-header.tsx';
import { useConnection } from '../connection.ts';
import { findDevice, toManage } from '../detect.ts';
import { askNotice, canConnect, openDevice } from '../device.ts';
import { OFFICIAL_121_TFW, OFFICIAL_UPDATE_GUIDE, STOCK_KB, STOCK_PATH } from '../install/checks.ts';
import { STALL_MS, computerOf, installFlow } from '../install/checklist.ts';
import type { Group, InstallDeps, InstallFlow, Lease, View } from '../install/checklist.ts';
import { simPort } from '../routing.ts';

/** This app's connection, lent (close keeps it): while it holds the port, the Install page uses it and never opens a
 * second link (two readers on one OP-XY split its replies). */
function own(): Lease | null {
  const { client } = useConnection.getState();
  return client?.connected ? { client, close: async () => {} } : null;
}
/** A connection the page found or opened. #65: while the OP-XY asks to allow this computer, the notice says so, as for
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

/** This browser connected to XY Forever before. Chrome keeps that grant, but lists the port only while the OP–XY is
 * there: not in te-boot or file transfer, when the Install page asks. */
const GRANT = 'xyf.granted';
function remembered(): boolean {
  try {
    return localStorage.getItem(GRANT) === '1';
  } catch {
    return false; // private mode
  }
}
function remember(): void {
  try {
    localStorage.setItem(GRANT, '1');
  } catch {
    /* private mode: the live grant only */
  }
}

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
    handoff: (found, installed, firstStart) => toManage(found.client, installed, firstStart),
    onPort: (listener) => nav.serial?.addEventListener?.('connect', listener),
  };
}

let flow: InstallFlow | null = null;
const theFlow = (): InstallFlow => (flow ??= installFlow(appDeps()));
// Uninstalled: the install starts over. Connected: this browser has the grant.
useConnection.subscribe((now, before) => {
  if (now.restoredOs !== null && before.restoredOs === null) flow?.reset();
  if (now.client?.connected && !remembered()) remember();
});

export default function InstallPage() {
  const f = theFlow();
  useEffect(() => {
    f.setShown(true);
    return () => f.setShown(false);
  }, [f]);
  return <InstallView flow={f} />;
}

const link = (href: string, text: string): ReactNode => (
  <a href={href} target="_blank" rel="noopener noreferrer" className="text-primary underline">
    {text}
  </a>
);

/** teenage engineering's own OS 1.2.1, named exactly (1.2.5 cannot be undone). */
const Official = () => (
  <p data-official="1.2.1" className="text-[13px]">
    {link(OFFICIAL_121_TFW, 'Download official OS 1.2.1 (.tfw)')} ·{' '}
    {link(OFFICIAL_UPDATE_GUIDE, 'Official installation guide')}
    <br />
    <span className="text-warn">
      Use exactly this 1.2.1 file. Never install 1.2.5, the newest on teenage engineering’s site: it cannot be undone,
      and XY Forever cannot run on it.
    </span>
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
      className="flex flex-col gap-1.5 rounded-md border border-destructive/60 bg-destructive/10 px-3 py-2.5"
    >
      <h4 className="m-0 text-sm font-semibold text-[#ffb4b4]">{p.title}</h4>
      <p>{p.detail}</p>
      {(p.kind === 'update' || p.kind === 'reinstall') && <Official />}
      <div>
        {p.final ? (
          <Button size="sm" variant="outline" onClick={f.startOver}>
            Start again
          </Button>
        ) : (
          <Button size="sm" variant="outline" onClick={f.dismiss}>
            OK
          </Button>
        )}
      </div>
    </div>
  );
}

/** Open-XY's MTP troubleshooting FAQ, adapted to one file and to XY Forever's recovery (the dev menu stays on), with
 * its "start fresh with OS 1.2.1" steps. */
const MtpHelp = () => (
  <details data-testid="mtp-faq" className="[&_h4]:mt-2 [&_h4]:mb-0.5 [&_h4]:text-sm [&_h4]:font-semibold">
    <summary className="cursor-pointer">MTP troubleshooting FAQ</summary>
    <h4>The copy keeps failing. What next?</h4>
    <p>
      Close Field Kit, OpenMTP, Android File Transfer and any File Explorer windows showing your OP–XY, then try again.
      If it still fails, start fresh with OS 1.2.1. Back up your files first: formatting erases all projects, samples,
      presets and soundpacks. In te-boot press 5 “format drive” (check that it says “format drive”, not “write os to
      boot partition”), reinstall official OS 1.2.1 (te-boot’s 1 “upload firmware”: copy the .tfw to the removable disk
      and eject it), then install XY Forever again. This resolved a reported MTP problem, but is not a guaranteed fix.
    </p>
    <h4>Did installing soundpacks cause this?</h4>
    <p>
      We don’t know. Persistent failures were reported with soundpacks installed, but that does not establish a cause.
    </p>
    <h4>Where does the file go?</h4>
    <p>
      Copy <code>os.ldr</code> to the root, not into <code>upgrade/firmware/blackfin/bin</code>. Copying alone does not
      install firmware: the write (5) does.
    </p>
    <Official />
  </details>
);

function stateOf(v: View, group: 1 | 2 | 3): StepState {
  if (v.problem?.group === group) return 'bad';
  if (v.current > group) return 'done';
  if (v.current < group) return 'todo';
  return v.work || v.setup ? 'work' : 'now';
}

function InstallView({ flow: f }: { flow: InstallFlow }) {
  const v = useStore(f.view);
  const { deps } = f;
  const mac = v.computer === 'mac';
  const missing = [!deps.serial && 'Web Serial', mac && !deps.usb && 'WebUSB'].filter(Boolean);
  const bar = (group: 1 | 2 | 3) =>
    v.work && v.current === group && v.devMenu !== 'checking' ? (
      <Bar label={v.work.label} fraction={v.work.fraction} />
    ) : null;
  const help = (group: 1 | 2 | 3, children: ReactNode) =>
    v.current === group || v.problem?.group === group ? (
      <StallHelp key={`${group}-${v.since}`} since={v.since} stallMs={STALL_MS}>
        {children}
      </StallHelp>
    ) : null;
  return (
    <section id="page-install" data-current={v.current} aria-busy={v.busy}>
      <PageHeader title="Install XY Forever">
        For an OP–XY with teenage engineering’s OS 1.2.1. You need this page in Chrome or Edge on a Mac or Windows
        computer, and a USB-C data cable: no other apps.
      </PageHeader>
      {!v.release && (
        <Card className="border-destructive/60" data-refusal="no-release">
          <p>This copy of the web app has no XY Forever release to install.</p>
        </Card>
      )}
      {missing.length > 0 && (
        <Card className="border-destructive/60" data-refusal="browser">
          <p>
            This browser lacks {missing.join(' and ')}. Open this page in Chrome or Edge on a Mac or Windows computer.
          </p>
        </Card>
      )}
      {!v.copied && !v.found && (
        <div
          data-testid="already-installed"
          className="mb-4 flex flex-col gap-2 rounded-lg border bg-card px-3.5 py-2.5"
        >
          <p>
            <strong>Already have XY Forever?</strong> Switch your OP–XY on while holding <Key>PLAY</Key> and connect it
            by USB{v.granted || !deps.serial ? ': this page finds it.' : ', then select Find my OP–XY.'}
          </p>
          {deps.serial && !v.granted && v.release && (
            <div>
              <Button id="serial-find" size="sm" variant="outline" disabled={v.busy} onClick={f.connect}>
                Find my OP–XY
              </Button>
            </div>
          )}
          <ProblemBox v={v} group={0} f={f} />
        </div>
      )}
      {f.stable && v.canary && !v.copied && (
        <ChannelChoice
          stable={f.stable}
          canary={v.canary}
          value={v.release?.sha256 === v.canary.sha256 ? 'canary' : 'stable'}
          onChange={f.choose}
          disabled={v.busy}
        />
      )}
      {v.release && !v.copied && <ReleaseIdentity release={v.release} />}
      <Steps label="Install steps">
        <Step
          n={1}
          state={stateOf(v, 1)}
          title={v.sendsDirectly ? 'Open file transfer, then send' : 'Open file transfer, then copy'}
        >
          <p>
            Hold <Key>COM</Key> while switching your OP–XY on, and connect USB. Then press <Key>3</Key> (dev menu) and{' '}
            {mac ? (
              <>
                <Key>2</Key> (file transfer, Mac).
              </>
            ) : (
              <>
                <Key>3</Key> (file transfer, Windows).
              </>
            )}
          </p>
          {v.sendsDirectly ? (
            <p className="text-[13px] text-muted-foreground">
              Your OP–XY shows “mtp mode active”. The page keeps the OS in the top folder when it is another OS than OS
              1.2.1, or OS 1.2.1 while upgrade has no copy of it: it becomes previous-os.ldr, and XY Forever adds it to
              its library (another OS as your default). Then it checks the free storage, copies XY Forever to the top
              folder and reads it back. Your other files stay.
            </p>
          ) : (
            <p className="text-[13px] text-muted-foreground">
              In File Explorer, open your OP–XY and check that {STOCK_PATH.split('/').join(' › ')} is there, about{' '}
              {STOCK_KB}; change nothing there. Running another OS than OS 1.2.1 (Open-XY, for example), or is that file
              missing? Rename the os.ldr in the top folder to previous-os.ldr first: XY Forever adds it to its library
              (another OS as your default). Then drag the downloaded os.ldr to the top folder (not into upgrade),
              replace the old one if there is one, and check that it shows about{' '}
              {v.release ? Math.ceil(v.release.bytes / 1024).toLocaleString('en-US') : '?'} KB, not 0 KB.{' '}
              {v.current === 1 && (
                <button type="button" className="text-primary underline" onClick={f.stockMissing}>
                  The official file is missing or another size
                </button>
              )}
            </p>
          )}
          {v.current === 1 && <DevMenu v={v} f={f} />}
          {v.copied && (
            <Ticks>
              <Tick ok note={v.sendsDirectly ? undefined : 'you said so'}>
                {v.sendsDirectly ? 'Copied and read back' : 'Copied'}
              </Tick>
            </Ticks>
          )}
          {bar(1)}
          <ProblemBox v={v} group={1} f={f} />
          {v.current === 1 && v.release && (
            <div className="flex flex-wrap gap-2.5">
              {v.sendsDirectly ? (
                <Button id="mtp-send" disabled={v.busy} onClick={f.send}>
                  {v.busy && v.devMenu !== 'checking' ? 'Sending…' : 'Send XY Forever'}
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
          {help(
            1,
            <>
              <p>
                {mac
                  ? 'No “mtp mode active”? Use a data cable, not a charge-only one, and hold COM until te-boot shows. Field Kit, OpenMTP or Android File Transfer open? Quit them.'
                  : 'No OP–XY in File Explorer? Use a data cable. In the dev menu press 3 (the Windows entry), not 2.'}{' '}
                No “3. dev menu” in te-boot’s list: select “I don’t see 3. dev menu”.
              </p>
              <MtpHelp />
            </>,
          )}
        </Step>
        <Step n={2} state={stateOf(v, 2)} title="Write, then restart">
          <p>
            Press <Key>2</Key> to leave file transfer, then <Key>5</Key> to write. At “firmware written ok!”, switch
            your OP–XY off and on. Its first start opens the XY Forever menu.
          </p>
          {v.current >= 2 && (
            <Ticks>
              {v.sendsDirectly && (
                <Tick ok={v.leftTransfer || v.found} note={v.leftTransfer ? 'seen by the page' : undefined}>
                  Left file transfer
                </Tick>
              )}
              <Tick ok={v.found} note={v.found ? undefined : 'ticks when XY Forever answers'}>
                Written and started
              </Tick>
            </Ticks>
          )}
          {v.current === 2 &&
            deps.serial &&
            (v.granted ? (
              <p className="text-[13px] text-muted-foreground">
                This page connects by itself when XY Forever starts. Nothing to click.
              </p>
            ) : (
              <div className="flex flex-col gap-1.5 rounded-md border bg-secondary px-3 py-2.5">
                <p className="text-[13px]">
                  This computer has not connected to your OP–XY before, so your browser asks once. After the power
                  cycle, select Connect to your OP–XY and choose it. {CHOOSE_TEXT}
                </p>
                <div>
                  <Button id="serial-connect" disabled={v.busy} onClick={f.connect}>
                    Connect to your OP–XY
                  </Button>
                </div>
              </div>
            ))}
          {v.current === 2 && !deps.serial && (
            <p className="text-[13px]">This browser has no Web Serial: open this page in Chrome or Edge to go on.</p>
          )}
          {bar(2)}
          <ProblemBox v={v} group={2} f={f} />
          {help(
            2,
            <>
              <p>
                Stopped at “looking for /os.ldr”: the copy is missing; copy it again (below). Anything else: press 5
                again and wait. Never switch off before “firmware written ok!”. Switched off and on, and your OP–XY
                shows its usual OS instead of the XY Forever menu? Then the write did not happen: hold COM while
                switching on, press 3, then 5.
              </p>
              {deps.serial && v.granted && (
                <p>
                  The XY Forever menu is up and this page has not moved on?{' '}
                  <Button id="serial-connect" size="sm" variant="outline" disabled={v.busy} onClick={f.connect}>
                    Connect to your OP–XY
                  </Button>
                </p>
              )}
            </>,
          )}
          {v.current === 2 && (
            <div>
              <button type="button" className="text-[13px] text-primary underline" onClick={f.startOver}>
                Copy it again
              </button>
            </div>
          )}
        </Step>
        <Step n={3} state={stateOf(v, 3)} title="XY Forever sets itself up">
          <p>
            On your OP–XY, in its menu: it adds OS 1.2.1 (and the OS it ran before, if any) to its library and saves the
            base, with nothing to press. It stays in its menu, and this page goes on to Manage.
          </p>
          <p data-testid="menu-later">
            To come back to the XY Forever menu later, switch your OP–XY on while holding <Key>PLAY</Key>.
          </p>
          {v.setup && (
            <>
              <Bar
                label={v.setup.label}
                fraction={v.setup.fraction}
                {...(v.setup.steps > 0 ? { detail: `step ${v.setup.step} of ${v.setup.steps}` } : {})}
              />
              {v.setup.note && (
                <p data-testid="setup-note" className="text-muted-foreground">
                  {v.setup.note}
                </p>
              )}
            </>
          )}
          {bar(3)}
          <ProblemBox v={v} group={3} f={f} />
          {help(
            3,
            <p>
              The setup copies OS 1.2.1 (2.3 MB) inside your OP–XY: its progress screen may stay up for a while. If your
              OP–XY shows a failure, its words appear here. If it stopped anywhere else, switch it off and on: the setup
              goes on where it stopped.
            </p>,
          )}
        </Step>
      </Steps>
    </section>
  );
}

/** "I don't see 3. dev menu": the only way into Web MIDI. */
function DevMenu({ v, f }: { v: View; f: InstallFlow }) {
  if (v.devMenu === null)
    return (
      <div>
        <button
          type="button"
          id="dev-menu-help"
          className="text-[13.5px] text-primary underline"
          disabled={v.busy}
          onClick={f.devMenuHelp}
        >
          I don’t see “3. dev menu”
        </button>
      </div>
    );
  return (
    <div data-testid="dev-menu" className="flex flex-col gap-2 rounded-md border bg-secondary px-3 py-2.5">
      <h4 className="m-0 text-sm font-semibold">Switching on the dev menu</h4>
      {v.devMenu === 'checking' ? (
        <Bar label={v.work?.label ?? 'Checking your OP–XY in te-boot'} fraction={null} />
      ) : (
        <p>
          Dev menu switched on. Press <Key>8</Key>, then <Key>8</Key> again: that redraws te-boot, and “3. dev menu”
          appears. Then go on with <Key>3</Key>.
        </p>
      )}
      <p className="text-[13px] text-muted-foreground">
        XY Forever leaves the dev menu on: it is how your OP–XY can always be recovered. If this page cannot get MIDI
        permission, allow MIDI for this site in the browser’s site settings, reload the page, then try again. Uses{' '}
        {link('https://github.com/bagofwaffles/ferret', 'Ferret by Bag of Waffles')} (MIT).
      </p>
    </div>
  );
}
