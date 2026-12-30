import { ModesStatus, act, cmd } from '../api';
import { Card, Stat } from '../components';
import { tryCall } from '../log';

// The microphone, live: the sound level it publishes. The mic never passes audio on (see PanicButtonMic.h), so this
// is everything there is to see of it
interface Props { status: ModesStatus | null }

const LEVEL_MIN = 30, LEVEL_MAX = 110; // dB across the bar

// A few notes through the synth, which should lift the level
const TEST_STEPS = [
  { synth: { instrument: 'organ', velocity: 110, notes: [[60, 600], [72, 600], [84, 600]] } },
  { wait: 300 },
];

const show = (v: number | null | undefined) => (v === null || v === undefined ? '-' : v.toFixed(0));

export default function MicCard({ status }: Props) {
  const m = status?.mic;
  const on = !!m?.on;
  const width = Math.max(0, Math.min(100, (((m?.level ?? LEVEL_MIN) - LEVEL_MIN) / (LEVEL_MAX - LEVEL_MIN)) * 100));
  return (
    <Card title="Microphone, live">
      <div className="row" style={{ marginTop: 0 }}>
        <span style={{ flex: 1 }} className={on ? 'ok' : 'muted'}>
          {m ? (on ? 'Listening' : 'Off') : '-'}
          {m?.spk ? <span className="tag">speaker sounding</span> : null}
          {m?.clip ? <span className="tag bad">clipping</span> : null}
        </span>
        <button className="btn small" onClick={() => tryCall(on ? 'mic off' : 'mic on', () => act('mic', 'enable', on ? 0 : 1))} disabled={!m}>
          {on ? 'Turn off' : 'Turn on'}
        </button>
        <button className="btn small primary" onClick={() => tryCall('mic test tones', () => cmd('modes', { steps: TEST_STEPS }))} disabled={!status || !!status.busy}>
          Test with the speaker
        </button>
      </div>
      <div className="grid">
        <Stat k="Level (dB)" v={show(m?.level)}>
          <div className="bar"><div style={{ width: `${width}%` }} /></div>
        </Stat>
        <Stat k="Peak (dB)" v={show(m?.peak)} />
      </div>
      <p className="note">
        Nothing the mic hears is kept or sent by this readout: only these numbers leave it. The test plays three notes, which
        should lift the level{m?.loadPct ? ` · microphone task load ${m.loadPct.toFixed(0)}%` : ''}.
      </p>
    </Card>
  );
}
