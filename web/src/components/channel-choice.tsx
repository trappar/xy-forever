// The firmware channel (#301): Stable, the pinned release (the default), or Canary, the verified build of the latest
// firmware change on main, experimental. Install offers the choice only when the site has a canary; Device always
// shows its switch, off and saying so when there is none.
import { useEffect, useState } from 'react';
import { fetchCanary } from '../install/release.ts';
import type { ReleasePin } from '../install/release.ts';

let canaryOnce: Promise<ReleasePin | null> | null = null;
/** The site's canary (read once per page load); null: none; undefined: not read yet. */
export function useCanary(): ReleasePin | null | undefined {
  const [canary, setCanary] = useState<ReleasePin | null | undefined>(undefined);
  useEffect(() => {
    let shown = true;
    void (canaryOnce ??= fetchCanary()).then((found) => shown && setCanary(found));
    return () => {
      shown = false;
    };
  }, []);
  return canary;
}
