const KIB = 1024;
const MIB = KIB * KIB;

/** Shared by file listings, transfer summaries and storage checks. */
export function bytesText(bytes: number): string {
  if (bytes < KIB) return `${bytes} B`;
  if (bytes < MIB) return `${(bytes / KIB).toFixed(1)} KiB`;
  const mib = bytes / MIB;
  return `${mib >= 100 ? Math.round(mib).toLocaleString('en-US') : mib.toFixed(1)} MiB`;
}

/** The Windows install instructions match File Explorer, which rounds up and labels the result KB. */
export function explorerSize(bytes: number): string {
  return `${Math.ceil(bytes / KIB).toLocaleString('en-US')} KB`;
}
