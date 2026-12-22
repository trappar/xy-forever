import { useCallback, useState } from 'react';
import { progressPercent } from '@/components/ui/progress.tsx';

/** A transfer under way (null: none), as ProgressPanel shows it. sendingAt: the page renders again only when its title or
 * whole percent changes, not for each 4 KiB piece sent. */
export function useSending() {
  const [sending, setSending] = useState<{ title: string; fraction: number | null } | null>(null);
  const sendingAt = useCallback(
    (title: string, fraction: number | null): void =>
      setSending((now) =>
        now?.title === title && progressPercent(now.fraction) === progressPercent(fraction) ? now : { title, fraction },
      ),
    [],
  );
  const sent = useCallback(() => setSending(null), []);
  return { sending, sendingAt, sent };
}
