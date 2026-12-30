import { useCallback, useEffect, useState } from 'react';
import { HomeSettings, HomeStatus, ModesStatus, VOICE_RESULTS, VOICE_STATES, act, api, cmd } from '../api';
import { Card, Stat } from '../components';
import { tryCall } from '../log';

interface Props { status: ModesStatus | null }

const MOODS: { name: string; hint: string }[] = [
  { name: 'butler', hint: 'the usual: dry, unflappable (the default)' },
  { name: 'teenager', hint: 'a teenager with attitude' },
  { name: 'waiter', hint: 'a grumpy waiter' },
  { name: 'excitable', hint: 'a super-excitable person' },
  { name: 'marvin', hint: 'Marvin the Paranoid Android' },
  { name: 'random', hint: 'a different one each time' },
];

const HA_FIELDS: { key: 'stt' | 'agent' | 'tts' | 'lang'; label: string; hint: string }[] = [
  { key: 'stt', label: 'Speech to text', hint: 'stt.faster_whisper (or the cloud provider)' },
  { key: 'agent', label: 'Conversation agent', hint: 'optional: conversation.home_assistant' },
  { key: 'tts', label: 'Text to speech', hint: 'tts.piper' },
  { key: 'lang', label: 'Language', hint: 'en-GB' },
];

