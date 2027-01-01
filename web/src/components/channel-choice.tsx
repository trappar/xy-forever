// The firmware channel: Stable, the pinned release; Canary (on main deploys, opt-in); or Preview (on PR
// preview deploys, selected by default). Install and Device offer the other build only when the site has a canary or
// preview build.
import { useEffect, useState } from 'react';
import { siteCanary } from '@/install/release.ts';
import type { ReleasePin } from '@/install/release.ts';

/** The site's canary (siteCanary); null: none; undefined: not read yet. */
export function useCanary(): ReleasePin | null | undefined {
  const [canary, setCanary] = useState<ReleasePin | null | undefined>(undefined);
  useEffect(() => {
    let shown = true;
    void siteCanary().then((found) => shown && setCanary(found));
    return () => {
      shown = false;
    };
  }, []);
  return canary;
}
