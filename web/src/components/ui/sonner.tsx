// shadcn/ui Toaster (sonner): small square notices over the sidebar's status area (#457).
import { Toaster as Sonner } from 'sonner';
import type { ToasterProps } from 'sonner';

export function Toaster(props: ToasterProps) {
  return (
    <Sonner
      theme="dark"
      position="bottom-left"
      closeButton
      offset={{ left: 20, bottom: 132 }}
      mobileOffset={{ left: 16, bottom: 16 }}
      toastOptions={{ style: { borderRadius: 0, fontSize: 14 } }}
      style={
        {
          '--width': '208px',
          '--normal-bg': 'var(--color-background)',
          '--normal-text': 'var(--color-foreground)',
          '--normal-border': 'var(--color-line)',
        } as React.CSSProperties
      }
      {...props}
    />
  );
}
