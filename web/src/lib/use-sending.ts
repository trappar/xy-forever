import { useCallback, useState } from 'react';
import { progressPercent } from '@/components/ui/progress.tsx';

type Sending = { title: string; fraction: number | null };

/** What is shown after a report: the same object (no render) while its title and whole percent stay. Under one title a
 * measure, once shown, stays until the next one: a job between two parts has none, which would look like lost progress. */
export function nextSending(now: Sending | null, title: string, fraction: number | null): Sending {
  if (now?.title !== title) return { title, fraction };
  return fraction === null || progressPercent(now.fraction) === progressPercent(fraction) ? now : { title, fraction };
}

/** A transfer under way (null: none), as ProgressPanel shows it. */
export function useSending() {
  const [sending, setSending] = useState<Sending | null>(null);
  const sendingAt = useCallback(
    (title: string, fraction: number | null): void => setSending((now) => nextSending(now, title, fraction)),
    [],
  );
  const sent = useCallback(() => setSending(null), []);
  return { sending, sendingAt, sent };
}
