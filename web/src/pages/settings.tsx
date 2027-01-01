// Settings: every setting of the OP-XY's own Settings pages, by its sections, with the device's names and a few
// words on what each value does (the spec's: xy-forever SETTINGS); none where the name says it all (the screen saver's
// minutes, in one row), and a line under a name only where it needs one (the spec's note: Workspaces). On comes before
// Off here (the device lists Off first: a display choice). A pick applies at once and the OP-XY saves it a moment
// later, as its own knob does; one it refuses goes back, with the reason in the notice.
import type { ReactNode } from 'react';
import { SETTINGS, tutorialSupported } from 'xy-forever';
import type { SettingName } from 'xy-forever';
import { PageTitle, Reading } from '@/components/kit.tsx';
import { Button } from '@/components/ui/button.tsx';
import { RadioGroup, RadioGroupItem } from '@/components/ui/radio-group.tsx';
import { useConnection } from '@/link/connection.ts';
import { pickSetting, useSettings } from '@/manage/settings.ts';
import { startTutorial } from '@/tutorial/page.ts';

const cap = (text: string): string => text[0]!.toUpperCase() + text.slice(1);
/** The sections in the OP-XY's order, each with its settings. */
const SECTIONS = [...new Set(SETTINGS.map((s) => s.section))].map((section) => ({
  section,
  settings: SETTINGS.filter((s) => s.section === section),
}));

export default function SettingsPage() {
  const settingsQuery = useSettings();
  const { data } = settingsQuery;
  const teaches = useConnection((s) => s.client !== null && tutorialSupported(s.client));
  if (!data)
    return (
      <>
        <PageTitle>Settings</PageTitle>
        <Reading query={settingsQuery} what="the settings" />
      </>
    );
  return (
    <div className="flex max-w-[880px] flex-col gap-10" data-testid="settings">
      <PageTitle>Settings</PageTitle>
      {data.newer && (
        <p role="status" className="m-0 text-primary">
          settings.json is from a newer XY Forever: kept unchanged.
        </p>
      )}
      {SECTIONS.map(({ section, settings }) => (
        <Section key={section} name={section}>
          {settings.map((s) => (
            <Setting
              key={s.name}
              name={s.name}
              label={s.label}
              note={s.note}
              values={s.values}
              value={data.values[s.name]}
              disabled={data.newer}
              onPick={(v) => void pickSetting(s.name, v)}
            />
          ))}
        </Section>
      ))}
      {teaches && (
        <Section name="help">
          <div className="grid items-center gap-x-10 gap-y-3 border-t border-line py-5 md:grid-cols-[minmax(0,260px)_1fr]">
            <h3 className="m-0 text-xl font-normal text-soft">Tutorial</h3>
            <div>
              <Button onClick={startTutorial}>Start the tutorial</Button>
            </div>
          </div>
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

/** The order values are shown in: their own, but On before Off. */
const shown = (values: readonly { readonly word: string }[]): number[] => {
  const order = values.map((_, i) => i);
  return values.map((v) => v.word).join() === 'off,on' ? order.reverse() : order;
};

/** One setting: its name, then its values, each with a few words on what it does (in one row when none has any); a
 * pick is sent at once. */
function Setting({
  name,
  label,
  note = '',
  values,
  value,
  disabled = false,
  onPick,
}: {
  name: SettingName;
  label: string;
  /** A line under the name, for a term the name alone does not explain (the spec's note: Workspaces). */
  note?: string;
  values: readonly { readonly word: string; readonly label: string; readonly doc: string }[];
  value: number;
  disabled?: boolean;
  onPick: (value: number) => void;
}) {
  const id = `setting-${name}`;
  const inline = values.every((v) => !v.doc);
  return (
    <div
      data-setting={name}
      className="grid gap-x-10 gap-y-3 border-t border-line py-5 md:grid-cols-[minmax(0,260px)_1fr]"
    >
      <div className="flex flex-col gap-1">
        <h3 id={id} className="m-0 text-xl font-normal text-soft">
          {cap(label)}
        </h3>
        {note && <p className="m-0 text-sm text-muted-foreground">{note}</p>}
      </div>
      <RadioGroup
        aria-labelledby={id}
        value={String(value)}
        disabled={disabled}
        onValueChange={(v) => onPick(Number(v))}
        className={
          inline
            ? 'flex flex-wrap gap-x-7 gap-y-2'
            : 'grid grid-cols-[max-content_1fr] content-start items-center gap-x-5 gap-y-2'
        }
      >
        {shown(values).map((i) => {
          const v = values[i]!;
          return (
            <label
              key={v.word}
              className={inline ? 'flex cursor-pointer items-center gap-3' : 'contents cursor-pointer'}
            >
              <span className="flex items-center gap-3">
                <RadioGroupItem
                  value={String(i)}
                  aria-labelledby={`${id}-${i}-name`}
                  aria-describedby={v.doc ? `${id}-${i}` : undefined}
                />
                <span id={`${id}-${i}-name`} className={i === value ? 'text-foreground' : 'text-soft'}>
                  {cap(v.label)}
                </span>
              </span>
              {v.doc && (
                <span id={`${id}-${i}`} className="text-sm text-muted-foreground">
                  {v.doc}
                </span>
              )}
            </label>
          );
        })}
      </RadioGroup>
    </div>
  );
}
