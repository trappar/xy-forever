// Device: build, what is running, what boots next, the saved mods, the content state; Update when a newer pinned
// release exists, or the site's canary (#301: the owner's channel choice, kept in this browser), Custom firmware (an
// os.ldr added to the OP-XY's firmware list: components/custom-firmware.tsx), and Uninstall
// (restores stock OS 1.2.1, or the previous OS without a verified stock copy, then the app goes to Install).
import { useEffect, useState } from 'react';
import type { ReactNode } from 'react';
import { useQuery } from '@tanstack/react-query';
import type { DeviceInfo } from 'xy-forever-client';
import { Button } from '@/components/ui/button.tsx';
import { Card, CardTitle } from '@/components/ui/card.tsx';
import { PageHeader } from '@/components/page-header.tsx';
import { ChannelChoice, ReleaseIdentity, useCanary } from '@/components/channel-choice.tsx';
import { confirmAction } from '../ask.tsx';
import { bugReport } from '../bug-report.ts';
import { modsOn } from '../flags.ts';
import { useConnection } from '../connection.ts';
import { device, queryClient, readText, savedConfig, useAction } from '../device.ts';
import { channelOf, pinned, releaseName, validPin } from '../install/release.ts';
import type { Channel, ReleasePin } from '../install/release.ts';
import { CONTENT_STATE, CONTENT_STATE_OLD, configText, contentText, modeText } from '../model.ts';
import { navigatePath } from '../routing.ts';
import { UNINSTALL_PROTOCOL, confirmStockBoot, uninstallAvailable, uninstallXyf } from '../uninstall.ts';
import { UPDATE_STEPS, updateAvailable, updateXyf } from '../update.ts';
import type { UpdateStep } from '../update.ts';
import { Bar, Tick, Ticks, useNow } from '@/components/checklist.tsx';
import { CustomFirmwareCard } from '@/components/custom-firmware.tsx';

async function loadDevice() {
  const c = device();
  const info = await c.status();
  bugReport.updateStatus(info);
  const state = await c.readState();
  let boots = 'No default set: the menu decides at power-on.';
  if (state?.default) {
    const entry = await c.libraryEntry(state.default).catch(() => ({}) as Record<string, string>);
    boots = `${entry['name'] ?? state.default}${entry['version'] ? ` ${entry['version']}` : ''} (library entry ${state.default})`;
  }
  let saved: string | null = null; // #393: the saved mods only while mods are on
  if (modsOn()) {
    const { config, error } = await savedConfig(c);
    saved = config === undefined ? `Could not read the saved configuration (${error}).` : configText(config);
  }
  const content = await readText(c, CONTENT_STATE);
  const old = content === null && (await readText(c, CONTENT_STATE_OLD)) !== null;
  return {
    info,
    boots,
    saved,
    content: contentText(content, old),
  };
}

export default function DevicePage() {
  const { data, refetch, isFetching } = useQuery({
    queryKey: ['device'],
    queryFn: loadDevice,
    meta: { action: 'refresh_status' },
  });
  return (
    <section>
      <PageHeader title="Device">What the OP-XY reports right now.</PageHeader>
      {data && (
        <>
          <Card>
            <dl id="device-facts" className="grid grid-cols-[max-content_1fr] gap-x-[22px] gap-y-2">
              <Fact name="XY Forever" fact="version">
                {data.info.version ?? 'unknown'}
              </Fact>
              <Fact name="Image" fact="image">
                {data.info.image ?? 'unknown'}
              </Fact>
              <Fact name="Running">{modeText(data.info.mode)}</Fact>
              <Fact name="Boots next" fact="boots">
                {data.boots}
              </Fact>
              {data.saved !== null && <Fact name="Saved mods">{data.saved}</Fact>}
              <Fact name="Content">{data.content}</Fact>
              <Fact name="Protocol">
                <span className="text-muted-foreground">
                  {data.info.proto}
                  {data.info.dev ? ', developer build' : ''}
                </span>
              </Fact>
            </dl>
          </Card>
          <div className="mb-4">
            <Button disabled={isFetching} onClick={() => void refetch()}>
              Refresh
            </Button>
          </div>
          <UpdateCard info={data.info} />
          <CustomFirmwareCard />
          <UninstallCard info={data.info} />
        </>
      )}
    </section>
  );
}

const Fact = ({ name, fact, children }: { name: string; fact?: string; children: ReactNode }) => (
  <>
    <dt className="text-muted-foreground">{name}</dt>
    <dd data-fact={fact}>{children}</dd>
  </>
);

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

