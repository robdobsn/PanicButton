import { useCallback, useEffect, useState } from 'react';
import { FileEntry, FileList, ModesStatus, api, cmd, fmtBytes } from '../api';
import { Card } from '../components';
import MicCard from './MicCard';
import { log, tryCall } from '../log';

interface Props { status: ModesStatus | null }

interface Folder { title: string; path: string; note: string }
const FOLDERS: Folder[] = [
  { title: 'Clips on the card', path: 'sd/clips', note: 'Found first when an action names a clip' },
  { title: 'Clips in flash', path: 'local/clips', note: 'The prompts that must work without the card' },
  { title: 'Music on the card', path: 'sd/music', note: 'Whole tracks; play a part with start, end and fade' },
];

function FolderList({ folder, onPlay, playingFile }: { folder: Folder; onPlay: (path: string) => void; playingFile: string | null }) {
  const [list, setList] = useState<FileList | null>(null);
  const [err, setErr] = useState<string | null>(null);
  const load = useCallback(() => {
    api<FileList>(`filelist/${folder.path}`).then((l) => { setList(l); setErr(null); }).catch((e) => setErr((e as Error).message));
  }, [folder.path]);
  useEffect(load, [load]);
  const files: FileEntry[] = (list?.files || []).filter((f) => /\.wav$/i.test(f.name));
  const base = `/${folder.path}`;
  return (
    <Card title={folder.title}>
      <p className="note" style={{ marginTop: 0 }}>{folder.note}{list?.diskSize ? ` · ${fmtBytes(list.diskUsed)} of ${fmtBytes(list.diskSize)} used` : ''}</p>
      {err && <div className="warn">{folder.path.startsWith('sd') ? 'No card, or the folder is missing' : 'Not available'} ({err})</div>}
      {files.length > 0 && (
        <table className="files">
          <tbody>
            {files.map((f) => {
              const p = `${base}/${f.name}`;
              return (
                <tr key={f.name}>
                  <td>{f.name.replace(/\.wav$/i, '')}{playingFile === p && <span className="tag ok">playing</span>}</td>
                  <td className="size">{fmtBytes(f.size)}</td>
                  <td style={{ width: 1 }}><button className="btn small" onClick={() => onPlay(p)}>▶</button></td>
                </tr>
              );
            })}
          </tbody>
        </table>
      )}
      {!err && list && files.length === 0 && <div className="muted">Nothing here yet.</div>}
    </Card>
  );
}

export default function SoundsTab({ status }: Props) {
  const [start, setStart] = useState('');
  const [end, setEnd] = useState('');
  const [fade, setFade] = useState('');
  const [playingFile, setPlayingFile] = useState<string | null>(null);
  const [upMsg, setUpMsg] = useState('');
  const [upFile, setUpFile] = useState<File | null>(null);
  const [upDest, setUpDest] = useState('clips');

  useEffect(() => { if (status && !status.clipPlaying) setPlayingFile(null); }, [status?.clipPlaying]); // eslint-disable-line react-hooks/exhaustive-deps

  const play = async (path: string) => {
    const body: Record<string, unknown> = { play: path };
    if (start.trim()) body.start = Number(start);
    if (end.trim()) body.end = Number(end);
    if (fade.trim()) body.fade = Number(fade);
    if (await tryCall(`play ${path}${start || end ? ` ${start || 0}-${end || 'end'} s` : ''}`, () => cmd('synth', body))) setPlayingFile(path);
  };
  const stop = () => tryCall('stop clip', () => cmd('synth', { stopClip: 1 }));

  const upload = async () => {
    if (!upFile) { setUpMsg('choose a .wav first'); return; }
    const name = upFile.name.replace(/[^A-Za-z0-9_.-]/g, '_');
    const form = new FormData();
    form.append('file', upFile, `${upDest}/${name}`);
    setUpMsg('uploading…');
    try {
      const r = await fetch('/api/fileupload', { method: 'POST', body: form });
      if (r.ok) await cmd('synth', { rescan: 1 }).catch(() => undefined);
      setUpMsg(r.ok ? 'uploaded and the clip folders scanned again' : `upload failed (${r.status})`);
      log(r.ok ? `uploaded ${upDest}/${name}` : `upload of ${name} failed (${r.status})`);
    } catch (e) { setUpMsg(`upload failed: ${(e as Error).message}`); }
  };

  return (
    <>
      <MicCard status={status} />
      <Card title="Playing">
        <div className="row" style={{ margin: 0 }}>
          <span style={{ flex: 1 }} className={status?.clipPlaying ? 'ok' : 'muted'}>
            {status?.clipPlaying ? `Clip playing${playingFile ? `: ${playingFile}` : ''}` : 'No clip playing'}
          </span>
          <button className="btn danger small" onClick={stop} disabled={!status?.clipPlaying}>Stop clip</button>
        </div>
        <h3>Play a part (optional, seconds)</h3>
        <div className="row compact">
          <span className="pair"><label>Start</label><input type="number" min={0} step={0.1} value={start} placeholder="0" onChange={(e) => setStart(e.target.value)} /></span>
          <span className="pair"><label>End</label><input type="number" min={0} step={0.1} value={end} placeholder="end" onChange={(e) => setEnd(e.target.value)} /></span>
          <span className="pair"><label>Fade</label><input type="number" min={0} step={0.1} value={fade} placeholder="0.4" onChange={(e) => setFade(e.target.value)} /></span>
          <button className="btn small" onClick={() => { setStart(''); setEnd(''); setFade(''); }}>Clear</button>
        </div>
        <p className="note">Applies to every ▶ below, so a chorus can be found by ear and then written into an action's play step.</p>
      </Card>

      {FOLDERS.map((f) => <FolderList key={f.path} folder={f} onPlay={play} playingFile={playingFile} />)}

      <Card title="Upload">
        <div className="row">
          <input type="file" accept=".wav" onChange={(e) => setUpFile(e.target.files?.[0] || null)} />
          <select value={upDest} onChange={(e) => setUpDest(e.target.value)} style={{ flex: '0 1 auto' }}>
            <option value="clips">to flash: clips</option>
            <option value="sd/clips">to card: clips</option>
            <option value="sd/music">to card: music</option>
          </select>
          <button className="btn" onClick={upload} disabled={!upFile}>Upload</button>
        </div>
        <p className="note">{upMsg || 'Mono WAV, 16 kHz, 16-bit PCM or IMA ADPCM (see devdocs/tools/clips.py). Wi-Fi upload runs at about 20 KB/s, so whole tracks are better copied to the card in a PC reader.'}</p>
      </Card>
    </>
  );
}
