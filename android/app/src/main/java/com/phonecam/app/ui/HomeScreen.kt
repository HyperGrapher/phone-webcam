package com.phonecam.app.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.phonecam.engine.EngineState

@Composable
fun HomeScreen(onStream: () -> Unit, onSettings: () -> Unit, onPair: () -> Unit, vm: HomeViewModel = viewModel()) {
    val status by vm.status.collectAsStateWithLifecycle()
    val pairing by vm.pairing.collectAsStateWithLifecycle()
    Page("PhoneCam") {
        Column(
            Modifier.fillMaxSize().padding(24.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp, Alignment.CenterVertically),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Text("PhoneCam", color = Palette.Accent, fontSize = 32.sp)
            Text("Use this phone as a Wi-Fi webcam and microphone", color = Palette.Muted)
            Text(
                when (status.state) {
                    EngineState.STREAMING -> "Streaming now"
                    EngineState.STARTING -> "Starting…"
                    EngineState.ERROR -> "Last run failed: ${status.message}"
                    EngineState.IDLE -> "Idle"
                },
                color = if (status.state == EngineState.ERROR) Palette.Danger else Palette.Muted,
            )
            Text(
                pairing?.let { "Paired with ${it.pcName.ifBlank { "your PC" }}" } ?: "Not paired yet",
                color = if (pairing != null) Palette.Accent else Palette.Muted,
            )
            if (pairing == null) {
                Button(onClick = onPair) { Text("Pair with PC") }
                OutlinedButton(onClick = onStream) { Text("Open camera") }
            } else {
                Button(onClick = onStream) { Text("Open camera") }
                OutlinedButton(onClick = onPair) { Text("Pair with another PC") }
            }
            OutlinedButton(onClick = onSettings) { Text("Settings and diagnostics") }
        }
    }
}
