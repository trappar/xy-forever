// Device: the startup firmware and the XY Forever build at a glance, with the Update offer (the
// pinned release, or the site's canary while its switch is on, kept in this browser) and its progress; the content
// state only when it needs repair; Uninstall (restores stock OS 1.2.1, or the previous OS without a verified stock
// copy, then the app goes to Install). An OP-XY whose XY Forever is older than this site: its update alone (nothing
// else is read from it). The dot figure is the page's backdrop.
import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { useIsFetching, useIsMutating, useQuery } from '@tanstack/react-query';
import { previewRestore, RestoreUnavailable, type DeviceInfo } from 'xy-forever';
import { Button } from '@/components/ui/button.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { RecoveryOffer, type RestoreOffer } from '@/manage/recovery.tsx';
import { Dialog, DialogContent } from '@/components/ui/dialog.tsx';
import { startupName } from '@/manage/startup.ts';
import { DotField } from '@/components/dot-field.tsx';
import { PageTitle, Switch } from '@/components/kit.tsx';
import { useCanary } from '@/components/channel-choice.tsx';
import { cn } from '@/lib/utils.ts';
import { confirmAction } from '@/app/ask.tsx';
import { useFrom } from '@/app/back.tsx';
import { notice } from '@/app/notice.ts';
import { useConnection } from '@/link/connection.ts';
import { foundPacksChanged, useLibrary, withoutReads } from '@/manage/data.ts';
import { reread } from '@/manage/shown.ts';
import { device, errorText, readText, useAction } from '@/link/device.ts';
import { channelOf, fetchAhead, pinned, releaseName, validPin } from '@/install/release.ts';
import type { Channel, ReleasePin } from '@/install/release.ts';
import { CONTENT_STATE, CONTENT_STATE_OLD, contentText } from '@/manage/model.ts';
import { navigatePath, sentHere } from '@/app/routing.ts';
import { confirmStockBoot, leavesNothing, uninstallWarning, uninstallXyf } from '@/manage/uninstall.ts';
import { UPDATE_STEPS, updateOffer, updateXyf, upToDateNote } from '@/manage/update.ts';
import type { UpdateStep } from '@/manage/update.ts';

async function loadDevice({ signal }: { signal: AbortSignal }) {
  const c = device();
  const info = await c.status({ signal });
  const content = await readText(c, CONTENT_STATE, signal);
  const old = content === null && (await readText(c, CONTENT_STATE_OLD, signal)) !== null;
  return { info, content: contentText(content, old) };
}

/** Work under way at the foot of the page: its title, a bar (fraction null: no measure) and a line under it. */
interface Work {
  title: string;
  fraction: number | null;
  line: string;
}

export default function DevicePage() {
  const outdated = useConnection((s) => s.outdated);
  const from = useFrom();
  const client = useConnection((s) => s.client);
  const { data } = useQuery({ queryKey: ['device'], queryFn: loadDevice, enabled: !outdated });
  const lib = useLibrary(!outdated).data;
  // the hello this page read, else the connection's (outdated: nothing is read, and through an update's restart)
  const info = data?.info ?? client?.info;
  const [work, setWork] = useState<Work | null>(null);
  const [facts, setFacts] = useState<HTMLElement | null>(null);
  // the content state only when something is wrong with it (a switch that did not finish, an unknown record)
  const repair = data && !/^(Official content|Content installed)/.test(data.content) ? data.content : null;
  return (
    <div className="absolute inset-0 flex flex-col overflow-y-auto px-[clamp(20px,5vw,64px)] pt-14 pb-6">
      <DotField quiet={facts} />
      <PageTitle>Device</PageTitle>
      <div ref={setFacts} className="mt-auto">
        {data && !work && !outdated && (
          <div className="absolute top-6 right-8">
            <UninstallButton onWork={setWork} />
          </div>
        )}
        {info && (
          <div id="device-facts" className="relative flex max-w-[960px] flex-col gap-5">
            <div className="flex flex-col gap-4">
              {outdated ? (
                <p data-testid="outdated" className="m-0 max-w-[640px] text-xl">
                  {from
                    ? `${from.name} needs a newer XY Forever. After the update, you go back to ${from.name}.`
                    : 'Your OP-XY has an older XY Forever than this site needs. To manage your OP-XY here, update XY Forever.'}
                </p>
              ) : (
                <div data-testid="startup" className="flex flex-col gap-1">
                  <span className="text-muted-foreground">Startup</span>
                  <OneLine
                    data-fact="boots"
                    className="text-[clamp(48px,7vw,88px)] leading-none tracking-[-0.035em]"
                    text={startupName(lib)}
                  />
                </div>
              )}
            </div>
            {repair && (
              <p data-testid="content-state" role="status" className="m-0 text-primary">
                {repair}
              </p>
            )}
            <div className="min-h-[64px] border-t border-line pt-4">
              {work ? <WorkLine work={work} /> : null}
              <div className={cn(work && 'hidden')}>
                <UpdateRow info={info} onWork={setWork} />
              </div>
            </div>
          </div>
        )}
      </div>
    </div>
  );
}

