// The firmware channel (#301, #477): Stable, the pinned release; Canary (on main deploys, opt-in); or Preview (on PR
// preview deploys, selected by default). Install and Device show the selector only when the site offers a canary or
// preview build.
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
