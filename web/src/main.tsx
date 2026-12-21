// The XY Forever web app: the router renders the shell and the pages (app/routing.ts); TanStack Query holds device data
// (link/device.ts). The error and not-found pages are given here, not in app/routing.ts, which Node reads at build time.
import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { QueryClientProvider } from '@tanstack/react-query';
import { RouterProvider } from '@tanstack/react-router';
import { IconDefaults } from '@/components/icons.tsx';
import { NotFound, RouteError } from '@/components/route-error.tsx';
import '@/index.css';
import { queryClient } from '@/link/device.ts';
import { router } from '@/app/routing.ts';

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <QueryClientProvider client={queryClient}>
      <IconDefaults>
        {/* here, in the first bundle: a page whose code is gone after a deploy can still show them */}
        <RouterProvider router={router} defaultErrorComponent={RouteError} defaultNotFoundComponent={NotFound} />
      </IconDefaults>
    </QueryClientProvider>
  </StrictMode>,
);
