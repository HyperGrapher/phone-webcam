import { Stack } from 'expo-router';

export default function Layout() {
  return (
    <Stack
      screenOptions={{
        headerStyle: { backgroundColor: '#15171a' },
        headerTintColor: '#e8eaed',
        contentStyle: { backgroundColor: '#15171a' },
      }}
    />
  );
}