function UpdateCard({ info }: { info: DeviceInfo }) {
  const stable = pinned();
  const canary = useCanary();
  const [channel, setChannel] = useState<Channel>(() =>
    stored(() => localStorage, CHANNEL) === 'canary' ? 'canary' : 'stable',
  );
  const [progress, setProgress] = useState(() => {
    // reloaded mid-update: the OP-XY's image now says whether it took the chosen one
    const pending = pendingUpdate();
    if (!pending) return '';
    return info.image === pending.image
      ? `${releaseName(pending)} is running in the menu.`
      : `The update to ${releaseName(pending)} (image ${pending.image}) did not finish: your OP-XY runs image ${info.image ?? 'unknown'}.`;
  });
  const target = channel === 'canary' && canary ? canary : stable;
  const [step, setStep] = useState<UpdateStep | null>(null);
  const [lastSign, setLastSign] = useState(0); // the OP–XY's last sign of life while it works (#283)
  const update = useAction('update_xy_forever', async (release: ReleasePin) => {
    stored(() => sessionStorage, PENDING, JSON.stringify(release)); // kept fixed through a reload
    setProgress('');
    try {
      bugReport.updateStatus(
        await updateXyf(device(), release, stable, setStep, undefined, { alive: () => setLastSign(Date.now()) }),
      );
    } catch (error) {
      setProgress('');
      throw error;
    } finally {
      stored(() => sessionStorage, PENDING, null);
    }
    setStep({ step: UPDATE_STEPS.length, fraction: null, detail: '' });
    // the restarted OP-XY's own answers: what the card offers next comes from its image, never from this action
    await queryClient.invalidateQueries({ queryKey: ['device'] });
    setProgress(`${releaseName(release)} is running in the menu.`);
  });
  // silence counts while the OP–XY itself works: sending and writing (the restart has its own words)
  const working = update.isPending && step !== null && (step.step === 1 || step.step === 2);
  const now = useNow(500, working);
  useEffect(() => {
    if (!update.isPending) stored(() => sessionStorage, PENDING, null); // confirmed above
  }, [update.isPending]);
  if (!stable || !target) return null;
  // what to offer: the chosen channel's image against the running one (info, re-read after an update)
  const allowed = updateAvailable(info, target, stable);
  if (!canary && !allowed && !progress) return null;
  const choose = (next: Channel): void => {
    setChannel(next);
    stored(() => localStorage, CHANNEL, next);
    update.reset(); // a new choice: the last update's outcome and progress no longer apply
    setProgress('');
    setStep(null);
  };
  return (
    <Card>
      <CardTitle>{allowed ? `${releaseName(target)} is available` : 'XY Forever updates'}</CardTitle>
      {canary && (
        <ChannelChoice stable={stable} canary={canary} value={channel} onChange={choose} disabled={update.isPending} />
      )}
      {allowed && <ReleaseIdentity release={target} />}
      {allowed && target.notes && <p>{target.notes}</p>}
      {!allowed && !update.isPending && (
        <p data-testid="update-none" className="text-muted-foreground">
          {info.image === target.image
            ? `Your OP-XY runs ${releaseName(target)}.`
            : `${releaseName(target)} is not an update for your OP-XY.`}
        </p>
      )}
      {allowed && (
        <div>
          <Button variant="default" disabled={update.isPending} onClick={() => update.mutate(target)}>
            Update to {channelOf(target) === 'canary' ? releaseName(target) : target.version}
          </Button>
        </div>
      )}
      {step && (update.isPending || update.isError || step.step === UPDATE_STEPS.length) && (
        <div data-testid="update-steps" className="flex flex-col gap-2">
          <Ticks>
            {UPDATE_STEPS.map((label, i) => (
              <Tick key={label} ok={i < step.step}>
                {label}
              </Tick>
            ))}
          </Ticks>
          {update.isPending && step.step < UPDATE_STEPS.length && (
            <Bar
              label={UPDATE_STEPS[step.step]!}
              fraction={step.fraction}
              detail={step.detail || undefined}
              silentMs={working ? now - lastSign : 0}
            />
          )}
          {update.isPending && step.waiting && (
            <p data-testid="update-waiting" className="font-medium">
              {step.waiting}
            </p>
          )}
        </div>
      )}
      <p role="status" data-testid="update-status">
        {progress}
      </p>
    </Card>
  );
}

function UninstallCard({ info }: { info: DeviceInfo }) {
  const [progress, setProgress] = useState<{ label: string; fraction: number | null } | null>(null);
  const uninstall = useAction('uninstall_xy_forever', async () => {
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
        setProgress({ label, fraction }),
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
      setProgress(null);
    }
    useConnection.setState({ client: null, installed: false, restoredOs });
    navigatePath('/install', { replace: true });
  });
  return (
    <Card>
      <CardTitle>Uninstall</CardTitle>
      {uninstallAvailable(info) ? (
        <>
          <div>
            <Button variant="danger" disabled={uninstall.isPending} onClick={() => uninstall.mutate()}>
              Uninstall XY Forever
            </Button>
          </div>
          {progress && (
            <div data-testid="uninstall-progress">
              <Bar label={progress.label} fraction={progress.fraction} />
            </div>
          )}
        </>
      ) : (
        <p>
          Update XY Forever to use web uninstall. It requires device protocol {UNINSTALL_PROTOCOL} or later and the
          stock restore commands.
        </p>
      )}
    </Card>
  );
}
