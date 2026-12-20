// Device (#457): the firmware that boots next and the XY Forever build at a glance, with the Update offer (#301: the
// pinned release, or the site's canary while its switch is on, kept in this browser) and its progress; the content
// state only when it needs repair; Uninstall (restores stock OS 1.2.1, or the previous OS without a verified stock
// copy, then the app goes to Install). The dot figure is the page's backdrop.
import { useLayoutEffect, useRef, useState } from 'react';
import { useQuery } from '@tanstack/react-query';
import { Link } from '@tanstack/react-router';
import type { DeviceInfo } from 'xy-forever-client';
import { Button } from '@/components/ui/button.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { bootsNext } from '@/boots-next.ts';
import { DotField } from '@/components/dot-field.tsx';
import { PageTitle, Switch } from '@/components/kit.tsx';
import { useCanary } from '@/components/channel-choice.tsx';
import { cn } from '@/lib/utils.ts';
import { confirmAction } from '../ask.tsx';
import { useConnection } from '../connection.ts';
import { reread, useLibrary, usePacksOn } from '../data.ts';
import { device, errorText, readText, useAction } from '../device.ts';
import { channelOf, pinned, releaseName, validPin } from '../install/release.ts';
import type { Channel, ReleasePin } from '../install/release.ts';
import { CONTENT_STATE, CONTENT_STATE_OLD, contentText } from '../model.ts';
import { navigatePath } from '../routing.ts';
import { UNINSTALL_PROTOCOL, confirmStockBoot, uninstallAvailable, uninstallXyf } from '../uninstall.ts';
import { UPDATE_STEPS, updateOffer, updateXyf, upToDateNote } from '../update.ts';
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
  const [facts, setFacts] = useState<HTMLElement | null>(null);
  // the content state only when something is wrong with it (a switch that did not finish, an unknown record)
  const repair = data && !/^(Official content|Mod content installed)/.test(data.content) ? data.content : null;
  return (
    <div className="absolute inset-0 flex flex-col justify-end overflow-hidden px-[clamp(20px,5vw,64px)] pt-14 pb-16">
      <DotField quiet={facts} />
      <PageTitle>Device</PageTitle>
      {data && !work && (
        <div className="absolute top-6 right-8">
          <UninstallButton info={data.info} onWork={setWork} />
        </div>
      )}
      {data && (
        <div id="device-facts" ref={setFacts} className="relative flex max-w-[760px] flex-col gap-7">
          <div className="flex flex-col gap-4">
            <Link
              to="/manage/firmware/"
              data-testid="to-firmware"
              className="group flex flex-col gap-1 text-foreground no-underline hover:text-foreground"
            >
              <span className="text-muted-foreground">
                Boots next{' '}
                <span
                  aria-hidden
                  className="inline-block transition-transform group-hover:translate-x-1 group-hover:text-primary"
                >
                  →
                </span>
              </span>
              <OneLine
                data-fact="boots"
                className="text-[clamp(48px,7vw,88px)] leading-none tracking-[-0.035em]"
                text={bootsNext(lib)}
              />
            </Link>
            <PacksLine />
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

/** The packs on, a way to Content. */
function PacksLine() {
  const packs = usePacksOn();
  if (!packs) return null;
  return (
    <Link
      to="/manage/content/"
      data-testid="to-content"
      className="group w-fit text-muted-foreground no-underline hover:text-foreground"
    >
      {packs.on} content {packs.on === 1 ? 'pack' : 'packs'} on{' '}
      <span
        aria-hidden
        className="inline-block transition-transform group-hover:translate-x-1 group-hover:text-primary"
      >
        →
      </span>
    </Link>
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

/** The step's words under the bar: what to do while the OP–XY does not come back, its silence, or the step. */
const stepLine = (step: UpdateStep, silentMs: number): string =>
  step.waiting ??
  (silentMs > 2000
    ? `Your OP–XY stopped answering ${Math.floor(silentMs / 1000)} s ago. Keep it connected: this page waits.`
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
      ? `${releaseName(pending)} is running in the menu.`
      : `The update to ${releaseName(pending)} (image ${pending.image}) did not finish: your OP-XY runs image ${info.image ?? 'unknown'}.`;
  });
  // Push progress straight to DevicePage (like UninstallButton) instead of bouncing through a step state + useEffect,
  // which could trip React's nested-update limit when rapid stage/bootInstall progress frames arrive back-to-back.
  const currentStep = useRef<{ release: ReleasePin; step: UpdateStep } | null>(null);
  const lastSign = useRef(0);
  const update = useAction(async (release: ReleasePin) => {
    stored(() => sessionStorage, PENDING, JSON.stringify(release)); // kept fixed through a reload
    setResult('');
    // silence counts while the OP–XY itself works: sending and writing (the restart has its own words)
    const timer = setInterval(() => {
      const cur = currentStep.current;
      if (!cur || (cur.step.step !== 1 && cur.step.step !== 2)) return;
      const silentMs = Date.now() - lastSign.current;
      if (silentMs > 2000) onWork(workOf(cur.release, cur.step, silentMs));
    }, 500);
    try {
      await updateXyf(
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
    await reread('device', 'firmware', 'packs', 'space');
    setResult(`${releaseName(release)} is running in the menu.`);
  });
  if (!stable) return null;
  const offered = canary ? channelOf(canary) : null;
  const isPreview = offered === 'preview';
  const useOffered = isPreview ? savedChannel !== 'stable' : savedChannel === 'canary';
  const target = useOffered && canary ? canary : stable;
  const offer = updateOffer(info, target, stable);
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
      </div>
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
      {useOffered && canary && (
        <p className="m-0 max-w-[640px] text-sm text-muted-foreground">
          {isPreview
            ? 'Preview is the build included with this preview deployment, not the tip of main. Choose Stable for everyday use.'
            : 'Canary is a build of the latest change to XY Forever’s main branch. It has passed the automated checks but not a release review. Choose Stable for everyday use.'}
        </p>
      )}
      <p role="status" data-testid="update-status" className="m-0 text-muted-foreground empty:hidden">
        {result}
      </p>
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
