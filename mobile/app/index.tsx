import { StyleSheet, Text, View } from 'react-native';
import { engineVersion, minSdk } from '../modules/phonecam-engine';

export default function Home() {
  return (
    <View style={styles.box}>
      <Text style={styles.title}>PhoneCam</Text>
      <Text style={styles.muted}>
        Engine {engineVersion()} · min Android API {minSdk}
      </Text>
    </View>
  );
}

const styles = StyleSheet.create({
  box: { flex: 1, alignItems: 'center', justifyContent: 'center' },
  title: { color: '#7ee0a8', fontSize: 28, fontWeight: '600' },
  muted: { color: '#9aa0a6', marginTop: 8 },
});
