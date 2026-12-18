// The firmware channel (#301): Stable, the pinned release (the default), or Canary, the verified build of the latest
// firmware change on main, experimental. Install and Device offer the switch only when the site has a canary.
import { useEffect, useState } from 'react';
import { fetchCanary } from '../install/release.ts';
import type { ReleasePin } from '../install/release.ts';

let canaryOnce: Promise<ReleasePin | null> | null = null;
/** The site's canary (read once per page load), or null: none, or not read yet. */
export function useCanary(): ReleasePin | null {
  const [canary, setCanary] = useState<ReleasePin | null>(null);
  useEffect(() => {
    let shown = true;
    void (canaryOnce ??= fetchCanary()).then((found) => shown && setCanary(found));
    return () => {
      shown = false;
    };
  }, []);
  return canary;
}
