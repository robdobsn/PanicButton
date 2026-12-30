import { useCallback, useEffect, useState } from 'react';
import { ApiResult, ModesStatus, POWER_STATES, api } from '../api';
import { Card, Stat } from '../components';
import { tryCall, useLog } from '../log';

interface Props { status: ModesStatus | null; onHostname: (h: string) => void }

interface Wifi { conn: boolean; ssid: string; ip: string; hostname: string }

function readWifi(n: ApiResult): Wifi {
  // sysmodinfo/NetMan: {"hostname":"panicbutton","wifiSTA":{"conn":1,"SSID":"...","IP":"...","RSSI":-66},"wifiAP":{"SSID":"PanicButton"}}
  const top = n as Record<string, unknown>;
  const sta = (top.wifiSTA as Record<string, unknown>) || top;
  const str = (o: Record<string, unknown>, k: string[]) => { for (const x of k) { const v = o[x]; if (typeof v === 'string' && v) return v; } return ''; };
  return { conn: !!(sta.conn ?? sta.isConn), ssid: str(sta, ['SSID', 'ssid']), ip: str(sta, ['IP', 'ip']), hostname: str(top, ['hostname', 'Hostname']) || str(sta, ['hostname']) };
}

export default function DeviceTab({ status, onHostname }: Props) {
  const [wifi, setWifi] = useState<Wifi | null>(null);
  const [fw, setFw] = useState('');
  const [ssid, setSsid] = useState('');
  const [pw, setPw] = useState('');
  const [confirmReset, setConfirmReset] = useState(false);
  const entries = useLog();

  const slow = useCallback(async () => {
    try { const w = readWifi(await api('sysmodinfo/NetMan')); setWifi(w); if (w.hostname) onHostname(`${w.hostname}.local`); } catch { setWifi(null); }
    try { const v = await api('v'); setFw(`${v.SystemName || ''} ${v.SystemVersion || ''}`.trim()); } catch { /* keep */ }
  }, [onHostname]);
  useEffect(() => { slow(); const id = setInterval(slow, 10000); return () => clearInterval(id); }, [slow]);

  const p = status?.power;
  const idle = p?.idleOffS == null || p.idleOffS >= 65535 ? 'not counting (on USB)' : `${Math.floor(p.idleOffS / 60)} min ${p.idleOffS % 60} s`;
  const join = () => { if (ssid.trim()) tryCall(`Wi-Fi set: joining ${ssid}`, () => api(`w/${encodeURIComponent(ssid.trim())}/${encodeURIComponent(pw)}`)); };
  const reset = async () => {
    if (!confirmReset) { setConfirmReset(true); setTimeout(() => setConfirmReset(false), 4000); return; }
    setConfirmReset(false);
    await tryCall('restarting', () => api('reset'));
  };

  return (
    <>
      <Card title="Power">
        <div className="grid">
          <Stat k="Battery" v={p ? `${p.battPct ?? '?'}%${p.battV != null ? ` · ${p.battV} V` : ''}` : '-'}
            cls={p && p.state != null ? (p.state >= 2 ? 'bad' : p.state === 1 ? 'warn' : '') : ''} />
          <Stat k="Supply" v={p ? `${p.usb ? `USB${p.charging ? ', charging' : ''}` : 'battery'}${p.state != null ? ` · ${POWER_STATES[p.state]}` : ''}` : '-'} />
          <Stat k="Standby in" v={idle} />
        </div>
        <p className="note">On battery the button switches itself off 30 minutes after the last press or sound. The power button switches it back on.</p>
      </Card>

      <Card title="Wi-Fi">
        <div className="grid">
          <Stat k="Network" v={wifi ? (wifi.conn ? wifi.ssid || 'connected' : 'not connected') : '-'} cls={wifi?.conn ? 'ok' : 'warn'} />
          <Stat k="Address" v={wifi?.ip || '-'} />
          <Stat k="Name" v={wifi?.hostname ? `${wifi.hostname}.local` : '-'} />
        </div>
        <div className="row" style={{ marginTop: 10 }}>
          <label>Join network</label><input type="text" value={ssid} placeholder="SSID" onChange={(e) => setSsid(e.target.value)} autoComplete="off" />
        </div>
        <div className="row">
          <label>Password</label><input type="password" value={pw} onChange={(e) => setPw(e.target.value)} autoComplete="off" />
          <button className="btn primary" onClick={join} disabled={!ssid.trim()}>Join</button>
        </div>
        <p className="note">The button also offers its own Wi-Fi, <b>PanicButton</b> (password <b>dontpanic</b>), where this page is at <b>http://192.168.4.1</b>.</p>
      </Card>

      <Card title="Firmware">
        <div className="grid">
          <Stat k="Version" v={fw || '-'} />
          <Stat k="Actions run" v={status?.actionsRun ?? '-'} />
          <Stat k="Last reset reason" v={p?.rstReason ?? '-'} />
        </div>
        <div className="row" style={{ marginTop: 10 }}>
          <button className={'btn ' + (confirmReset ? 'primary' : 'danger')} onClick={reset}>{confirmReset ? 'Tap again to restart' : 'Restart'}</button>
        </div>
      </Card>

      <Card title="Log">
        <div className="log">{entries.length ? entries.join('\n') : 'Actions taken from this page appear here.'}</div>
      </Card>
    </>
  );
}
