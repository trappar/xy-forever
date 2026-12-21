// Manage: the pages of an OP-XY running XY Forever. Without a connection there is nothing to manage: it sends
// the visitor Home, where the header connects, and connecting leads back to this address (link/connection.ts next). Not
// while a device action runs (an update's restart, an uninstall's) or after an uninstall: those wait in place. An OP-XY
// whose XY Forever is older than this site has only the Device page, with its update; one that does not answer the
// settings (0.4.0) has no Settings page.
import { useEffect } from 'react';
import { useIsMutating } from '@tanstack/react-query';
import { Outlet, useRouterState } from '@tanstack/react-router';
import { settingsAnswered } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { navigatePath } from '@/app/routing.ts';

export default function ManagePage() {
  const connected = useConnection((s) => s.client !== null);
  const away = useConnection((s) => s.client === null && !s.uninstalling);
  const outdated = useConnection((s) => s.client !== null && s.outdated);
  const noSettings = useConnection((s) => s.client !== null && !settingsAnswered(s.client));
  const working = useIsMutating() > 0;
  const { pathname, href } = useRouterState({ select: (s) => s.location });
  useEffect(() => {
    if (!away || working || !pathname.startsWith('/manage')) return; // (still mounted while Home loads)
    // after Disconnect: plain Home, no way back
    useConnection.setState({ next: useConnection.getState().held ? null : href });
    navigatePath('/', { replace: true });
  }, [away, working, pathname, href]);
  useEffect(() => {
    if ((outdated && pathname !== '/manage/') || (noSettings && pathname.startsWith('/manage/settings')))
      navigatePath('/manage', { replace: true });
  }, [outdated, noSettings, pathname]);
  return connected ? <Outlet /> : null;
}
