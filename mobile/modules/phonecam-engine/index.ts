import { requireNativeModule } from 'expo';

type PhoneCamEngineNative = {
  minSdk: number;
  version(): string;
};

const native = requireNativeModule<PhoneCamEngineNative>('PhoneCamEngine');

export const engineVersion = (): string => native.version();
export const minSdk: number = native.minSdk;
