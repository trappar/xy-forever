// One quiet line under every page: whose project this is, its licence, its source and the donation page.
import { ExternalLink } from '@/components/external-link.tsx';
import { SITE_GUTTER, SOURCE } from '@/components/site-header.tsx';
import { cn } from '@/lib/utils.ts';

/** className: its side margins (the Manage pages give their own). */
export const SiteFooter = ({ className = SITE_GUTTER }: { className?: string }) => (
  <footer
    className={cn(
      'flex shrink-0 flex-wrap items-baseline gap-x-6 gap-y-1 border-t py-5 text-[13px] text-muted-foreground',
      className,
    )}
  >
    <p className="m-0">
      XY Forever is an independent project. teenage engineering did not make it and does not endorse it.
    </p>
    <p className="m-0 flex flex-wrap gap-x-6 gap-y-1">
      <ExternalLink href={`${SOURCE}/blob/main/LICENSE`} className="hover:text-foreground">
        MIT license
      </ExternalLink>
      <ExternalLink href={SOURCE} className="hover:text-foreground">
        GitHub
      </ExternalLink>
      <ExternalLink href="https://buymeacoffee.com/trappar" className="hover:text-foreground">
        Buy me a coffee
      </ExternalLink>
    </p>
  </footer>
);
