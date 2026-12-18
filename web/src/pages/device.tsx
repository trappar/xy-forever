// Device (#457): the firmware that boots next and the XY Forever build at a glance, with the Update offer (#301: the
// pinned release, or the site's canary while its switch is on, kept in this browser) and its progress; the content
// state only when it needs repair; Uninstall (restores stock OS 1.2.1, or the previous OS without a verified stock
// copy, then the app goes to Install). The dot figure is the page's backdrop.
import { useEffect, useState } from 'react';
import { useQuery } from '@tanstack/react-query';
import type { DeviceInfo } from 'xy-forever-client';
import { Button } from '@/components/ui/button.tsx';
import { DotField } from '@/components/dot-field.tsx';
import { PageTitle, Switch } from '@/components/kit.tsx';
import { useCanary } from '@/components/channel-choice.tsx';
import { useNow } from '@/components/checklist.tsx';
import { cn } from '@/lib/utils.ts';
import { confirmAction } from '../ask.tsx';
import { useConnection } from '../connection.ts';
import { reread, useLibrary } from '../data.ts';
import { device, readText, useAction } from '../device.ts';
import { channelOf, pinned, releaseName, validPin } from '../install/release.ts';
import type { Channel, ReleasePin } from '../install/release.ts';
import { CONTENT_STATE, CONTENT_STATE_OLD, contentText } from '../model.ts';
import { navigatePath } from '../routing.ts';
import { UNINSTALL_PROTOCOL, confirmStockBoot, uninstallAvailable, uninstallXyf } from '../uninstall.ts';
import { UPDATE_STEPS, updateOffer, updateXyf } from '../update.ts';
import type { UpdateStep } from '../update.ts';

async function loadDevice() {
  const c = device();
  const info = await c.status();
  const content = await readText(c, CONTENT_STATE);
  const old = content === null && (await readText(c, CONTENT_STATE_OLD)) !== null;
  return { info, content: contentText(content, old) };
}

/** Work under way at the foot of the page: its title, a bar (fraction null: no measure) and a line under it. */
interface Work {
  title: string;
  fraction: number | null;
  line: string;
}

export default function DevicePage() {
  const { data } = useQuery({ queryKey: ['device'], queryFn: loadDevice });
  const lib = useLibrary().data;
  const [work, setWork] = useState<Work | null>(null);
  const next = lib?.entries.find((e) => e.id === lib.saved.base);
  // the content state only when something is wrong with it (a switch that did not finish, an unknown record)
  const repair = data && !/^(Official content|Mod content installed)/.test(data.content) ? data.content : null;
  return (
    <div className="absolute inset-0 flex flex-col justify-end overflow-hidden px-[clamp(20px,5vw,64px)] pt-14 pb-16">
      <DotField />
      <PageTitle>Device</PageTitle>
      {data && !work && (
        <div className="absolute top-6 right-8">
          <UninstallButton info={data.info} onWork={setWork} />
        </div>
      )}
      {data && (
        <div id="device-facts" className="relative flex max-w-[760px] flex-col gap-7">
          <div className="flex flex-col gap-1">
            <span className="text-muted-foreground">Boots next</span>
            <span data-fact="boots" className="text-[clamp(48px,7vw,88px)] leading-none tracking-[-0.035em]">
              {next?.name ?? lib?.saved.base ?? ''}
            </span>
          </div>
          {repair && (
            <p data-testid="content-state" role="status" className="m-0 text-primary">
              {repair}
            </p>
          )}
          <div className="min-h-[72px] border-t border-line pt-[22px]">
            {work ? <WorkLine work={work} /> : null}
            <div className={cn(work && 'hidden')}>
              <UpdateRow info={data.info} onWork={setWork} />
            </div>
          </div>
        </div>
      )}
    </div>
  );
}

function WorkLine({ work }: { work: Work }) {
  const pct = work.fraction === null ? null : Math.floor(work.fraction * 100);
  return (
    <section aria-label={work.title} aria-live="polite" className="flex flex-col gap-3" data-testid="work">
      <span className="text-xl">{work.title}</span>
      <div
        role="progressbar"
        aria-label={work.title}
        aria-valuemin={0}
        aria-valuemax={100}
        aria-valuenow={pct ?? undefined}
        className="h-1 bg-muted"
      >
        <div
          className={cn('h-1 bg-primary transition-[width]', pct === null && 'pulse-dot')}
          style={{ width: `${pct ?? 100}%` }}
        />
      </div>
      <span className="text-muted-foreground" data-testid="work-line">
        {work.line}
      </span>
    </section>
  );
}

