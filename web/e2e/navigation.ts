import type { Locator, Page } from '@playwright/test';

/** A page link can gain a count after the library loads, as in “Firmware 2 firmwares”. */
export const nav = (page: Page, name: string): Locator =>
  page.getByRole('navigation', { name: 'Pages' }).getByRole('link', { name: new RegExp(`^${name}\\b`) });
