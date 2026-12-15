import { useEffect, useMemo, useRef, useState } from 'react';
import { PermissionsAndroid, Platform, Pressable, ScrollView, StyleSheet, Switch, Text, View } from 'react-native';
import {
  getCaps,
  onState,
  onStats,
  PreviewView,
  start,
  stop,
  type Caps,
  type CameraInfo,
  type Mode,
  type StateEvent,
  type StatsEvent,
} from '../modules/phonecam-engine';
import { colors } from '../src/theme';

async function ensurePermissions(mic: boolean): Promise<boolean> {
  if (Platform.OS !== 'android') return false;
  const wanted = [PermissionsAndroid.PERMISSIONS.CAMERA, ...(mic ? [PermissionsAndroid.PERMISSIONS.RECORD_AUDIO] : [])];
  const res = await PermissionsAndroid.requestMultiple(wanted);
  return wanted.every((p) => res[p] === PermissionsAndroid.RESULTS.GRANTED);
}

export default function Stream() {
  const [caps, setCaps] = useState<Caps | null>(null);
  const [capsError, setCapsError] = useState<string | null>(null);
  const [camera, setCamera] = useState<CameraInfo | null>(null);
  const [mode, setMode] = useState<Mode | null>(null);
  const [mic, setMic] = useState(true);
  const [plain, setPlain] = useState(false);
  const [engine, setEngine] = useState<StateEvent>({ state: 'idle', message: null, address: null, port: null });
  const [stats, setStats] = useState<StatsEvent | null>(null);
  const [busy, setBusy] = useState(false);
  const running = useRef(false);

  useEffect(() => {
    (async () => {
      try {
        if (!(await ensurePermissions(false))) throw new Error('Camera permission is needed to list cameras.');
        const c = await getCaps();
        setCaps(c);
        const first = c.cameras.find((x) => x.facing === 'back') ?? c.cameras[0] ?? null;
        setCamera(first);
        setMode(pickDefault(first));
      } catch (e) {
        setCapsError(String((e as Error).message ?? e));
      }
    })();
    const s1 = onState((e) => {
      setEngine(e);
      running.current = e.state === 'starting' || e.state === 'streaming';
      if (e.state !== 'streaming') setStats(null);
    });
    const s2 = onStats(setStats);
    return () => {
      s1.remove();
      s2.remove();
      if (running.current) stop(); // streaming runs only while this screen is visible
    };
  }, []);

  const live = engine.state === 'starting' || engine.state === 'streaming';
  const aspect = useMemo(() => (mode ? mode.width / mode.height : 16 / 9), [mode]);

  const toggle = async () => {
    if (busy) return;
    setBusy(true);
    try {
      if (live) {
        await stop();
      } else if (camera && mode) {
        if (!(await ensurePermissions(mic))) throw new Error('Camera and microphone permissions are required.');
        await start({
          cameraId: camera.id,
          width: mode.width,
          height: mode.height,
          fps: mode.fps,
          bitrate: mode.bitrate,
          mic,
          debugPlaintext: plain,
        });
      }
    } catch (e) {
      setEngine((s) => ({ ...s, state: 'error', message: String((e as Error).message ?? e) }));
    } finally {
      setBusy(false);
    }
  };

  return (
    <ScrollView style={styles.page} contentContainerStyle={styles.content}>
      <View style={[styles.preview, { aspectRatio: aspect }]}>
        <PreviewView style={StyleSheet.absoluteFill} />
        {!live && <Text style={styles.previewHint}>Preview appears while streaming</Text>}
      </View>

      {capsError && <Text style={styles.error}>{capsError}</Text>}
      {caps && !caps.encoder && <Text style={styles.error}>This phone has no H.264 encoder.</Text>}

      <Text style={styles.label}>Camera</Text>
      <View style={styles.row}>
        {caps?.cameras.map((c) => (
          <Chip
            key={c.id}
            text={`${c.facing} (${c.id})`}
            active={camera?.id === c.id}
            disabled={live}
            onPress={() => {
              setCamera(c);
              setMode(pickDefault(c));
            }}
          />
        ))}
      </View>

      <Text style={styles.label}>Quality</Text>
      <View style={styles.row}>
        {camera?.modes.map((m) => (
          <Chip
            key={`${m.width}x${m.height}@${m.fps}`}
            text={`${m.label}`}
            sub={`${m.width}×${m.height}`}
            active={mode === m}
            disabled={live}
            onPress={() => setMode(m)}
          />
        ))}
      </View>
      {mode && <Text style={styles.muted}>Bitrate {(mode.bitrate / 1e6).toFixed(1)} Mbps · H.264 Baseline</Text>}

      <View style={styles.switchRow}>
        <Text style={styles.text}>Send microphone</Text>
        <Switch value={mic} onValueChange={setMic} disabled={live} trackColor={{ true: colors.accent }} />
      </View>
      <View style={styles.switchRow}>
        <View style={{ flex: 1 }}>
          <Text style={styles.text}>Developer: unencrypted stream</Text>
          <Text style={styles.muted}>
            Testing only, until pairing exists (M5). Anyone on your Wi-Fi could watch. Turn on only at home.
          </Text>
        </View>
        <Switch value={plain} onValueChange={setPlain} disabled={live} trackColor={{ true: colors.danger }} />
      </View>

      <Pressable
        style={[styles.start, live && styles.stop, (!mode || busy) && styles.disabled]}
        disabled={!mode || busy}
        onPress={toggle}
      >
        <Text style={styles.startText}>{live ? 'Stop' : 'Start streaming'}</Text>
      </Pressable>

      <View style={styles.panel}>
        <Text style={styles.text}>State: {engine.state}</Text>
        {engine.message && <Text style={styles.error}>{engine.message}</Text>}
        {engine.state === 'streaming' && plain && engine.address && (
          <Text style={styles.text}>
            PC connects to {engine.address}:{engine.port ?? 47110}
          </Text>
        )}
        {engine.state === 'streaming' && !plain && (
          <Text style={styles.muted}>Encoding only: nothing is listening yet. Pairing arrives in M5.</Text>
        )}
        {stats && (
          <Text style={styles.muted}>
            {stats.fps.toFixed(1)} fps · {(stats.bitrateKbps / 1000).toFixed(2)} Mbps · {stats.client ? 'PC connected' : 'no PC'} ·
            queue {stats.queueMs} ms · dropped {stats.droppedVideo} · mic blocks {stats.audioBlocks}
          </Text>
        )}
      </View>
    </ScrollView>
  );
}