const CHANNEL = 'xyf.channel',
  PENDING = 'xyf.update';
/** sessionStorage and localStorage may be unavailable (private mode): the choice then lasts this page only. */
function stored(storage: () => Storage, key: string, value?: string | null): string | null {
  try {
    if (value === null) storage().removeItem(key);
    else if (value !== undefined) storage().setItem(key, value);
    return storage().getItem(key);
  } catch {
    return value ?? null;
  }
}

/** An update started in this tab whose restart the page has not confirmed yet (a reload mid-update). */
function pendingUpdate(): ReleasePin | null {
  try {
    return validPin(JSON.parse(stored(() => sessionStorage, PENDING) ?? 'null'));
  } catch {
    return null;
  }
}

/** The step's words under the bar: what to do while the OP–XY does not come back, its silence, or the step. */
const stepLine = (step: UpdateStep, silentMs: number): string =>
  step.waiting ??
  (silentMs > 2000
    ? `Your OP–XY stopped answering ${Math.floor(silentMs / 1000)} s ago. Keep it connected: this page waits.`
    : `${UPDATE_STEPS[Math.min(step.step, UPDATE_STEPS.length - 1)]}${step.detail ? `: ${step.detail}` : ''}`);

/** XY Forever's build, the Update offer of the chosen channel, and the Canary switch when the site has a canary. */
function UpdateRow({ info, onWork }: { info: DeviceInfo; onWork: (work: Work | null) => void }) {
  const stable = pinned();
  const canary = useCanary();
  const [channel, setChannel] = useState<Channel>(() =>
    stored(() => localStorage, CHANNEL) === 'canary' ? 'canary' : 'stable',
  );
  const [result, setResult] = useState(() => {
    // reloaded mid-update: the OP-XY's image now says whether it took the chosen one
    const pending = pendingUpdate();
    if (!pending) return '';
    return info.image === pending.image
      ? `${releaseName(pending)} is running in the menu.`
      : `The update to ${releaseName(pending)} (image ${pending.image}) did not finish: your OP-XY runs image ${info.image ?? 'unknown'}.`;
  });
  const [step, setStep] = useState<{ release: ReleasePin; step: UpdateStep } | null>(null);
  const [lastSign, setLastSign] = useState(0); // the OP–XY's last sign of life while it works (#283)
  const update = useAction(async (release: ReleasePin) => {
    stored(() => sessionStorage, PENDING, JSON.stringify(release)); // kept fixed through a reload
    setResult('');
    try {
      await updateXyf(device(), release, stable, (s) => setStep({ release, step: s }), undefined, {
        alive: () => setLastSign(Date.now()),
      });
    } finally {
      stored(() => sessionStorage, PENDING, null);
      setStep(null);
    }
    // the restarted OP-XY's own answers: what the row offers next comes from its image, never from this action
    await reread('device', 'firmware', 'packs', 'space');
    setResult(`${releaseName(release)} is running in the menu.`);
  });
  // silence counts while the OP–XY itself works: sending and writing (the restart has its own words)
  const silent = update.isPending && step !== null && (step.step.step === 1 || step.step.step === 2);
  const now = useNow(500, silent);
  useEffect(() => {
    if (!step) onWork(null);
    else
      onWork({
        title: `Updating to ${releaseName(step.release)}`,
        fraction: (step.step.step + (step.step.fraction ?? 0)) / UPDATE_STEPS.length,
        line: stepLine(step.step, silent ? now - lastSign : 0),
      });
  }, [step, silent, now, lastSign, onWork]);
  if (!stable) return null;
  const target = channel === 'canary' && canary ? canary : stable;
  const offer = updateOffer(info, target, stable);
  const choose = (on: boolean): void => {
    const next: Channel = on ? 'canary' : 'stable';
    setChannel(next);
    stored(() => localStorage, CHANNEL, next);
    update.reset(); // a new choice: the last update's outcome no longer applies
    setResult('');
  };
  return (
    <section aria-label="XY Forever" className="flex flex-col gap-3">
      <div className="flex flex-wrap items-center gap-x-7 gap-y-4">
        <span className="text-xl">
          XY Forever <span data-fact="version">{info.version ?? 'unknown'}</span>
          {offer && info.version === target.version && (
            // the same version, another image: say which build runs, or the offer reads as the same thing
            <span data-testid="running-build" className="ml-3 text-base text-muted-foreground">
              {info.image === stable.image
                ? 'stable'
                : canary && info.image === canary.image
                  ? 'canary'
                  : !info.image || info.image === 'unknown'
                    ? 'dev build' // a build without a release image id (the simulator's, a local one)
                    : `build ${info.image}`}
            </span>
          )}
        </span>
        {offer ? (
          <>
            <span className="text-primary" data-testid="update-offer">
              {channelOf(target) === 'canary'
                ? `Canary ${target.version} (${target.commit?.slice(0, 7) ?? target.image}) available`
                : `${offer === 'switch' ? 'Stable' : 'Version'} ${target.version} available`}
            </span>
            <Button variant="default" disabled={update.isPending} onClick={() => update.mutate(target)}>
              {offer === 'switch' ? 'Switch' : 'Update'}
            </Button>
          </>
        ) : (
          <span className="text-muted-foreground" data-testid="update-none">
            {info.image === target.image ? 'Up to date' : `${releaseName(target)} is not an update for your OP-XY`}
          </span>
        )}
        {canary && (
          <span className="ml-auto">
            <Switch on={channel === 'canary'} onChange={choose} disabled={update.isPending}>
              Canary builds
            </Switch>
          </span>
        )}
      </div>
      {channel === 'canary' && canary && (
        <p className="m-0 max-w-[640px] text-sm text-primary">
          Canary is a build of the latest change to XY Forever’s main branch. It has passed the automated checks but not
          a release review. Choose Stable for everyday use.
        </p>
      )}
      <p role="status" data-testid="update-status" className="m-0 text-muted-foreground empty:hidden">
        {result}
      </p>
      <details className="text-sm text-muted-foreground">
        <summary className="w-fit cursor-pointer">Build</summary>
        <p className="m-0 mt-2">
          Image <span data-fact="image">{info.image ?? 'unknown'}</span>
        </p>
      </details>
    </section>
  );
}

