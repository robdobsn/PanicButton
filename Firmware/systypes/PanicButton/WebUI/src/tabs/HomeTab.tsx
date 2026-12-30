import { useCallback, useEffect, useState } from 'react';
import { HomeScripts, HomeSettings, HomeStatus, ModesStatus, api } from '../api';
import { Card } from '../components';
import { log, tryCall } from '../log';

interface Props { status: ModesStatus | null }

const TEXT_FIELDS: { key: string; label: string; hint: string; secret?: boolean }[] = [
  { key: 'url', label: 'URL', hint: 'http://homeassistant.local:8123' },
  { key: 'token', label: 'Access token', hint: 'long-lived access token', secret: true },
  { key: 'cfId', label: 'Cloudflare Id', hint: 'only through Cloudflare Access' },
  { key: 'cfSecret', label: 'Cloudflare secret', hint: '', secret: true },
  { key: 'room', label: 'Room', hint: 'living room' },
  { key: 'webhook', label: 'Webhook URL', hint: 'https://... (POST {action, data}; used when no HA URL is set)' },
];
const SCRIPTS: { key: string; label: string; hint: string; test: boolean }[] = [
  { key: 'party_on', label: 'Party on script', hint: 'script.panicbutton_party_on', test: true },
  { key: 'party_off', label: 'Party off script', hint: 'script.panicbutton_party_off', test: true },
  { key: 'pressed', label: 'Pressed script', hint: 'optional: script.panicbutton_pressed', test: false },
];

