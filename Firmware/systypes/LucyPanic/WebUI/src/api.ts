// The device's REST API. Every call is GET /api/<path> and answers JSON with "rslt": "ok" or an error.

export interface ApiResult {
  rslt: string;
  error?: string;
  [key: string]: unknown;
}

export async function api<T = ApiResult>(path: string): Promise<T> {
  const r = await fetch('/api/' + path, { cache: 'no-store' });
  if (!r.ok) throw new Error(`HTTP ${r.status} on ${path.split('?')[0]}`);
  const j = (await r.json()) as ApiResult;
  if (j.rslt !== 'ok') throw new Error(j.error || `failed: ${path.split('?')[0]}`);
  return j as unknown as T;
}

// A device action with a numeric or string value (the dashboard's path)
export function act(device: string, action: string, value?: string | number): Promise<ApiResult> {
  let p = `devman/action?device=${device}&action=${action}`;
  if (value !== undefined) p += `&v=${encodeURIComponent(String(value))}`;
  return api(p);
}

// A JSON command to a device, for things the binary actions cannot carry (names of actions and clips)
export function cmd(device: string, body: Record<string, unknown>): Promise<ApiResult> {
  return api('devman/cmdjson?body=' + encodeURIComponent(JSON.stringify({ device, ...body })));
}

// ---- modes/status
export interface ModesStatus extends ApiResult {
  mode: string;
  party: number;
  on: string;              // the toggle variant that is on, or ''
  scene?: string;          // the sub-mode whose house scene is on (party), or ''
  busy: number;
  action: string;
  gesture: number;
  pressed: number;
  presses: number;
  actionsRun: number;
  button: { ir: number | null; prox: number | null; pressedBits: number | null; amb: number | null };
  power: {
    usb: number | null; charging: number | null; battPct: number | null; battV: number | null;
    state: number | null; idleOffS: number | null; rstReason: number | null; relatches: number | null;
  };
  voice: { present: number; busy: number | null; state: number | null; result: number | null; heard: string; intent: string };
  dice: { n: number; last: number[] };   // how many dice, and the last roll
  volume?: { pct: number | null; capPct: number | null; underruns?: number | null };   // the synth's setting, the battery's cap (%), and output samples short of streamed audio since boot
  // The microphone's published levels (it never passes audio on)
  mic: {
    on: number | null; spk: number | null; level: number | null; peak: number | null;
    clip: number | null; loadPct: number | null;
    // The wake word detector (plan 6.6): wanted (the switch), loaded (the model file), on (running now), the
    // detection count, the latest score, sensitivity 0-100, inference time
    wake?: number | null; wakeOn?: number | null; wakeWanted?: number | null; wakeLoaded?: number | null;
    wakeScore?: number | null; wakeSens?: number | null; wakeUs?: number | null; wakeMaxUs?: number | null; wakeAlways?: number | null;
  };
  // configured/online: Home Assistant; webhook/assist: those URLs are set; ready: a home action could be sent now
  home: { present: number; configured: number; online: number; webhook: number; assist: number; ready: number };
  clips: string[];
  clipPlaying: number;
}

// ---- modes/actions
export interface ActionInfo { name: string; desc: string; ok: number; keep: number; submode: string }
export interface ModesActions extends ApiResult {
  mode: string;
  party: number;
  actions: ActionInfo[];
}

// ---- modes/tree and modes/select (which answers with the tree)
export interface TreeVariant { name: string; title: string; desc: string; ok: number; en: number; w: number }
// scene: the sub-mode's house scene (Home tab script keys), switched on (en) and on now (active); random: 0 if random
// leaves its variants out (party's songs)
// light / haScene: a light or switch on with the scene (off after) and an HA scene run with it, each used if its *En
export interface TreeScene {
  on: string; off: string; en: number; active: number;
  light?: string; lightEn?: number; haScene?: string; haSceneEn?: number;
}
export interface TreeSubMode {
  name: string; kind: 'oneshot' | 'toggle' | 'request' | 'dice'; cycle: number; random?: number; pinned: string;
  scene?: TreeScene; variants: TreeVariant[];
}
export interface ModesTree extends ApiResult { mode: string; on: string; submodes: TreeSubMode[]; random: { n: number }; dice: { n: number; last: number[] } }

// ---- home/...
export interface HomeSettings extends ApiResult {
  settings: {
    url?: string; token?: boolean | number | string; cfId?: string; cfSecret?: boolean | number | string; room?: string;
    scripts?: Record<string, string>; stt?: string; agent?: string; tts?: string; lang?: string;
    webhook?: string; assistUrl?: string; assistKey?: boolean | number | string; mood?: string;
  };
}
export interface HomeStatus extends ApiResult {
  online: number; configured: number; timeSet: number; lastError?: string; lastCall?: string; reqs: number; fails: number;
  webhook: number; assist: number; probing: number; lastProbe?: string; heapFree: number; heapMin: number;
}
export interface HomeScripts extends ApiResult { scripts?: { e: string; n: string }[]; fetching?: number }
// home/entities: HA's lights, switches and scenes (fetched in the background: ageS -1 until the first answer)
export interface HomeEntities extends ApiResult { entities?: { e: string; n: string }[]; ageS?: number; fetching?: number }

// ---- filelist
export interface FileEntry { name: string; size: number }
export interface FileList extends ApiResult {
  fsName: string; fsBase: string; diskSize?: number; diskUsed?: number; folder: string; files: FileEntry[];
}

// ---- the names the firmware uses for its enums
// Sub-modes come from the action files; these are the display names of the known ones (others are capitalised)
export const MODE_NAMES: Record<string, string> = { random: 'Random', panic: 'Panic', party: 'Party', fun: 'Fun', cars: 'Cars', voice: 'Voice', dice: 'Dice' };
export function modeTitle(name: string): string { return MODE_NAMES[name] || (name.charAt(0).toUpperCase() + name.slice(1)); }
export const VOICE_STATES = ['idle', 'prompt', 'mic handover', 'listening', 'speech to text', 'thinking', 'fetching reply', 'fetching reply', 'replying', 'finishing'];
export const VOICE_RESULTS = ['', 'done', 'answered', 'teased', 'offline', 'cancelled', 'error', 'nothing heard', 'command done'];
export const POWER_STATES = ['on', 'low battery', 'critical', 'shutting down'];

export function fmtBytes(n?: number): string {
  if (n === undefined || n === null) return '-';
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(0)} KB`;
  if (n < 1024 * 1024 * 1024) return `${(n / 1024 / 1024).toFixed(1)} MB`;
  return `${(n / 1024 / 1024 / 1024).toFixed(2)} GB`;
}
