package com.phonecam.app.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import com.phonecam.engine.PhoneCamEngine

/** Scan the QR code the PC shows, or paste its text. A new code replaces any earlier pairing. */
@Composable
fun PairScreen(onDone: () -> Unit) {
    val context = LocalContext.current
    var message by remember { mutableStateOf<String?>(null) }
    var failed by remember { mutableStateOf(false) }
    var pasted by remember { mutableStateOf("") }

    fun submit(text: String) {
        if (PhoneCamEngine.pair(context, text)) onDone()
        else { failed = true; message = "That is not a PhoneCam pairing code. Show the code from the PC app's Pair phone window." }
    }

    val scanner = rememberLauncherForActivityResult(ScanContract()) { result ->
        result.contents?.let { submit(it) }
    }

    Page("Pair with PC", onDone) {
        Column(
            Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(ContentPadding),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text("1. On your PC, open PhoneCam from the tray and choose Pair phone.", color = Palette.Text)
            Text("2. Scan the QR code shown there. The phone and PC must be on the same Wi-Fi.", color = Palette.Text)
            Button(
                onClick = {
                    scanner.launch(
                        ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                            .setPrompt("Point at the QR code on your PC")
                            .setBeepEnabled(false).setOrientationLocked(true),
                    )
                },
                modifier = Modifier.fillMaxWidth(),
            ) { Text("Scan QR code") }

            Text("Cannot scan? Paste the code text instead:", color = Palette.Muted, fontSize = 12.sp)
            OutlinedTextField(
                value = pasted, onValueChange = { pasted = it }, singleLine = false,
                label = { Text("phonecam://pair?…") }, modifier = Modifier.fillMaxWidth(),
            )
            OutlinedButton(onClick = { submit(pasted) }, enabled = pasted.isNotBlank()) { Text("Pair with pasted code") }
            message?.let { Text(it, color = if (failed) Palette.Danger else Palette.Muted) }
            Text(
                "The pairing key stays on this phone, encrypted by the Android Keystore. It is never sent over Wi-Fi.",
                color = Palette.Muted, fontSize = 12.sp,
            )
        }
    }
}