export default function HomeTab({ status }: Props) {
  const [fields, setFields] = useState<Record<string, string>>({});
  const [secretSet, setSecretSet] = useState<Record<string, boolean>>({});
  const [scripts, setScripts] = useState<Record<string, string>>({});
  const [haScripts, setHaScripts] = useState<{ e: string; n: string }[]>([]);
  const [hs, setHs] = useState<HomeStatus | null>(null);
  const [loaded, setLoaded] = useState(false);
  const [err, setErr] = useState<string | null>(null);

  const loadSettings = useCallback(async () => {
    try {
      const r = await api<HomeSettings>('home/settings');
      const s = r.settings || {};
      const f: Record<string, string> = {};
      const sec: Record<string, boolean> = {};
      for (const t of TEXT_FIELDS) {
        if (t.secret) sec[t.key] = !!(s as Record<string, unknown>)[t.key];
        else f[t.key] = String((s as Record<string, unknown>)[t.key] || '');
      }
      setFields(f); setSecretSet(sec); setScripts(s.scripts || {}); setLoaded(true); setErr(null);
    } catch (e) { setErr(`Home Assistant link not in this build (${(e as Error).message})`); }
  }, []);
  const loadStatus = useCallback(async () => {
    try { setHs(await api<HomeStatus>('home/status')); } catch { /* shown through modes/status */ }
  }, []);
  const loadScripts = useCallback(async (announce: boolean) => {
    try {
      const r = await api<HomeScripts>('home/scripts');
      setHaScripts(r.scripts || []);
      if (announce && r.fetching) { log('fetching the script list from Home Assistant'); setTimeout(() => loadScripts(false), 3000); }
      else if (announce) log(`${(r.scripts || []).length} scripts listed`);
    } catch (e) { if (announce) log(`scripts: ${(e as Error).message}`); }
  }, []);

  useEffect(() => { loadSettings(); loadStatus(); loadScripts(false); }, [loadSettings, loadStatus, loadScripts]);
  useEffect(() => { const id = setInterval(loadStatus, 10000); return () => clearInterval(id); }, [loadStatus]);

  const save = async () => {
    const params: string[] = [];
    for (const t of TEXT_FIELDS) {
      const v = (fields[t.key] || '').trim();
      if (t.secret && v === '') continue; // blank keeps the stored secret
      params.push(`${t.key}=${encodeURIComponent(v)}`);
    }
    const sc: Record<string, string> = {};
    for (const s of SCRIPTS) { const v = (scripts[s.key] || '').trim(); if (v) sc[s.key] = v; }
    params.push('scripts=' + encodeURIComponent(JSON.stringify(sc)));
    if (await tryCall('home settings saved', () => api(`home/settings?${params.join('&')}`))) {
      setFields({ ...fields, token: '', cfSecret: '' });
      loadSettings(); setTimeout(loadStatus, 2500);
    }
  };
  const check = () => tryCall('checking Home Assistant', () => api('home/check')).then(() => setTimeout(loadStatus, 2500));
  const test = (key: string) => tryCall(`ran script ${key}`, () => api(`home/call?script=${key}`)).then(() => setTimeout(loadStatus, 2500));

  const online = status?.home.online, configured = status?.home.configured;
  const statusText = !hs ? '' : `${hs.online ? 'Online' : hs.configured ? 'Offline' : hs.webhook ? 'Webhook only (not polled)' : 'Not configured'}` +
    (hs.timeSet ? '' : ' (clock not set yet: HTTPS waits for it)') + (hs.lastError ? ` · last error: ${hs.lastError}` : '') +
    (hs.lastCall ? ` · last script: ${hs.lastCall}` : '') + ` · ${hs.reqs} requests, ${hs.fails} failed`;

  return (
    <>
      <Card title="Home Assistant">
        {err && <div className="bad">{err}</div>}
        <p className={'note ' + (online ? 'ok' : configured ? 'bad' : 'warn')} style={{ marginTop: 0 }}>{statusText || (configured ? '…' : 'Enter the URL and a long-lived access token to connect.')}</p>
        {TEXT_FIELDS.filter((t) => t.key !== 'webhook').map((t) => (
          <div className="row" key={t.key}>
            <label>{t.label}</label>
            <input type={t.secret ? 'password' : 'text'} value={fields[t.key] || ''} disabled={!loaded}
              placeholder={t.secret ? (secretSet[t.key] ? 'set (leave blank to keep)' : 'not set') : t.hint}
              onChange={(e) => setFields({ ...fields, [t.key]: e.target.value })} autoComplete="off" />
          </div>
        ))}
        <div className="row">
          <button className="btn primary" onClick={save} disabled={!loaded}>Save</button>
          <button className="btn" onClick={check} disabled={!loaded}>Check connection</button>
        </div>
      </Card>

      <Card title="Without Home Assistant: a webhook">
        <p className="note" style={{ marginTop: 0 }}>
          The button works with no home system at all. For a house without Home Assistant, a webhook can take its place: with no HA URL set,
          each home action is a POST of <code>{'{"action": "party_on", "data": {}}'}</code> to this URL (the assistant service’s device key goes in{' '}
          <code>X-Device-Key</code>), for whatever the house has to run it: a SmartThings or Hue routine, IFTTT, or the assistant service itself.
        </p>
        {TEXT_FIELDS.filter((t) => t.key === 'webhook').map((t) => (
          <div className="row" key={t.key}>
            <label>{t.label}</label>
            <input type="text" value={fields[t.key] || ''} disabled={!loaded} placeholder={t.hint}
              onChange={(e) => setFields({ ...fields, [t.key]: e.target.value })} autoComplete="off" />
            <button className="btn primary" onClick={save} disabled={!loaded}>Save</button>
          </div>
        ))}
      </Card>

      <Card title="Scripts">
        <p className="note" style={{ marginTop: 0 }}>The device calls Home Assistant scripts by name (or sends the name to the webhook); what a party does (lights, music) is decided there.</p>
        {SCRIPTS.map((s) => (
          <div className="row" key={s.key}>
            <label>{s.label}</label>
            <input type="text" list="ha-scripts" value={scripts[s.key] || ''} placeholder={s.hint} disabled={!loaded}
              onChange={(e) => setScripts({ ...scripts, [s.key]: e.target.value })} />
            {s.test && <button className="btn small" onClick={() => test(s.key)} disabled={!online}>Test</button>}
          </div>
        ))}
        <datalist id="ha-scripts">
          {haScripts.map((s) => <option key={s.e} value={s.e}>{s.n}</option>)}
        </datalist>
        <div className="row">
          <button className="btn" onClick={() => loadScripts(true)} disabled={!online}>Fetch script list</button>
          <span className="note">{haScripts.length ? `${haScripts.length} scripts known` : 'Scripts are offered as you type once fetched.'}</span>
        </div>
        <p className="note">Party on / off are party mode's house scene: switched on or off on the Mode tab's Party card, run as the first song starts and when party mode is left or stopped.</p>
      </Card>
    </>
  );
}