function pickDefault(cam: CameraInfo | null): Mode | null {
  if (!cam) return null;
  return cam.modes.find((m) => m.height === 1080 && m.fps === 30) ?? cam.modes[0] ?? null;
}

function Chip(props: { text: string; sub?: string; active: boolean; disabled: boolean; onPress: () => void }) {
  return (
    <Pressable
      onPress={props.onPress}
      disabled={props.disabled}
      style={[styles.chip, props.active && styles.chipActive, props.disabled && !props.active && styles.disabled]}
    >
      <Text style={[styles.chipText, props.active && styles.chipTextActive]}>{props.text}</Text>
      {props.sub && <Text style={[styles.chipSub, props.active && styles.chipTextActive]}>{props.sub}</Text>}
    </Pressable>
  );
}

const styles = StyleSheet.create({
  page: { flex: 1, backgroundColor: colors.bg },
  content: { padding: 16, gap: 10 },
  preview: { width: '100%', backgroundColor: '#000', borderRadius: 10, overflow: 'hidden', alignItems: 'center', justifyContent: 'center' },
  previewHint: { color: colors.muted },
  label: { color: colors.muted, marginTop: 8, fontSize: 12, textTransform: 'uppercase', letterSpacing: 1 },
  row: { flexDirection: 'row', flexWrap: 'wrap', gap: 8 },
  chip: { borderWidth: 1, borderColor: colors.border, backgroundColor: colors.surface, borderRadius: 10, paddingVertical: 8, paddingHorizontal: 12 },
  chipActive: { backgroundColor: colors.accent, borderColor: colors.accent },
  chipText: { color: colors.text, fontWeight: '600' },
  chipSub: { color: colors.muted, fontSize: 11 },
  chipTextActive: { color: colors.bg },
  disabled: { opacity: 0.45 },
  switchRow: { flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between', gap: 12, marginTop: 6 },
  text: { color: colors.text },
  muted: { color: colors.muted, fontSize: 12 },
  error: { color: colors.danger },
  start: { backgroundColor: colors.accent, borderRadius: 10, paddingVertical: 14, alignItems: 'center', marginTop: 12 },
  stop: { backgroundColor: colors.danger },
  startText: { color: colors.bg, fontWeight: '700', fontSize: 16 },
  panel: { backgroundColor: colors.surface, borderRadius: 10, padding: 12, gap: 4, borderWidth: 1, borderColor: colors.border },
});
