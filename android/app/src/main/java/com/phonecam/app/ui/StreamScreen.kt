package com.phonecam.app.ui

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import com.phonecam.engine.EngineState
import com.phonecam.engine.PhoneCamEngine

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun StreamScreen(onBack: () -> Unit, onPair: () -> Unit, vm: StreamViewModel = viewModel()) {
    val ui by vm.ui.collectAsStateWithLifecycle()
    val engine by vm.engine.collectAsStateWithLifecycle()
    val stats by vm.stats.collectAsStateWithLifecycle()
    val pairing by vm.pairing.collectAsStateWithLifecycle()
    val context = LocalContext.current
    val live = engine.state == EngineState.STARTING || engine.state == EngineState.STREAMING

    fun granted(p: String) = ContextCompat.checkSelfPermission(context, p) == PackageManager.PERMISSION_GRANTED
    val needed = buildList {
        if (!ui.voiceOnly) add(Manifest.permission.CAMERA)
        if (ui.mic || ui.voiceOnly) add(Manifest.permission.RECORD_AUDIO)
        // Notifications need a runtime grant only from Android 13 (API 33).
        if (Build.VERSION.SDK_INT >= 33) add(Manifest.permission.POST_NOTIFICATIONS)
    }
    val missing = needed.filterNot { granted(it) }

    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { result ->
        // Camera is essential. A refused microphone or notification does not block the stream.
        if (granted(if (ui.voiceOnly) Manifest.permission.RECORD_AUDIO else Manifest.permission.CAMERA)) vm.start()
        else { /* stay put; the explanation card below remains visible */ }
        @Suppress("UNUSED_EXPRESSION") result
    }

    Page("Stream", onBack) {
        Column(Modifier.fillMaxSize()) {
            // The preview sits outside the scrolling area: SurfaceViews flicker inside scrolling content.
            // It is optional: with it off there is no preview Surface, so the camera feeds only the encoder.
            if (!ui.voiceOnly && ui.showPreview) {
                val aspect = ui.mode?.let { it.width.toFloat() / it.height } ?: (16f / 9f)
                Box(
                    Modifier.padding(horizontal = 16.dp).fillMaxWidth().aspectRatio(aspect)
                        .clip(RoundedCornerShape(10.dp)).background(Color.Black),
                    contentAlignment = Alignment.Center,
                ) {
                    CameraPreview(ui.mode?.previewWidth ?: 1280, ui.mode?.previewHeight ?: 720)
                    if (!live) Text("Preview appears while streaming", color = Palette.Muted)
                }
            }

            Column(
                Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(ContentPadding),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                ui.loadError?.let { Text(it, color = Palette.Danger) }
                if (ui.loading) Text("Reading camera and encoder…", color = Palette.Muted)
                if (ui.caps != null && ui.caps?.encoder == null) Text("This phone has no H.264 encoder.", color = Palette.Danger)

                SwitchRow(
                    "Voice only (no camera)",
                    "Send just the microphone. The camera stays off and the PC camera shows no picture.",
                    ui.voiceOnly, !live, Palette.Accent,
                ) { vm.setVoiceOnly(it) }
                if (!ui.voiceOnly) SwitchRow(
                    "Show camera live view",
                    "Off saves battery and heat; the stream is not affected.",
                    ui.showPreview, true, Palette.Accent,
                ) { vm.setShowPreview(it) }

                if (!ui.voiceOnly) Label("Camera")
                if (!ui.voiceOnly) FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    ui.caps?.cameras?.forEach { c ->
                        FilterChip(
                            selected = c.id == ui.camera?.id,
                            enabled = !live,
                            onClick = { vm.selectCamera(c) },
                            label = { Text("${c.facing} (${c.id})") },
                        )
                    }
                }

                if (!ui.voiceOnly) Label("Quality")
                if (!ui.voiceOnly) FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    ui.camera?.modes?.forEach { m ->
                        FilterChip(
                            selected = m == ui.mode,
                            enabled = !live,
                            onClick = { vm.selectMode(m) },
                            label = { Text("${m.label}  ${m.width}×${m.height}") },
                        )
                    }
                }
                if (!ui.voiceOnly) ui.mode?.let { Text("Bitrate ${"%.1f".format(it.bitrate / 1e6)} Mbps · H.264 Baseline", color = Palette.Muted, fontSize = 12.sp) }

                SwitchRow("Send microphone", if (ui.voiceOnly) "Always on in voice-only mode." else null, ui.mic || ui.voiceOnly, !live && !ui.voiceOnly, Palette.Accent) { vm.setMic(it) }
                if (ui.micRefused && !ui.voiceOnly && live) Text("Mic off: permission refused", color = Palette.Danger)
                if (pairing == null) {
                    Card(colors = CardDefaults.cardColors(containerColor = Palette.Surface), modifier = Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            Text("Pair with your PC first. Only a paired PC can connect, and the stream is encrypted.", color = Palette.Muted, fontSize = 12.sp)
                            Button(onClick = onPair) { Text("Pair with PC") }
                        }
                    }
                }

                if (missing.isNotEmpty() && !live) {
                    Card(colors = CardDefaults.cardColors(containerColor = Palette.Surface)) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Text("Permissions", color = Palette.Text)
                            if (!ui.voiceOnly) Text("Camera: to capture the picture you send to the PC.", color = Palette.Muted, fontSize = 12.sp)
                            if (ui.mic || ui.voiceOnly) Text("Microphone: to send your voice.", color = Palette.Muted, fontSize = 12.sp)
                            if (Build.VERSION.SDK_INT >= 33) {
                                Text("Notifications: to show that the camera is live and give you a Stop button.", color = Palette.Muted, fontSize = 12.sp)
                            }
                        }
                    }
                }

                Button(
                    onClick = {
                        if (live) vm.stop()
                        else if (missing.isEmpty()) vm.start()
                        else launcher.launch(missing.toTypedArray())
                    },
                    enabled = (ui.voiceOnly || ui.mode != null) && (pairing != null || live),
                    modifier = Modifier.fillMaxWidth(),
                    colors = if (live) ButtonDefaults.buttonColors(containerColor = Palette.Danger) else ButtonDefaults.buttonColors(),
                ) { Text(if (live) "Stop" else "Start streaming") }

                Card(colors = CardDefaults.cardColors(containerColor = Palette.Surface), modifier = Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        Text("State: ${engine.state.name.lowercase()}", color = Palette.Text)
                        engine.message?.let { Text(it, color = Palette.Danger) }
                        if (engine.state == EngineState.STREAMING && engine.address != null) {
                            Text("This phone: ${engine.address}:${engine.port ?: 47110}", color = Palette.Muted, fontSize = 12.sp)
                        }
                        stats?.let {
                            val pc = if (it.clientConnected) "PC connected" else "no PC"
                            val line = if (ui.voiceOnly) "voice only · $pc · mic blocks ${it.audioBlocks}"
                            else "%.1f fps · %.2f Mbps · %s · queue %d ms · dropped %d · mic blocks %d".format(
                                it.fps, it.bitrateKbps / 1000, pc, it.queueMs, it.droppedVideo, it.audioBlocks,
                            )
                            Text(line, color = Palette.Muted, fontSize = 12.sp)
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun Label(text: String) = Text(text.uppercase(), color = Palette.Muted, fontSize = 12.sp, letterSpacing = 1.sp)

@Composable
private fun SwitchRow(title: String, note: String?, checked: Boolean, enabled: Boolean, color: Color, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Column(Modifier.weight(1f)) {
            Text(title, color = Palette.Text)
            note?.let { Text(it, color = Palette.Muted, fontSize = 12.sp) }
        }
        Switch(
            checked = checked, onCheckedChange = onChange, enabled = enabled,
            colors = SwitchDefaults.colors(checkedTrackColor = color, checkedThumbColor = Palette.Background),
        )
    }
}

/** The engine's second Camera2 target. Fixed buffer size = a size Camera2 can serve (see QualityMode). */
@Composable
private fun CameraPreview(width: Int, height: Int) {
    AndroidView(
        modifier = Modifier.fillMaxSize(),
        factory = { ctx ->
            SurfaceView(ctx).apply {
                holder.addCallback(object : SurfaceHolder.Callback {
                    override fun surfaceCreated(h: SurfaceHolder) = Unit
                    override fun surfaceChanged(h: SurfaceHolder, format: Int, w: Int, hh: Int) {
                        PhoneCamEngine.setPreviewSurface(h.surface)
                    }
                    override fun surfaceDestroyed(h: SurfaceHolder) {
                        PhoneCamEngine.setPreviewSurface(null)
                    }
                })
            }
        },
        update = { it.holder.setFixedSize(width, height) },
    )
}
