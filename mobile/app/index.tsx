import { Link } from 'expo-router';
import { Pressable, StyleSheet, Text, View } from 'react-native';
import { engineVersion, minSdk } from '../modules/phonecam-engine';
import { colors } from '../src/theme';

export default function Home() {
  return (
    <View style={styles.box}>
      <Text style={styles.title}>PhoneCam</Text>
      <Text style={styles.muted}>
        Engine {engineVersion()} · min Android API {minSdk}
      </Text>
      <Link href="/stream" asChild>
        <Pressable style={styles.button}>
          <Text style={styles.buttonText}>Open camera</Text>
        </Pressable>
      </Link>
    </View>
  );
}

const styles = StyleSheet.create({
  box: { flex: 1, alignItems: 'center', justifyContent: 'center', gap: 12 },
  title: { color: colors.accent, fontSize: 28, fontWeight: '600' },
  muted: { color: colors.muted },
  button: { marginTop: 16, backgroundColor: colors.accent, paddingVertical: 12, paddingHorizontal: 28, borderRadius: 10 },
  buttonText: { color: colors.bg, fontWeight: '600', fontSize: 16 },
});
