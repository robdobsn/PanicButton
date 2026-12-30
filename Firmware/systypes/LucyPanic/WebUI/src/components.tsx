import { ReactNode } from 'react';

export function Card({ title, children }: { title?: string; children: ReactNode }) {
  return (
    <section className="card">
      {title && <h2>{title}</h2>}
      {children}
    </section>
  );
}

export function Stat({ k, v, cls, children }: { k: string; v?: ReactNode; cls?: string; children?: ReactNode }) {
  return (
    <div className="stat">
      <div className="k">{k}</div>
      <div className={'v' + (cls ? ' ' + cls : '')}>{v}</div>
      {children}
    </div>
  );
}

// The two words, lit white (as the real ones: the LEDs are behind the printed words) while the button is down or something is running
export function Words({ lit }: { lit: boolean; mode?: string }) {
  const style = lit ? { background: '#fff', boxShadow: '0 0 18px #fff', color: '#000' } : {};
  return (
    <div className="words">
      <div className={lit ? 'lit' : ''} style={style}>DON'T</div>
      <div className={lit ? 'lit' : ''} style={style}>PANIC</div>
    </div>
  );
}

// Inline icons for the tab bar (no image files: the file system image takes only html, js and css)
export function Icon({ name }: { name: string }) {
  switch (name) {
    case 'mode':
      return <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="9" /><circle cx="12" cy="12" r="3" /></svg>;
    case 'voice':
      return <svg viewBox="0 0 24 24"><rect x="9" y="3" width="6" height="11" rx="3" /><path d="M5 11a7 7 0 0 0 14 0M12 18v3" /></svg>;
    case 'home':
      return <svg viewBox="0 0 24 24"><path d="M3 11l9-7 9 7v9a1 1 0 0 1-1 1h-5v-6h-6v6H4a1 1 0 0 1-1-1z" /></svg>;
    case 'sounds':
      return <svg viewBox="0 0 24 24"><path d="M4 10v4h3l4 4V6L7 10zM15 9a4 4 0 0 1 0 6M18 6a8 8 0 0 1 0 12" /></svg>;
    case 'button':
      return <svg viewBox="0 0 24 24"><rect x="4" y="12" width="16" height="7" rx="2" /><path d="M7 12V9a5 5 0 0 1 10 0v3" /></svg>;
    case 'device':
      return <svg viewBox="0 0 24 24"><rect x="3" y="5" width="18" height="12" rx="2" /><path d="M8 21h8M12 17v4" /></svg>;
    default:
      return null;
  }
}
