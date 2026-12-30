import { useEffect, useState } from 'react';
import { api, ModesStatus } from './api';
import { Icon, Words } from './components';
import ModeTab from './tabs/ModeTab';
import VoiceTab from './tabs/VoiceTab';
import HomeTab from './tabs/HomeTab';
import SoundsTab from './tabs/SoundsTab';
import ButtonTab from './tabs/ButtonTab';
import DeviceTab from './tabs/DeviceTab';

const TABS = [
  { id: 'mode', label: 'Mode' },
  { id: 'voice', label: 'Voice' },
  { id: 'home', label: 'Home' },
  { id: 'sounds', label: 'Sounds' },
  { id: 'button', label: 'Button' },
  { id: 'device', label: 'Device' },
];

function initialTab(): string {
  const h = location.hash.replace('#', '');
  return TABS.some((t) => t.id === h) ? h : 'mode';
}

export default function App() {
  const [tab, setTab] = useState(initialTab);
  const [status, setStatus] = useState<ModesStatus | null>(null);
  const [lastError, setLastError] = useState<string | null>(null);
  const [hostname, setHostname] = useState<string>(location.hostname);

  // modes/status once a second while the page is visible: everything live comes from this one call
  useEffect(() => {
    let stop = false;
    const tick = async () => {
      if (document.visibilityState !== 'visible') return;
      try {
        const s = await api<ModesStatus>('modes/status');
        if (!stop) { setStatus(s); setLastError(null); }
      } catch (e) {
        if (!stop) setLastError((e as Error).message);
      }
    };
    tick();
    const id = setInterval(tick, 1000);
    const onVis = () => { if (document.visibilityState === 'visible') tick(); };
    document.addEventListener('visibilitychange', onVis);
    return () => { stop = true; clearInterval(id); document.removeEventListener('visibilitychange', onVis); };
  }, []);

  useEffect(() => { location.hash = tab; }, [tab]);

  const lit = !!status && (status.pressed === 1 || status.busy === 1);

  return (
    <div className="app">
      <nav className="tabs">
        {TABS.map((t) => (
          <button key={t.id} className={tab === t.id ? 'on' : ''} onClick={() => setTab(t.id)} aria-label={t.label}>
            <Icon name={t.id} />
            <span>{t.label}</span>
          </button>
        ))}
      </nav>
      <div className="side">
        <header className="top">
          <h1>DON'T <span>PANIC</span></h1>
          <span className="sub">Lucy's panic button · <b>{hostname}</b></span>
        </header>
        <main>
          {lastError && <div className="offline">No reply from the button: {lastError}. Is it on and on the same Wi-Fi?</div>}
          {tab === 'mode' && <Words lit={lit} mode={status?.mode || 'random'} />}
          {tab === 'mode' && <ModeTab status={status} />}
          {tab === 'voice' && <VoiceTab status={status} />}
          {tab === 'home' && <HomeTab status={status} />}
          {tab === 'sounds' && <SoundsTab status={status} />}
          {tab === 'button' && <ButtonTab status={status} />}
          {tab === 'device' && <DeviceTab status={status} onHostname={setHostname} />}
        </main>
      </div>
    </div>
  );
}
