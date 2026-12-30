// A small event log shared by every tab (shown on the Device tab), without a context provider:
// a module-level store read with useSyncExternalStore.
import { useSyncExternalStore } from 'react';

let entries: string[] = [];
const listeners = new Set<() => void>();

export function log(msg: string): void {
  const t = new Date().toLocaleTimeString();
  entries = [`${t}  ${msg}`, ...entries].slice(0, 80);
  listeners.forEach((l) => l());
}

export function useLog(): string[] {
  return useSyncExternalStore(
    (l) => { listeners.add(l); return () => { listeners.delete(l); }; },
    () => entries,
  );
}

// Run a device call, logging the outcome; returns true on success
export async function tryCall(what: string, fn: () => Promise<unknown>): Promise<boolean> {
  try {
    await fn();
    log(what);
    return true;
  } catch (e) {
    log(`FAILED ${what}: ${(e as Error).message}`);
    return false;
  }
}