/** text on one line, as large as its class makes it or smaller: scaled down to the width it has, never wrapped or
 * cut (a long firmware name). */
function OneLine({ text, className, ...rest }: { text: string; className: string; 'data-fact'?: string }) {
  const ref = useRef<HTMLSpanElement>(null);
  useLayoutEffect(() => {
    const line = ref.current;
    if (!line?.parentElement) return;
    let width = 0;
    let frame = 0;
    const fit = (): void => {
      width = line.clientWidth;
      if (!width) return;
      line.style.fontSize = '';
      const natural = line.scrollWidth;
      if (natural > width) line.style.fontSize = `${(parseFloat(getComputedStyle(line).fontSize) * width) / natural}px`;
    };
    fit();
    document.fonts.addEventListener('loadingdone', fit);
    // Fitting changes the parent's height. Ignore that notification and write outside the layout pass.
    // The viewport font can also outgrow a heading that's already at its maximum width.
    const watch = new ResizeObserver(() => {
      if (line.clientWidth === width && line.scrollWidth <= width) return;
      cancelAnimationFrame(frame);
      frame = requestAnimationFrame(fit);
    });
    watch.observe(line.parentElement);
    return () => {
      watch.disconnect();
      cancelAnimationFrame(frame);
      document.fonts.removeEventListener('loadingdone', fit);
    };
  }, [text]);
  return (
    <span ref={ref} {...rest} className={cn('block whitespace-nowrap', className)}>
      {text}
    </span>
  );
}

