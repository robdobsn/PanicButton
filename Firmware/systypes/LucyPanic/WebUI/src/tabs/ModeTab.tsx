import { useCallback, useEffect, useState } from 'react';
import { ActionInfo, HomeEntities, ModesActions, ModesStatus, ModesTree, TreeScene, TreeSubMode, TreeVariant, act, api, cmd, modeTitle } from '../api';
import { Card } from '../components';
import { tryCall } from '../log';

interface Props { status: ModesStatus | null }

const KIND_NOTE: Record<string, string> = {
  oneshot: 'A press plays one of the variants that are on',
  toggle: 'A press turns the variant on; the next press turns it off',
  request: 'A press starts a voice request to Home Assistant',
  dice: 'A press rolls the dice and says the numbers',
};

const diceLabel = (n: number) => (n === 1 ? '1 die' : `${n} dice`);

export default function ModeTab({ status }: Props) {
  const [tree, setTree] = useState<ModesTree | null>(null);
  const [others, setOthers] = useState<ActionInfo[]>([]);
  const [volume, setVolume] = useState(20);
  const [dragging, setDragging] = useState(false);
  const [err, setErr] = useState<string | null>(null);
  // The slider follows the button's volume (it may change by voice), except while it is being dragged
  const devVolume = status?.volume?.pct;
  useEffect(() => { if ((devVolume != null) && !dragging) setVolume(devVolume); }, [devVolume, dragging]);
  const capPct = status?.volume?.capPct;
  const sendVolume = () => { setDragging(false); tryCall(`volume ${volume}`, () => act('synth', 'volume', volume)); };

  const loadTree = useCallback(async () => {
    try { setTree(await api<ModesTree>('modes/tree')); setErr(null); }
    catch (e) { setErr((e as Error).message); }
  }, []);
  const loadOthers = useCallback(async () => {
    try { const a = await api<ModesActions>('modes/actions'); setOthers(a.actions.filter((x) => !x.submode)); } catch { /* keep */ }
  }, []);
  useEffect(() => { loadTree(); loadOthers(); }, [loadTree, loadOthers]);
  // The clip check can change which variants are available a few seconds after boot, and the button changes the
  // mode and the toggle: reload when any of those change
  const key = `${status?.clips.length ?? 0}|${status?.mode ?? ''}|${status?.on ?? ''}|${status?.scene ?? ''}`;
  useEffect(() => { if (tree) loadTree(); }, [key]); // eslint-disable-line react-hooks/exhaustive-deps

  // Every change goes through modes/select, which answers with the new tree
  const select = async (what: string, params: string) => {
    try { setTree(await api<ModesTree>(`modes/select?${params}`)); setErr(null); return true; }
    catch (e) { setErr(`${what}: ${(e as Error).message}`); return false; }
  };
  const mode = tree?.mode ?? status?.mode ?? '';
  const onName = tree?.on ?? status?.on ?? '';
  const run = (name: string) => tryCall(`run ${name}`, () => cmd('modes', { run: name }));

  return (
    <>
      <Card title="Mode">
        <div className="modesel">
          <button className={'btn big' + (mode === 'random' ? ' on' : '')} onClick={() => select('mode', 'mode=random')} disabled={!status}>
            Random{tree ? <small>{tree.random.n} in the bag</small> : null}
          </button>
          {(tree?.submodes ?? []).map((sm) => (
            <button key={sm.name} className={'btn big' + (mode === sm.name ? ' on' : '')} onClick={() => select('mode', `mode=${sm.name}`)} disabled={!status}>
              {modeTitle(sm.name)}{(sm.kind === 'toggle' && onName) || sm.scene?.active ? ' (on)' : ''}
              <small>{sm.kind === 'request' ? 'ask the house' : sm.kind === 'dice' ? diceLabel(tree?.dice.n ?? 1)
                : `${sm.variants.filter((v) => v.en && v.ok).length} of ${sm.variants.length} on`}</small>
            </button>
          ))}
        </div>
        {status?.busy ? (
          <div className="running">
            <div className="pulse" />
            <div style={{ flex: 1 }}>Running <b>{status.action === 'dice' ? 'the dice' : status.action || 'the mode announcement'}</b></div>
            <button className="btn danger small" onClick={() => tryCall('stop', () => act('modes', 'stop'))}>Stop</button>
          </div>
        ) : null}
        <div className="row" style={{ marginTop: 10 }}>
          <button className="btn primary" onClick={() => tryCall('press', () => act('modes', 'press'))} disabled={!status}>Press the button</button>
          <button className="btn" onClick={() => tryCall('next mode', () => act('modes', 'nextMode'))} disabled={!status}>Next mode</button>
          <button className="btn danger" onClick={() => tryCall('stop', () => act('modes', 'stop'))} disabled={!status}>Stop</button>
        </div>
        <div className="row">
          <label>Volume</label>
          <input type="range" min={0} max={100} value={volume} onChange={(e) => { setDragging(true); setVolume(Number(e.target.value)); }}
            onMouseUp={sendVolume} onTouchEnd={sendVolume} onKeyUp={sendVolume} />
          <span style={{ minWidth: 44, textAlign: 'right' }}>{volume}%</span>
        </div>
        {(capPct != null) && (capPct < 100) ? (
          <p className="note">The battery is low: the volume is held to {capPct}% of the maximum until it is charged.</p>
        ) : null}
        <p className="note">By voice: "louder", "quieter", "volume seven" (levels 1 to 10, saved across restarts).</p>
        <p className="note">
          Random plays every variant that is on, from every mode but party's songs, each once before any repeats. On the button itself: double press for
          the next mode, hold 1.5 s to stop, hold 8 s to be reminded of this page.
        </p>
      </Card>

      {err && <Card><div className="bad">{err}</div></Card>}
      {(tree?.submodes ?? []).map((sm) => sm.kind === 'dice' ? (
        <DiceCard key={sm.name} n={tree?.dice.n ?? 1} last={status?.dice?.last ?? tree?.dice.last ?? []} selected={mode === sm.name}
          busy={!!status?.busy} select={select} />
      ) : (
        <SubModeCard key={sm.name} sm={sm} selected={mode === sm.name} onName={onName} busyAction={status?.busy ? status.action : ''}
          select={select} run={run} />
      ))}

      {others.length > 0 && (
        <Card title="Other actions">
          <p className="note" style={{ marginTop: 0 }}>Run by the firmware (battery, set-up, can't reach the house), or from here to test them.</p>
          <div className="acards">
            {others.map((a) => (
              <div key={a.name} className="acard">
                <div className="grow">
                  <div className="name">{a.name}{!a.ok && <span className="tag bad">no clip</span>}</div>
                  {a.desc && <div className="desc">{a.desc}</div>}
                </div>
                <button className="btn small" onClick={() => run(a.name)} disabled={!a.ok}>Try</button>
              </div>
            ))}
          </div>
        </Card>
      )}
    </>
  );
}

interface SubModeProps {
  sm: TreeSubMode; selected: boolean; onName: string; busyAction: string;
  select: (what: string, params: string) => Promise<boolean>; run: (name: string) => Promise<boolean>;
}

function SubModeCard({ sm, selected, onName, busyAction, select, run }: SubModeProps) {
  const on = sm.variants.filter((v) => v.en).length;
  const title = modeTitle(sm.name) + (selected ? ' · selected' : '');
  if (sm.kind === 'request' && sm.variants.length === 0) {
    return (
      <Card title={title}>
        <p className="note" style={{ margin: 0 }}>{KIND_NOTE.request}. The prompt, the pipeline and the tease are on the Voice tab.</p>
      </Card>
    );
  }
  return (
    <Card title={title}>
      <div className="row" style={{ marginTop: 0 }}>
        <span className="note" style={{ flex: 1, margin: 0 }}>{KIND_NOTE[sm.kind] || ''}{sm.pinned ? `; only “${titleOf(sm, sm.pinned)}” for now` : ''}</span>
        {sm.kind === 'oneshot' && (
          <button className="btn small" onClick={() => select('order', `cycle=${sm.name}&v=${sm.cycle ? 0 : 1}`)} title="In order, or shuffled">
            {sm.cycle ? 'In order' : 'Shuffled'}
          </button>
        )}
        {sm.variants.length > 1 && (
          <button className="btn small" onClick={() => select('all', `all=${sm.name}&v=${on === sm.variants.length ? 0 : 1}`)}>
            {on === sm.variants.length ? 'All off' : 'All on'}
          </button>
        )}
      </div>
      {sm.scene && <SceneRow sm={sm} scene={sm.scene} select={select} />}
      {sm.random === 0 && sm.variants.length > 0 && (
        <p className="note">Random leaves these out: they are whole songs. A press here plays one; press again for another.</p>
      )}
      {sm.variants.length === 0 && sm.scene && (
        <p className="note">No songs yet: they go in the card's /sd/party folder (see the clips README), then restart.</p>
      )}
      <div className="variants">
        {sm.variants.map((v) => (
          <VariantRow key={v.name} sm={sm} v={v} isOn={onName === v.name} playing={busyAction === v.name} select={select} run={run} />
        ))}
      </div>
    </Card>
  );
}

interface SceneProps { sm: TreeSubMode; scene: TreeScene; select: (what: string, params: string) => Promise<boolean> }

// The house scene: run or not, separate from the songs. On: the first press in the mode runs the "on" script as its
// song starts; leaving the mode, holding the button or Stop runs the "off" script
function SceneRow({ sm, scene, select }: SceneProps) {
  // HA's lights, switches and scenes for the choices: the button fetches them in the background, so ask again
  // shortly if the first answer is still empty
  const [ents, setEnts] = useState<{ e: string; n: string }[]>([]);
  const [entsNote, setEntsNote] = useState('');
  useEffect(() => {
    let stop = false;
    const load = async (tries: number) => {
      try {
        const r = await api<HomeEntities>('home/entities');
        if (stop) return;
        if ((r.entities || []).length) { setEnts(r.entities || []); setEntsNote(''); }
        else if (tries > 0) setTimeout(() => load(tries - 1), 1500);
        else setEntsNote('Home Assistant gave no lights or scenes (is it set up on the Home tab?)');
      } catch (e) { if (!stop) setEntsNote(`lights and scenes: ${(e as Error).message}`); }
    };
    load(4);
    return () => { stop = true; };
  }, []);
  const lights = ents.filter((x) => x.e.startsWith('light.') || x.e.startsWith('switch.'));
  const scenes = ents.filter((x) => x.e.startsWith('scene.'));
  const set = (what: string, key: string, v: string | number) => select(what, `${key}=${sm.name}&v=${encodeURIComponent(String(v))}`);
  const off = <>Off: the songs play without touching the house.</>;
  return (
    <div className="variants scene">
      {scene.on && (
        <div className="vrow">
          <label className="vsw" title="Run the house scripts in this mode">
            <input type="checkbox" checked={!!scene.en} onChange={() => set('scripts', 'scene', scene.en ? 0 : 1)} />
          </label>
          <div className="grow">
            <div className="name">House scripts{scene.active ? <span className="tag ok">on now</span> : null}</div>
            <div className="desc">
              {scene.en ? <>The first press runs <code>{scene.on}</code> as the song starts; leaving the mode, holding the button or Stop runs{' '}
                <code>{scene.off || 'nothing'}</code>.</> : off} The scripts are set on the Home tab.
            </div>
          </div>
          {scene.active ? (
            <button className="btn small danger" onClick={() => tryCall('lights back', () => act('modes', 'stop'))}>Stop the party</button>
          ) : null}
        </div>
      )}
      <EntityRow title="Party light" en={!!scene.lightEn} value={scene.light || ''} choices={lights} placeholder="light.party_light"
        desc="Switched on as the first song starts, off when the mode is left, the button held or Stop."
        onEn={(en) => set('party light', 'lightEn', en ? 1 : 0)} onValue={(v) => set('party light', 'light', v)} />
      <EntityRow title="Scene" en={!!scene.haSceneEn} value={scene.haScene || ''} choices={scenes} placeholder="scene.party"
        desc="Run in Home Assistant as the first song starts (before the light, so the light stays on)."
        onEn={(en) => set('scene', 'haSceneEn', en ? 1 : 0)} onValue={(v) => set('scene', 'haScene', v)} />
      {entsNote && <p className="note">{entsNote}</p>}
      {scene.active && !scene.on ? (
        <div className="vrow">
          <span className="grow"><span className="tag ok">on now</span></span>
          <button className="btn small danger" onClick={() => tryCall('lights back', () => act('modes', 'stop'))}>Stop the party</button>
        </div>
      ) : null}
    </div>
  );
}

interface EntityRowProps {
  title: string; en: boolean; value: string; choices: { e: string; n: string }[]; placeholder: string; desc: string;
  onEn: (en: boolean) => void; onValue: (v: string) => void;
}

// A Home Assistant entity used with the scene: on or off, and which one (a list from HA; the saved one is kept in
// the list even if HA didn't send it)
function EntityRow({ title, en, value, choices, placeholder, desc, onEn, onValue }: EntityRowProps) {
  const opts = value && !choices.some((c) => c.e === value) ? [{ e: value, n: value }, ...choices] : choices;
  return (
    <div className="vrow">
      <label className="vsw" title={`Use the ${title.toLowerCase()}`}>
        <input type="checkbox" checked={en} disabled={!value} onChange={() => onEn(!en)} />
      </label>
      <div className="grow">
        <div className="name">{title}</div>
        {opts.length ? (
          <select value={value} onChange={(e) => onValue(e.target.value)}>
            <option value="">(none)</option>
            {opts.map((c) => <option key={c.e} value={c.e}>{c.n && c.n !== c.e ? `${c.n} (${c.e})` : c.e}</option>)}
          </select>
        ) : (
          <input type="text" defaultValue={value} placeholder={placeholder} onBlur={(e) => { if (e.target.value.trim() !== value) onValue(e.target.value.trim()); }} />
        )}
        <div className="desc">{value ? (en ? desc : 'Off: not used.') : 'Choose one to use it.'}</div>
      </div>
    </div>
  );
}

interface DiceProps { n: number; last: number[]; selected: boolean; busy: boolean; select: (what: string, params: string) => Promise<boolean> }

// Dice: how many, a roll, and the last roll as die faces (with the total when there is more than one)
function DiceCard({ n, last, selected, busy, select }: DiceProps) {
  const total = last.reduce((a, b) => a + b, 0);
  return (
    <Card title={modeTitle('dice') + (selected ? ' · selected' : '')}>
      <p className="note" style={{ marginTop: 0 }}>
        {KIND_NOTE.dice}. Random never rolls them; in voice mode say "three dice" to change how many.
      </p>
      <div className="row">
        <label>How many</label>
        <div className="dicecount">
          {[1, 2, 3, 4, 5, 6].map((k) => (
            <button key={k} className={'btn small' + (k === n ? ' on' : '')} onClick={() => select('dice', `dice=${k}`)}>{k}</button>
          ))}
        </div>
        <button className="btn primary" onClick={() => tryCall('roll', () => cmd('modes', { roll: 1 }))} disabled={busy}>Roll</button>
      </div>
      {last.length > 0 && (
        <div className="dice">
          {last.map((v, i) => <Die key={i} v={v} />)}
          {last.length > 1 && <span className="total">= {total}</span>}
        </div>
      )}
    </Card>
  );
}

// Pip positions on a 3 × 3 grid
const PIPS: Record<number, number[]> = { 1: [4], 2: [2, 6], 3: [2, 4, 6], 4: [0, 2, 6, 8], 5: [0, 2, 4, 6, 8], 6: [0, 2, 3, 5, 6, 8] };

function Die({ v }: { v: number }) {
  return (
    <div className="die" title={String(v)}>
      {Array.from({ length: 9 }, (_, i) => <span key={i} className={PIPS[v]?.includes(i) ? 'pip' : ''} />)}
    </div>
  );
}

function titleOf(sm: TreeSubMode, name: string): string {
  return sm.variants.find((v) => v.name === name)?.title || name;
}

interface VariantProps {
  sm: TreeSubMode; v: TreeVariant; isOn: boolean; playing: boolean;
  select: (what: string, params: string) => Promise<boolean>; run: (name: string) => Promise<boolean>;
}

function VariantRow({ sm, v, isOn, playing, select, run }: VariantProps) {
  const pinned = sm.pinned === v.name;
  const cls = 'vrow' + (v.ok ? '' : ' na') + (v.en ? '' : ' off');
  return (
    <div className={cls}>
      <label className="vsw" title={v.en ? 'On: can be played' : 'Off: skipped'}>
        <input type="checkbox" checked={!!v.en} onChange={() => select('enable', `en=${v.name}&v=${v.en ? 0 : 1}`)} disabled={!v.ok} />
      </label>
      <div className="grow">
        <div className="name">
          {v.title}
          {!v.ok && <span className="tag bad">no clip</span>}
          {pinned && <span className="tag ok">only this</span>}
          {isOn && <span className="tag ok">on</span>}
          {playing && <span className="tag ok">playing</span>}
        </div>
        {v.desc && <div className="desc">{v.desc}</div>}
      </div>
      {sm.kind === 'oneshot' && sm.random !== 0 && (
        <div className="weight" title="Weight in random: how many times it goes into the bag">
          <button className="btn tiny" onClick={() => select('weight', `w=${v.name}&v=${Math.max(1, v.w - 1)}`)} disabled={v.w <= 1}>−</button>
          <span>×{v.w}</span>
          <button className="btn tiny" onClick={() => select('weight', `w=${v.name}&v=${Math.min(20, v.w + 1)}`)} disabled={v.w >= 20}>+</button>
        </div>
      )}
      <button className={'btn small' + (pinned ? ' on' : '')} onClick={() => select('pin', `pin=${sm.name}:${pinned ? '' : v.name}`)}
        disabled={!v.ok} title={pinned ? 'Back to all of them' : 'A press plays only this one'}>
        {pinned ? 'All' : 'Only'}
      </button>
      <button className={'btn small' + (isOn ? ' danger' : '')} onClick={() => run(v.name)} disabled={!v.ok}>
        {sm.kind === 'toggle' ? (isOn ? 'Off' : 'On') : 'Try'}
      </button>
    </div>
  );
}
