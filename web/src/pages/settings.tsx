// Settings (#516): every setting of the OP-XY's own Settings pages, by its sections, with the device's names and a
// sentence on what each setting and each value does (the spec's: xy-forever SETTINGS). A pick applies at once and the
// OP-XY saves it a moment later, as its own knob does; one it refuses goes back, with the reason in the notice. Mod
// memory only while mods are on, as on the OP-XY.
import type { ReactNode } from 'react';
import { SETTINGS } from 'xy-forever';
import type { SettingName } from 'xy-forever';
import { PageTitle } from '@/components/kit.tsx';
import { RadioGroup, RadioGroupItem } from '@/components/ui/radio-group.tsx';
import { MEMORY, pickMemory, pickSetting, useSettings } from '../settings.ts';

const cap = (text: string): string => text[0]!.toUpperCase() + text.slice(1);
/** The sections in the OP-XY's order, each with its settings. */
const SECTIONS = [...new Set(SETTINGS.map((s) => s.section))].map((section) => ({
  section,
  settings: SETTINGS.filter((s) => s.section === section),
}));

export default function SettingsPage() {
  const { data } = useSettings();
  if (!data) return <PageTitle>Settings</PageTitle>;
  const { device, saved } = data;
  return (
    <div className="flex max-w-[880px] flex-col gap-10" data-testid="settings">
      <PageTitle>Settings</PageTitle>
      {!device && <p className="m-0 text-muted-foreground">Update XY Forever to change its settings from here.</p>}
      {device?.newer && (
        <p role="status" className="m-0 text-primary">
          settings.json is from a newer XY Forever: kept unchanged.
        </p>
      )}
      {device &&
        SECTIONS.map(({ section, settings }) => (
          <Section key={section} name={section}>
            {settings.map((s) => (
              <Setting
                key={s.name}
                name={s.name}
                label={s.label}
                doc={s.doc}
                values={s.values}
                value={device.values[s.name]}
                disabled={device.newer}
                onPick={(v) => void pickSetting(s.name, v)}
              />
            ))}
          </Section>
        ))}
      {saved && (
        <Section name="mods">
          <Setting
            name="memory"
            label={MEMORY.label}
            doc={MEMORY.doc}
            values={MEMORY.values}
            value={saved.expanded ? 1 : 0}
            onPick={(v) => void pickMemory(v === 1)}
          />
        </Section>
      )}
    </div>
  );
}

function Section({ name, children }: { name: string; children: ReactNode }) {
  return (
    <section aria-label={cap(name)} className="flex flex-col">
      <h2 className="m-0 mb-1 text-sm font-normal text-muted-foreground">{cap(name)}</h2>
      {children}
    </section>
  );
}

/** One setting: its name and what it is for, then its values, each with what it does; a pick is sent at once. */
function Setting({
  name,
  label,
  doc,
  values,
  value,
  disabled = false,
  onPick,
}: {
  name: SettingName | 'memory';
  label: string;
  doc: string;
  values: readonly { readonly label: string; readonly doc: string }[];
  value: number;
  disabled?: boolean;
  onPick: (value: number) => void;
}) {
  const id = `setting-${name}`;
  return (
    <div
      data-setting={name}
      className="grid gap-x-10 gap-y-3 border-t border-line py-5 md:grid-cols-[minmax(0,260px)_1fr]"
    >
      <div className="flex flex-col gap-1">
        <h3 id={id} className="m-0 text-xl font-normal text-soft">
          {cap(label)}
        </h3>
        <p className="m-0 text-sm text-muted-foreground">{doc}</p>
      </div>
      <RadioGroup
        aria-labelledby={id}
        value={String(value)}
        disabled={disabled}
        onValueChange={(v) => onPick(Number(v))}
        className="gap-2"
      >
        {values.map((v, i) => (
          <label key={v.label} className="flex cursor-pointer items-start gap-3">
            <RadioGroupItem
              value={String(i)}
              aria-labelledby={`${id}-${i}-name`}
              aria-describedby={`${id}-${i}`}
              className="mt-[5px]"
            />
            <span className="flex flex-col">
              <span id={`${id}-${i}-name`} className={i === value ? 'text-foreground' : 'text-soft'}>
                {cap(v.label)}
              </span>
              <span id={`${id}-${i}`} className="text-sm text-muted-foreground">
                {v.doc}
              </span>
            </span>
          </label>
        ))}
      </RadioGroup>
    </div>
  );
}