function WorkLine({ work }: { work: Work }) {
  return (
    <section aria-label={work.title} aria-live="polite" className="flex flex-col gap-3" data-testid="work">
      <span className="text-xl">{work.title}</span>
      <Progress label={work.title} value={progressPercent(work.fraction)} className="h-1" />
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

/** The step's words under the bar: what to do while the OP-XY does not come back, its silence, or the step. */
const stepLine = (step: UpdateStep, silentMs: number): string =>
  step.waiting ??
  (silentMs > 2000
    ? `Your OP-XY stopped answering ${Math.floor(silentMs / 1000)} s ago. Keep it connected. This page waits for it.`
    : `${UPDATE_STEPS[Math.min(step.step, UPDATE_STEPS.length - 1)]}${step.detail ? `: ${step.detail}` : ''}`);

const workOf = (release: ReleasePin, step: UpdateStep, silentMs: number): Work => ({
  title: `Updating to ${releaseName(release)}`,
  fraction: (step.step + (step.fraction ?? 0)) / UPDATE_STEPS.length,
  line: stepLine(step, silentMs),
});

/** XY Forever's version (and which build, when not the release), the Update offer of the chosen channel, and the
 * Canary/Preview switch (shown only when the site offers one). */
function UpdateRow({ info, onWork }: { info: DeviceInfo; onWork: (work: Work | null) => void }) {
  const stable = pinned();
  const canary = useCanary();
  const [savedChannel, setSavedChannel] = useState<string | null>(() => stored(() => localStorage, CHANNEL));
  const [result, setResult] = useState(() => {
    // reloaded mid-update: the OP-XY's image now says whether it took the chosen one
    const pending = pendingUpdate();
    if (!pending) return '';
    return info.image === pending.image
      ? `${releaseName(pending)} now runs on your OP-XY.`
      : `The update to ${releaseName(pending)} (image ${pending.image}) didn't finish. Your OP-XY runs image ${info.image ?? 'unknown'}.`;
  });
  // Push progress straight to DevicePage (like UninstallButton) instead of bouncing through a step state + useEffect,
  // which could trip React's nested-update limit when rapid stage/bootInstall progress frames arrive back-to-back.
  const currentStep = useRef<{ release: ReleasePin; step: UpdateStep } | null>(null);
  const lastSign = useRef(0);
  const update = useAction(async (release: ReleasePin) => {
    stored(() => sessionStorage, PENDING, JSON.stringify(release)); // kept fixed through a reload
    setResult('');
    // silence counts while the OP-XY itself works: sending and writing (the restart has its own words)
    const timer = setInterval(() => {
      const cur = currentStep.current;
      if (!cur || (cur.step.step !== 1 && cur.step.step !== 2)) return;
      const silentMs = Date.now() - lastSign.current;
      if (silentMs > 2000) onWork(workOf(cur.release, cur.step, silentMs));
    }, 500);
    const { outdated } = useConnection.getState();
    let running: DeviceInfo;
    try {
      running = await updateXyf(
        device(),
        release,
        stable,
        (s) => {
          currentStep.current = { release, step: s };
          onWork(workOf(release, s, 0));
        },
        undefined,
        {
          alive: () => {
            lastSign.current = Date.now();
          },
        },
      );
    } catch (error) {
      setResult(errorText(error)); // here, where it was asked for (the notice says it too)
      throw error;
    } finally {
      clearInterval(timer);
      currentStep.current = null;
      stored(() => sessionStorage, PENDING, null);
      onWork(null);
    }
    // the restarted OP-XY's own answers: what the row offers next comes from its image, never from this action
    useConnection.setState({ outdated: running.outdated });
    foundPacksChanged();
    await reread('device', 'firmware', 'packs', 'space', 'files');
    setResult(`${releaseName(release)} now runs on your OP-XY.`);
    if (outdated && sentHere()) useConnection.setState({ ready: 'updated' }); // what the other site needed
  });
  const offered = canary ? channelOf(canary) : null;
  const isPreview = offered === 'preview';
  const useOffered = isPreview ? savedChannel !== 'stable' : savedChannel === 'canary';
  const target = useOffered && canary ? canary : stable;
  const offer = target && updateOffer(info, target, stable);
  const ready = offer === 'update' && canary !== undefined; // (undefined: the site's canary not read yet)
  useEffect(() => {
    if (ready && target) fetchAhead(target);
  }, [ready, target]);
  if (!stable || !target) return null;
  const choose = (on: boolean): void => {
    const next: Channel = on ? (offered && offered !== 'stable' ? offered : 'canary') : 'stable';
    setSavedChannel(next);
    stored(() => localStorage, CHANNEL, next);
    update.reset(); // a new choice: the last update's outcome no longer applies
    setResult('');
  };
  // which build runs, when it is not the release its version names (the release is the build): a canary, preview or dev build
  const build =
    info.image && info.image === stable.image
      ? null
      : canary && info.image === canary.image
        ? `${isPreview ? 'preview' : 'canary'} ${canary.commit!.slice(0, 7)}`
        : !info.image || info.image === 'unknown' || info.version === stable.version
          ? 'dev build'
          : null;
  return (
    <section aria-label="XY Forever" className="flex flex-col gap-3">
      <div className="flex flex-wrap items-center gap-x-7 gap-y-4">
        <span className="text-xl">
          XY Forever{' '}
          <span data-fact="version" data-image={info.image ?? ''}>
            {info.version ?? 'unknown'}
          </span>
          {build && (
            <span data-testid="running-build" className="ml-3 text-base text-muted-foreground">
              {build}
            </span>
          )}
        </span>
        {offer ? (
          <>
            {(channelOf(target) !== 'stable' || offer === 'update') && (
              <span className="text-primary" data-testid="update-offer">
                {channelOf(target) !== 'stable'
                  ? `${channelOf(target) === 'preview' ? 'Preview' : 'Canary'} ${target.version} (${target.commit?.slice(0, 7) ?? target.image}) ready`
                  : `${target.version} ready`}
              </span>
            )}
            <Button variant="default" disabled={update.isPending} onClick={() => update.mutate(target)}>
              {channelOf(target) === 'stable' && offer === 'switch' ? `Switch to stable ${target.version}` : 'Update'}
            </Button>
          </>
        ) : (
          <span className="text-muted-foreground" data-testid="update-none">
            {upToDateNote(info, target, stable)}
          </span>
        )}
        {canary && (
          <Switch
            on={useOffered}
            onChange={choose}
            disabled={update.isPending}
            label={isPreview ? 'Preview build' : 'Canary builds'}
          >
            {isPreview ? 'Preview build' : 'Canary builds'}
          </Switch>
        )}
      </div>
      {useOffered && canary && (
        <p className="m-0 max-w-[640px] text-sm text-muted-foreground">
          {isPreview
            ? 'Preview is the build in this preview deployment, not the tip of main. For normal use, select Stable.'
            : 'Canary is a build of the latest change to XY Forever’s main branch. It passed the automatic checks, but nobody reviewed it for release. For normal use, select Stable.'}
        </p>
      )}
      <p role="status" data-testid="update-status" className="m-0 text-muted-foreground empty:hidden">
        {result}
      </p>
    </section>
  );
}

function UninstallButton({ onWork }: { onWork: (work: Work | null) => void }) {
  // Both commands use the device's one job slot. Wait for stock verification to finish.
  const checking = useIsFetching({ queryKey: ['recovery'] }) > 0;
  const [offer, setOffer] = useState<RestoreOffer | null>(null);
  const busy = useIsMutating() > 0;
  const run = async (resume: RestoreOffer | null): Promise<void> => {
    const client = device();
    if (resume && resume.client !== client) return;
    let choice = resume?.choice ?? null;
    if (!choice) {
      const waiting = setTimeout(
        () => notice('Checking what your OP-XY can restore. This can take a few minutes.', 'busy'),
        1000,
      );
      try {
        choice = await previewRestore(client);
        if (choice && (choice.target !== 'stock' || !choice.content)) {
          setOffer({ client, choice, os: choice.os, content: choice.content });
          return;
        }
      } catch (error) {
        if (!(error instanceof RestoreUnavailable)) throw error;
        setOffer({ client, choice: null, os: error.os, content: error.content });
        return;
      } finally {
        clearTimeout(waiting);
        notice('');
      }
    }
    const warning = uninstallWarning(choice, leavesNothing(client.info.proto));
    if (device() !== client || !(await confirmAction('Uninstall XY Forever?', warning, 'Uninstall'))) return;
    if (device() !== client) throw new Error('The connection to your OP-XY changed. To check again, select Uninstall.');
    useConnection.setState({ uninstalling: true });
    let restoredOs: string | null;
    try {
      const { serial, completed, os } = await uninstallXyf(
        client,
        (label, fraction) => onWork({ title: 'Uninstalling XY Forever', fraction, line: label }),
        choice,
      );
      const restarted = await confirmStockBoot(serial, () =>
        confirmAction(
          `Did your OP-XY start ${os ?? 'the OS that it restored'}?`,
          completed
            ? 'Your OP-XY restored its firmware. Continue when you see its usual instrument screen.'
            : 'The browser lost the connection during the uninstall. Look at the progress on your OP-XY. It finishes and restarts. Continue when you see its usual instrument screen.',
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
  };
  const uninstall = useAction((resume: RestoreOffer | null) => withoutReads(() => run(resume)));
  return (
    <>
      <Button
        variant="ghost"
        aria-label="Uninstall XY Forever"
        disabled={uninstall.isPending || checking}
        onClick={() => uninstall.mutate(null)}
      >
        {uninstall.isPending ? 'Checking files…' : 'Uninstall'}
      </Button>
      {offer && (
        <Dialog open onOpenChange={(open) => !open && !busy && setOffer(null)}>
          <DialogContent
            className="max-h-[calc(100dvh-2rem)] overflow-y-auto sm:max-w-[520px]"
            aria-describedby={undefined}
          >
            <RecoveryOffer
              setup={false}
              client={offer.client}
              status={offer}
              choice={offer.choice}
              close={() => setOffer(null)}
              review={(choice) => {
                setOffer(null);
                uninstall.mutate({ ...offer, choice });
              }}
            />
          </DialogContent>
        </Dialog>
      )}
    </>
  );
}
