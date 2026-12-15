import type { ExpoConfig } from 'expo/config';

const config: ExpoConfig = {
  name: 'PhoneCam',
  slug: 'phonecam',
  version: '0.1.0',
  scheme: 'phonecam',
  orientation: 'portrait',
  userInterfaceStyle: 'dark',
  icon: './assets/icon.png',
  plugins: [
    'expo-router',
    [
      'expo-build-properties',
      { android: { minSdkVersion: 26 } },
    ],
  ],
  android: {
    package: 'com.phonecam.app',
    permissions: ['android.permission.CAMERA', 'android.permission.RECORD_AUDIO'],
    adaptiveIcon: {
      backgroundColor: '#15171a',
      foregroundImage: './assets/android-icon-foreground.png',
      backgroundImage: './assets/android-icon-background.png',
      monochromeImage: './assets/android-icon-monochrome.png',
    },
  },
};

export default config;
