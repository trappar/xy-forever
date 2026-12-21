// Shared by the last install step and Device. The result belongs to this connection. Opening Device
// after setup reuses the check, including one still running when the owner continues.
import { useRef, useState } from 'react';
import { useQuery } from '@tanstack/react-query';
import { backupStockOs, checkRecovery, recoverySupported, supplyRecovery } from 'xy-forever';
import type { Client, RecoveryStatus } from 'xy-forever';
import { ExternalLink } from '@/components/external-link.tsx';
import { OFFICIAL_121_TFW } from '@/install/checks.ts';
import { Button } from '@/components/ui/button.tsx';
import { Progress } from '@/components/ui/progress.tsx';
import { downloadBlob } from '@/lib/download.ts';
import { useConnection } from '@/link/connection.ts';
import { errorText, queryClient, useAction } from '@/link/device.ts';
import { uploadSender } from '@/link/fast-upload.ts';
import { reread } from './data.ts';

const key = ['recovery'];

export function Recovery({ setup = false }: { setup?: boolean }) {
  const client = useConnection((s) => s.client);
  if (!client || !recoverySupported(client)) return null;
  return <RecoveryFiles client={client} setup={setup} />;
}

function RecoveryFiles({ client, setup }: { client: Client; setup: boolean }) {
  const input = useRef<HTMLInputElement>(null);
  const [progress, setProgress] = useState<number | null>(null);
  const [note, setNote] = useState('');
  const check = useQuery({ queryKey: key, queryFn: () => checkRecovery(client) });
  const status = check.data;
  const complete = status?.os && status.content;
  const save = (result: RecoveryStatus) => {
    if (client === useConnection.getState().client) queryClient.setQueryData(key, result);
  };
  const change = useAction(async (action: 'check' | 'backup' | File) => {
    setNote('');
    setProgress(null);
    if (action === 'check') {
      save(await checkRecovery(client, { refresh: true }));
    } else if (action === 'backup') {
      const bytes = await backupStockOs(client);
      downloadBlob(new Blob([bytes as BlobPart]), 'opxy-1.2.1.ldr');
      setNote('OS backup downloaded. Keep your original 1.2.1 .tfw for the factory files.');
    } else {
      const data = new Uint8Array(await action.arrayBuffer());
      const result = await supplyRecovery(client, data, {
        sender: await uploadSender(),
        onProgress: (done, total) => setProgress(total ? (100 * done) / total : null),
        onCheck: () => setProgress(null),
      });
      if (result.queued) {
        setNote('Recovery file queued. Restart your OP-XY to unpack it, then check again.');
      } else {
        save(result.status);
        setNote(
          result.status.os
            ? 'OS backup verified. To boot an OS, add it on the Firmware page.'
            : 'Your OP-XY could not keep this backup.',
        );
      }
      await reread('space', 'firmware');
    }
  });
  const pending = check.isFetching || change.isPending;
  const missing =
    !status?.os && !status?.content ? 'OS 1.2.1 and its factory files' : !status.os ? 'OS 1.2.1' : 'the factory files';
  return (
    <section
      data-testid="recovery"
      aria-label="Stock recovery"
      className="flex flex-col gap-2 border-t border-line pt-4"
    >
      <div role="status" className="flex flex-col gap-1">
        <span className={status && !complete ? 'text-primary' : 'text-foreground'}>
          {check.isFetching
            ? 'Checking stock recovery…'
            : !status
              ? 'Stock recovery unchecked'
              : complete
                ? 'Stock recovery ready'
                : 'Stock recovery incomplete'}
        </span>
        {status && !complete && (
          <p className="m-0 max-w-[68ch] text-sm text-soft">
            Missing {missing}. Without these files, uninstall can’t fully restore your OP-XY to stock. You can continue
            and add the original 1.2.1 .tfw {setup ? 'now or later on Device' : 'here'}.
            {!status.os && ' An OS-only .ldr backup is also accepted for recovery.'} Files go directly to your OP-XY.
          </p>
        )}
        {complete && !setup && (
          <p className="m-0 text-sm text-soft">
            OS 1.2.1 and its factory files verified. An OS backup excludes factory files. Keep your original .tfw.
          </p>
        )}
        {check.isError && <span className="text-sm text-soft">You can continue and check again later.</span>}
        {change.isPending && (
          <span className="text-sm">
            {change.variables === 'check'
              ? 'Checking recovery…'
              : change.variables === 'backup'
                ? 'Reading OS 1.2.1…'
                : 'Checking and sending recovery file…'}
          </span>
        )}
        {change.isPending && progress !== null && (
          <Progress label="Sending recovery file" value={progress} className="h-1" />
        )}
        {change.error && <span className="text-sm text-primary">{errorText(change.error)}</span>}
        {note && <span className="text-sm text-soft">{note}</span>}
      </div>
      {(!setup || !complete) && !check.isFetching && (
        <div className="flex flex-wrap items-center gap-2">
          {!complete && (
            <>
              <input
                ref={input}
                type="file"
                hidden
                accept=".tfw,.ldr"
                aria-label="Stock recovery file"
                onChange={(e) => {
                  const file = e.target.files?.[0];
                  e.target.value = '';
                  if (file) change.mutate(file);
                }}
              />
              <Button size="sm" disabled={pending} onClick={() => input.current?.click()}>
                Add recovery file
              </Button>
            </>
          )}
          {status?.os && (
            <Button size="sm" disabled={pending} onClick={() => change.mutate('backup')}>
              Back up OS 1.2.1
            </Button>
          )}
          <Button size="sm" variant="ghost" disabled={pending} onClick={() => change.mutate('check')}>
            Check again
          </Button>
          {!complete && (
            <ExternalLink
              className="text-sm text-soft underline underline-offset-4 hover:text-foreground"
              href={OFFICIAL_121_TFW}
              newTab
            >
              Download 1.2.1 .tfw from teenage engineering
            </ExternalLink>
          )}
        </div>
      )}
    </section>
  );
}
