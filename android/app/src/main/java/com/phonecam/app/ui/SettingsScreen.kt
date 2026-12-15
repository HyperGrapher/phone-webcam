package com.phonecam.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.material3.Button
import androidx.compose.material3.OutlinedButton
import com.phonecam.engine.PhoneCamEngine
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel

@Composable
fun SettingsScreen(onBack: () -> Unit, vm: SettingsViewModel = viewModel()) {
    val pairing by PhoneCamEngine.pairingState.collectAsStateWithLifecycle()
    val diag by vm.diagnostics.collectAsStateWithLifecycle()
    val context = LocalContext.current
    Page("Settings", onBack) {
        Column(
            Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(ContentPadding),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Text("Pairing", color = Palette.Text, fontSize = 16.sp)
            Text(
                pairing?.let { "Paired with ${it.pcName.ifBlank { "your PC" }}. Only that PC can connect." }
                    ?: "Not paired. Open Pair with PC on the home screen.",
                color = Palette.Muted, fontSize = 12.sp,
            )
            if (pairing != null) {
                OutlinedButton(onClick = { PhoneCamEngine.unpair(context) }) { Text("Forget pairing") }
            }
            Text("Camera and encoder diagnostics", color = Palette.Text, fontSize = 16.sp)
            Text(
                "What this phone reports. If a quality you expect (for example 1080p60) is missing, copy this and send it.",
                color = Palette.Muted, fontSize = 12.sp,
            )
            Button(onClick = {
                val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                cm.setPrimaryClip(ClipData.newPlainText("PhoneCam diagnostics", diag))
            }) { Text("Copy diagnostics") }
            SelectionContainer {
                Text(diag, color = Palette.Text, fontFamily = FontFamily.Monospace, fontSize = 11.sp)
            }
        }
    }
}