export default function VoiceTab({ status }: Props) {
  const v = status?.voice;
  const [tease, setTease] = useState(0);
  const [fields, setFields] = useState<Record<string, string>>({});
  const [assistUrl, setAssistUrl] = useState('');
  const [assistKey, setAssistKey] = useState('');
  const [assistKeySet, setAssistKeySet] = useState(false);
  const [mood, setMood] = useState('');
  const [moodSaved, setMoodSaved] = useState('');
  const [wakeSens, setWakeSens] = useState(50);
  const [wakeSensLoaded, setWakeSensLoaded] = useState(false);
  const m = status?.mic;
  const [loaded, setLoaded] = useState(false);
  const [msg, setMsg] = useState('');
  const [hs, setHs] = useState<HomeStatus | null>(null);
  const [file, setFile] = useState('');

  useEffect(() => {
    if (!wakeSensLoaded && m?.wakeSens != null) { setWakeSens(m.wakeSens); setWakeSensLoaded(true); }
  }, [m?.wakeSens, wakeSensLoaded]);

  const loadSettings = useCallback(() => {
    api<HomeSettings>('home/settings').then((r) => {
      const s = r.settings || {};
      setFields({ stt: s.stt || '', agent: s.agent || '', tts: s.tts || '', lang: s.lang || '' });
      setAssistUrl(s.assistUrl || '');
      setAssistKeySet(!!s.assistKey);
      setMood(s.mood || ''); setMoodSaved(s.mood || '');
      setLoaded(true);
    }).catch((e) => setMsg(`Settings not available: ${(e as Error).message}`));
  }, []);
  const loadStatus = useCallback(() => { api<HomeStatus>('home/status').then(setHs).catch(() => undefined); }, []);
  useEffect(() => { loadSettings(); loadStatus(); }, [loadSettings, loadStatus]);
  useEffect(() => { const id = setInterval(loadStatus, 5000); return () => clearInterval(id); }, [loadStatus]);

  const saveHa = async () => {
    const params = HA_FIELDS.map((f) => `${f.key}=${encodeURIComponent((fields[f.key] || '').trim())}`).join('&');
    if (await tryCall('voice settings saved', () => api(`home/settings?${params}`))) setMsg('Saved.');
  };
  const saveAssist = async () => {
    // A blank URL clears it (and the key with it); a blank key keeps the stored key
    const params = assistUrl.trim() ? [`assistUrl=${encodeURIComponent(assistUrl.trim())}`] : ['clear=assistUrl,assistKey'];
    if (assistUrl.trim() && assistKey.trim()) params.push(`assistKey=${encodeURIComponent(assistKey.trim())}`);
    if (await tryCall('assistant service saved', () => api(`home/settings?${params.join('&')}`))) {
      setAssistKey(''); loadSettings();
    }
  };
  const saveMood = async () => {
    const m = mood.trim().toLowerCase() === 'butler' ? '' : mood.trim();
    const q = m ? `mood=${encodeURIComponent(m)}` : 'clear=mood';
    if (await tryCall(`mood ${m || 'butler'}`, () => api(`home/settings?${q}`))) { setMood(m); setMoodSaved(m); }
  };
  const probe = () => tryCall('probing the assistant service', () => api('home/probe')).then(() => { setTimeout(loadStatus, 2000); setTimeout(loadStatus, 6000); });
  const sendFile = () => tryCall(`sent ${file}`, () => cmd('voice', { sendFile: file }));

  const backend = !status ? '-' : status.home.assist ? 'assistant service' : status.home.configured ? (status.home.online ? 'Home Assistant (online)' : 'Home Assistant (offline)') : 'none set up';
  const stateText = v && v.present
    ? `${VOICE_STATES[v.state ?? 0] || v.state}${v.result ? ` (last: ${VOICE_RESULTS[v.result] || v.result})` : ''}`
    : 'not in this build';

  return (
    <>
      <Card title="Voice assist">
        <div className="grid">
          <Stat k="State" v={stateText} cls={v?.busy ? 'ok' : ''} />
          <Stat k="Backend" v={backend} cls={status?.home.assist || status?.home.online ? 'ok' : 'warn'} />
          <Stat k="Last heard" v={v?.heard || '-'} />
          <Stat k="Did" v={v?.intent || (v?.heard ? 'asked the assistant' : '-')} />
        </div>
        <div className="row" style={{ marginTop: 10 }}>
          <button className="btn primary" onClick={() => tryCall('voice request', () => act('voice', 'ask'))} disabled={!v?.present || !!v.busy}>Ask (as a press in Voice mode)</button>
          <button className="btn danger" onClick={() => tryCall('voice cancelled', () => act('voice', 'cancel'))} disabled={!v?.busy}>Cancel</button>
        </div>
        <div className="row">
          <label>Tease instead of doing it</label>
          <input type="number" min={0} max={100} value={tease} onChange={(e) => setTease(Number(e.target.value))} />
          <span className="muted">%</span>
          <button className="btn small" onClick={() => tryCall(`tease ${tease}%`, () => act('voice', 'teasePct', tease))}>Set</button>
        </div>
        <div className="row">
          <label>Send a file instead of listening</label>
          <input type="text" value={file} onChange={(e) => setFile(e.target.value)} placeholder="/local/question.wav (uploaded first)" />
          <button className="btn small" onClick={sendFile} disabled={!v?.present || !!v.busy || !file.trim()}>Send</button>
        </div>
        <p className="note">The flow: prompt clip, listen for up to 8 s with the words red, then the backend: the text heard, a command for the button
          (a mode by name, “next mode”, “party on”, “roll two dice”…) done on the device, or a spoken answer. A 16 kHz 16-bit mono WAV uploaded
          on the Sounds tab can stand in for the microphone to test it.</p>
      </Card>

      <Card title="Assistant service">
        <p className="note" style={{ marginTop: 0 }}>
          The small service in the repo’s <b>Cloud/assist</b> folder (an AWS Lambda, or the same code on any server). With a URL here the
          device uses it for speech, replies and the button’s own commands, and needs no Home Assistant. Leave it blank to use HA’s pipeline.
        </p>
        <div className="row">
          <label>URL</label>
          <input type="text" value={assistUrl} disabled={!loaded} placeholder="https://xxxx.lambda-url.eu-west-2.on.aws"
            onChange={(e) => setAssistUrl(e.target.value)} autoComplete="off" />
        </div>
        <div className="row">
          <label>Device key</label>
          <input type="password" value={assistKey} disabled={!loaded} placeholder={assistKeySet ? 'set (leave blank to keep)' : 'not set'}
            onChange={(e) => setAssistKey(e.target.value)} autoComplete="off" />
        </div>
        <div className="row">
          <button className="btn primary" onClick={saveAssist} disabled={!loaded}>Save</button>
          <button className="btn" onClick={probe} disabled={!loaded || !assistUrl.trim() || !!hs?.probing}>Check connection</button>
          <span className="note">{hs?.probing ? 'probing…' : hs?.lastProbe || ''}</span>
        </div>
        {hs && <p className="note">Internal RAM free {Math.round(hs.heapFree / 1024)} KB, minimum {Math.round(hs.heapMin / 1024)} KB{hs.timeSet ? '' : ' · clock not set yet (HTTPS waits for it)'}</p>}
      </Card>

      <Card title="Mood">
        <p className="note" style={{ marginTop: 0 }}>
          Who answers. A name the service knows, or any description of your own (“a pirate”, “a Shakespearean actor”). It can also be
          changed by voice: “be a grumpy waiter”, “talk like a teenager”, “be yourself”, “random mood”.
        </p>
        <div className="row">
          <label>Mood</label>
          <input type="text" list="moods" value={mood} disabled={!loaded || !status?.home.assist} placeholder="butler"
            onChange={(e) => setMood(e.target.value)} autoComplete="off" />
          <datalist id="moods">{MOODS.map((m) => <option key={m.name} value={m.name}>{m.hint}</option>)}</datalist>
          <button className="btn primary small" onClick={saveMood} disabled={!loaded || !status?.home.assist || mood.trim() === moodSaved}>Set</button>
        </div>
        <p className="note">{MOODS.map((m) => `${m.name}: ${m.hint}`).join(' · ')}. Needs the assistant service.</p>
      </Card>

      <Card title="Wake word">
        <p className="note" style={{ marginTop: 0 }}>
          Saying <b>“Lucy Panic”</b> starts a request without the button, in the voice mode{m?.wakeAlways ? ' (and every other mode on this build)' : ''}.
          The detector runs on the device (a small network trained on synthetic speech, devdocs/tools/kws) and nothing leaves it but a count;
          it is paused while the speaker sounds. The model is the file /local/wake/lucy_panic.kws.
        </p>
        <div className="row">
          <span style={{ flex: 1 }} className={m?.wakeOn ? 'ok' : 'muted'}>
            {!m ? '-' : m.wakeOn ? 'Listening for the word' : m.wakeWanted ? (m.wakeLoaded ? 'On, waiting for the microphone' : 'On, no model file loaded') : 'Off'}
            {m?.wake ? <span className="tag">heard {m.wake}×</span> : null}
          </span>
          <button className="btn small" onClick={() => tryCall(m?.wakeWanted ? 'wake word off' : 'wake word on', () => cmd('mic', { wake: m?.wakeWanted ? 0 : 1 }))} disabled={!m}>
            {m?.wakeWanted ? 'Turn off' : 'Turn on'}
          </button>
        </div>
        <div className="row">
          <label>Score</label>
          <div className="bar"><div className="fill" style={{ width: `${Math.round((m?.wakeScore ?? 0) * 100)}%` }} /></div>
          <span className="muted">{m?.wakeScore == null ? '-' : m.wakeScore.toFixed(2)}{m?.wakeUs ? ` · ${(m.wakeUs / 1000).toFixed(0)} ms` : ''}</span>
        </div>
        <div className="row">
          <label>Sensitivity</label>
          <input type="range" min={0} max={100} value={wakeSens} onChange={(e) => setWakeSens(Number(e.target.value))} />
          <span className="muted">{wakeSens}</span>
          <button className="btn small" onClick={() => tryCall(`wake sensitivity ${wakeSens}`, () => cmd('mic', { wakeSens }))} disabled={!m || wakeSens === (m?.wakeSens ?? 50)}>Set</button>
        </div>
        <p className="note">50 is the model's own threshold; higher hears more (and wakes by mistake more), lower less. After uploading a new model file:
          <button className="btn small" style={{ marginLeft: 8 }} onClick={() => tryCall('wake model reload', () => cmd('mic', { wakeReload: 1 }))} disabled={!m}>Reload model</button>
        </p>
      </Card>

      <Card title="Home Assistant voice pipeline">
        <p className="note" style={{ marginTop: 0 }}>Used only when no assistant service URL is set. These are the entity names of the Assist pipeline pieces in Home Assistant; the URL and token are on the Home tab.</p>
        {HA_FIELDS.map((f) => (
          <div className="row" key={f.key}>
            <label>{f.label}</label>
            <input type="text" value={fields[f.key] || ''} placeholder={f.hint} disabled={!loaded}
              onChange={(e) => setFields({ ...fields, [f.key]: e.target.value })} />
          </div>
        ))}
        <div className="row">
          <button className="btn primary" onClick={saveHa} disabled={!loaded}>Save</button>
          <span className="note">{msg}</span>
        </div>
      </Card>
    </>
  );
}
