// What a page shows when it cannot: an address the site does not have, or a page that failed. A page's code that no
// longer exists (the site was updated while this tab stayed open) asks for a reload, which fetches the new version.
import { Link } from '@tanstack/react-router';
import type { ErrorComponentProps } from '@tanstack/react-router';
import { COLUMN_TITLE } from '@/components/site-header.tsx';
import { Button } from '@/components/ui/button.tsx';

/** A lazy page's code missing after a deploy: each browser words the failed import its own way. */
const staleCode = (error: unknown): boolean =>
  error instanceof Error &&
  /dynamically imported module|module script failed|Failed to fetch|error loading dynamically/i.test(error.message);

export function NotFound() {
  return (
    <section className="flex flex-col gap-6" data-testid="not-found">
      <h1 className={COLUMN_TITLE}>Page not found</h1>
      <p className="m-0 text-lg text-soft">
        <Link to="/" className="text-primary underline">
          Back to XY Forever
        </Link>
      </p>
    </section>
  );
}

export function RouteError({ error, reset }: ErrorComponentProps) {
  const stale = staleCode(error);
  return (
    <section role="alert" className="flex flex-col gap-6" data-testid="route-error">
      <h1 className={COLUMN_TITLE}>{stale ? 'XY Forever was updated' : 'This page has an error'}</h1>
      <p className="m-0 max-w-[640px] text-lg text-soft">
        {stale ? 'Reload this page to get the new version.' : error instanceof Error ? error.message : String(error)}
      </p>
      <div>
        <Button variant="default" onClick={stale ? () => window.location.reload() : reset}>
          {stale ? 'Reload' : 'Try again'}
        </Button>
      </div>
    </section>
  );
}
