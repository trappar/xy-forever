// The Device page's Custom firmware card: a bare os.ldr added to the OP-XY's firmware list under a name, or replacing
// one added before, here or by `xyf dev --persist` (firmware.ts replaceable). XY Forever starts it exactly as it is
// (library entry kind user: no content packs, mods or content changes while it is the selected firmware). Nothing
// changes what boots next: the owner picks it on the OP-XY's Firmware page. One warning before it is sent; the image
// is checked as the OP-XY checks one it boots (firmware.ts firmwareRefusal).
import { useState } from 'react';
import type { ChangeEvent } from 'react';
import { useQuery } from '@tanstack/react-query';
import { addFirmware, firmwareRefusal, libraryBases, nameRefusal, replaceable } from 'xy-forever-client';
import type { AddedFirmware } from 'xy-forever-client';
import { Button } from '@/components/ui/button.tsx';
import { Card, CardDescription, CardTitle } from '@/components/ui/card.tsx';
import { Input } from '@/components/ui/input.tsx';
import { Bar } from '@/components/checklist.tsx';
import { confirmAction } from '../ask.tsx';
import { device, queryClient, useAction } from '../device.ts';

const WARNING = "XY Forever doesn't check what this firmware does. Only install firmware from someone you trust.";

interface Chosen {
  file: string;
  data: Uint8Array;
  refusal: string | null;
}

export function CustomFirmwareCard() {
  const { data: added } = useQuery({
    queryKey: ['firmware'],
    queryFn: async () => (await libraryBases(device())).filter(replaceable),
    meta: { action: 'list_firmware' },
  });
  const [chosen, setChosen] = useState<Chosen | null>(null);
  const [replace, setReplace] = useState(''); // '': add as new
  const [name, setName] = useState('');
  const [sent, setSent] = useState<number | null>(null);
  const [done, setDone] = useState('');
  const install = useAction(
    'add_firmware',
    async ({ data, target }: { data: Uint8Array; target: { name: string } | { replace: string } }) => {
      if (!(await confirmAction('Install this firmware?', WARNING, 'Install'))) return;
      setDone('');
      setSent(0);
      let result: AddedFirmware;
      try {
        result = await addFirmware(device(), data, target, { onProgress: (n) => setSent(n) });
      } finally {
        setSent(null);
      }
      setChosen(null);
      setName('');
      setReplace('');
      await queryClient.invalidateQueries({ queryKey: ['firmware'] });
      await queryClient.invalidateQueries({ queryKey: ['device'] });
      setDone(
        result.replaced
          ? `${result.name} is replaced: your OP-XY starts the new one the next time it starts ${result.name}.`
          : `${result.name} is on your OP-XY: pick it on its Firmware page.`,
      );
    },
  );
  const pick = async (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0];
    event.target.value = '';
    if (!file) return;
    const data = new Uint8Array(await file.arrayBuffer());
    setChosen({ file: file.name, data, refusal: firmwareRefusal(data) });
    setDone('');
  };
  const nameWhy = replace || !name ? null : nameRefusal(name);
  const ready = chosen && !chosen.refusal && (replace || (name && !nameWhy));
  const replacing = added?.find((entry) => entry.id === replace);
  return (
    <Card data-testid="custom-firmware">
      <CardTitle>Custom firmware</CardTitle>
      <CardDescription>
        Add an OP-XY firmware (an os.ldr) to pick on your OP-XY’s Firmware page. XY Forever starts it exactly as it is:
        while it is the one you pick, no content packs, mods or content changes run.
      </CardDescription>
      <div className="flex flex-wrap items-center gap-2.5">
        <Button asChild>
          <label>
            Choose os.ldr...
            <input type="file" hidden onChange={(e) => void pick(e)} disabled={install.isPending} />
          </label>
        </Button>
        {chosen && (
          <span className="font-mono text-muted-foreground">
            {chosen.file}, {Math.ceil(chosen.data.length / 1024).toLocaleString()} KB
          </span>
        )}
      </div>
      {chosen?.refusal && (
        <p role="alert" className="text-destructive">
          {chosen.file} is not an OP-XY firmware: {chosen.refusal}
        </p>
      )}
      {chosen && !chosen.refusal && (
        <fieldset disabled={install.isPending} className="flex flex-col gap-1.5">
          <label className="flex items-baseline gap-2">
            <input type="radio" name="custom-target" checked={!replace} onChange={() => setReplace('')} />
            Add as new
          </label>
          {!replace && (
            <Input
              aria-label="Name"
              placeholder="As your OP-XY's menu shows it"
              maxLength={47}
              value={name}
              onChange={(e) => setName(e.target.value)}
            />
          )}
          {nameWhy && <p className="text-destructive">{nameWhy}</p>}
          {added?.map((entry) => (
            <label key={entry.id} className="flex items-baseline gap-2">
              <input
                type="radio"
                name="custom-target"
                checked={replace === entry.id}
                onChange={() => setReplace(entry.id)}
              />
              Replace {entry.name}
            </label>
          ))}
        </fieldset>
      )}
      {chosen && !chosen.refusal && (
        <div>
          <Button
            variant="default"
            disabled={!ready || install.isPending}
            onClick={() =>
              install.mutate({ data: chosen.data, target: replacing ? { replace: replacing.id } : { name } })
            }
          >
            {replacing ? `Replace ${replacing.name}` : 'Install'}
          </Button>
        </div>
      )}
      {sent !== null && chosen && <Bar label="Sending to your OP-XY" fraction={sent / chosen.data.length} />}
      <p role="status" data-testid="custom-firmware-status">
        {done}
      </p>
    </Card>
  );
}