function UninstallButton({ info, onWork }: { info: DeviceInfo; onWork: (work: Work | null) => void }) {
  const uninstall = useAction(async () => {
    if (
      !(await confirmAction(
        'Uninstall XY Forever?',
        'This restores official OS 1.2.1 and its content (without a verified copy of it, the OS your OP-XY ran before XY Forever, with its content), removes your XY Forever library, mods and settings, then restarts your OP-XY. Your OP-XY names the OS it restores.',
        'Uninstall',
        true,
      ))
    )
      return;
    useConnection.setState({ uninstalling: true });
    let restoredOs: string | null;
    try {
      const client = device();
      const { serial, completed, os } = await uninstallXyf(client, (label, fraction) =>
        onWork({ title: 'Uninstalling XY Forever', fraction, line: label }),
      );
      const restarted = await confirmStockBoot(serial, () =>
        confirmAction(
          `Has your OP-XY restarted into ${os ?? 'the OS it restored'}?`,
          completed
            ? 'The device finished restoring its firmware. Confirm when its usual instrument screen appears.'
            : 'The browser lost contact during uninstall. Follow the OP-XY’s progress and confirm once it finishes, restarts, and shows its usual instrument screen.',
          'Its OS is running',
        ),
      );
      restoredOs = restarted ? (os ?? 'the OS it restored') : null;
      await client.close();
    } finally {
      useConnection.setState({ uninstalling: false });
      onWork(null);
    }
    useConnection.setState({ client: null, installed: false, restoredOs });
    navigatePath('/install', { replace: true });
  });
  const available = uninstallAvailable(info);
  return (
    <Button
      variant="ghost"
      aria-label="Uninstall XY Forever"
      disabled={!available || uninstall.isPending}
      title={
        available
          ? undefined
          : `Update XY Forever to use web uninstall. It requires device protocol ${UNINSTALL_PROTOCOL} or later and the stock restore commands.`
      }
      onClick={() => uninstall.mutate()}
    >
      Uninstall
    </Button>
  );
}
