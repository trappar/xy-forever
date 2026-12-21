// Manage (#316): the pages of an OP-XY running XY Forever. Without a connection there is nothing to manage: it sends
// the visitor Home, where the header connects, and connecting leads back to this address (connection.ts next). Not
// while a device action runs (an update's restart, an uninstall's) or after an uninstall: those wait in place.
import { useEffect } from 'react';
import { useIsMutating } from '@tanstack/react-query';
import { Outlet, useRouterState } from '@tanstack/react-router';
import { useConnection } from '../connection.ts';
import { navigatePath } from '../routing.ts';

export default function ManagePage() {
  const connected = useConnection((s) => s.client !== null);
  const away = useConnection((s) => s.client === null && !s.uninstalling);
  const working = useIsMutating() > 0;
  const { pathname, href } = useRouterState({ select: (s) => s.location });
  useEffect(() => {
    if (!away || working || !pathname.startsWith('/manage')) return; // (still mounted while Home loads)
    // after Disconnect: plain Home, no way back
    useConnection.setState({ next: useConnection.getState().held ? null : href });
    navigatePath('/', { replace: true });
  }, [away, working, pathname, href]);
  return connected ? <Outlet /> : null;
}
