import { useState } from 'react';
import { ModesStatus, act } from '../api';
import { Card, Stat } from '../components';
import { tryCall } from '../log';

interface Props { status: ModesStatus | null }

const GESTURES = ['', 'press', 'double press', 'long press', 'very long press'];

export default function ButtonTab({ status }: Props) {
  const [press, setPress] = useState(45);
  const [release, setRelease] = useState(30);
  const [msg, setMsg] = useState('');
  const [calibrating, setCalibrating] = useState(false);
  const b = status?.button;

  const calibrate = async () => {
    if (!(await tryCall('calibration started', () => act('light', 'autoRange')))) { setMsg('Could not start calibration'); return; }
    setCalibrating(true);
    setMsg('Calibrating: press the button fully three times over the next 8 seconds…');
    setTimeout(async () => {
      const ok = await tryCall('calibration saved', () => act('light', 'lockRange'));
      setMsg(ok ? 'Calibrated and saved.' : 'Calibration failed to save.');
      setCalibrating(false);
    }, 8000);
  };
  const setThresh = async () => {
    await tryCall(`press threshold ${press}`, () => act('light', 'pressThreshCh', `3,${press}`));
    await tryCall(`release threshold ${release}`, () => act('light', 'releaseThreshCh', `3,${release}`));
  };

  return (
    <>
      <Card title="The button, live">
        <div className="grid">
          <Stat k="Pressed (0-100)" v={b?.prox ?? '-'} cls={status?.pressed ? 'ok' : ''}>
            <div className="bar"><div style={{ width: `${b?.prox ?? 0}%` }} /></div>
          </Stat>
          <Stat k="State" v={status ? (status.pressed ? 'DOWN' : 'up') : '-'} cls={status?.pressed ? 'ok' : ''} />
          <Stat k="IR3 reflected (mV)" v={b?.ir ?? '-'} />
          <Stat k="Ambient (mV)" v={b?.amb ?? '-'} />
          <Stat k="Presses since power-on" v={status?.presses ?? '-'} />
          <Stat k="Last gesture" v={status ? GESTURES[status.gesture] || '-' : '-'} />
        </div>
        <p className="note">The plunger is read by the IR sensor under it. “Pressed” is the reflection scaled between the calibrated released and pressed levels.</p>
      </Card>

      <Card title="Calibration">
        <div className="row">
          <button className="btn primary" onClick={calibrate} disabled={calibrating || !status}>Calibrate (3 full presses, then wait)</button>
          <button className="btn" onClick={() => tryCall('calibration cleared', () => act('light', 'clearRange'))} disabled={!status}>Forget calibration</button>
        </div>
        <p className="note">{msg || 'Calibrate with the lid on. With the lid off the sensor sees nothing and reads as “held down”.'}</p>
      </Card>

      <Card title="Thresholds">
        <div className="row compact">
          <span className="pair"><label>Press above</label><input type="number" min={0} max={100} value={press} onChange={(e) => setPress(Number(e.target.value))} /></span>
          <span className="pair"><label>Release below</label><input type="number" min={0} max={100} value={release} onChange={(e) => setRelease(Number(e.target.value))} /></span>
          <button className="btn" onClick={setThresh} disabled={!status}>Set</button>
        </div>
        <p className="note">Gestures: a press under 0.6 s, a double press within 0.35 s, a long press from 1.5 s, the set-up reminder at 8 s.</p>
      </Card>
    </>
  );
}
