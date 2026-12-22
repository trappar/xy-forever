// The notice line as one sonner toast: an error stays until replaced or closed, a busy one until the work ends.
import { toast } from 'sonner';

export type NoticeKind = 'error' | 'busy' | 'info';

// Reuse the id for updates only while the notice is live. Dismissal removes it after an animation,
// which would also remove an error that arrived under the same id while the busy notice was leaving.
let current: string | number | undefined;

export function notice(text: string, kind: NoticeKind = 'info'): void {
  if (!text) {
    if (current !== undefined) toast.dismiss(current);
    current = undefined;
    return;
  }
  const options = {
    ...(current === undefined ? {} : { id: current }),
    testId: 'notice',
    duration: kind === 'info' ? 6000 : Infinity,
  };
  if (kind === 'error') current = toast.error(text, options);
  else if (kind === 'busy') current = toast.loading(text, options);
  else current = toast(text, options);
}
