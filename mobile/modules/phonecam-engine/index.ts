import { NativeModule, requireNativeModule, requireNativeView } from 'expo';
import type { ComponentType } from 'react';
import type { StyleProp, ViewStyle } from 'react-native';

export type Mode = { width: number; height: number; fps: number; label: string; bitrate: number };
export type CameraInfo = {
  id: string;
  facing: 'back' | 'front' | 'external';
  hardwareLevel: string;
  sensorOrientation: number;
  modes: Mode[];
};
export type Caps = { encoder: string | null; cameras: CameraInfo[] };

export type StartOptions = {
  cameraId: string;
  width: number;
  height: number;
  fps: number;
  bitrate: number;
  mic: boolean;
  noiseSuppressor?: boolean;
  echoCanceler?: boolean;
  /** DEBUG ONLY until M5: unencrypted stream so the PC side can be tested before pairing exists. */
  debugPlaintext: boolean;
  port?: number;
};

export type EngineState = 'idle' | 'starting' | 'streaming' | 'error';
export type StateEvent = { state: EngineState; message: string | null; address: string | null; port: number | null };
export type StatsEvent = {
  fps: number;
  bitrateKbps: number;
  client: boolean;
  queueMs: number;
  droppedVideo: number;
  audioBlocks: number;
  framesTotal: number;
};

type Events = {
  onState: (e: StateEvent) => void;
  onStats: (e: StatsEvent) => void;
};

declare class PhoneCamEngineNative extends NativeModule<Events> {
  minSdk: number;
  sdk: number;
  version(): string;
  getCaps(): Promise<string>;
  localAddress(): string | null;
  start(options: StartOptions): Promise<void>;
  stop(): Promise<void>;
}

const native = requireNativeModule<PhoneCamEngineNative>('PhoneCamEngine');

export const engineVersion = (): string => native.version();
export const minSdk: number = native.minSdk;
export const localAddress = (): string | null => native.localAddress();
export const getCaps = async (): Promise<Caps> => JSON.parse(await native.getCaps());
export const start = (o: StartOptions): Promise<void> => native.start(o);
export const stop = (): Promise<void> => native.stop();

export const onState = (cb: (e: StateEvent) => void) => native.addListener('onState', cb);
export const onStats = (cb: (e: StatsEvent) => void) => native.addListener('onStats', cb);

export const PreviewView: ComponentType<{ style?: StyleProp<ViewStyle> }> = requireNativeView('PhoneCamEngine');
