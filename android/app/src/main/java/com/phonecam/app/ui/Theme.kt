package com.phonecam.app.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

/** Same palette as the Windows app. Dark only. */
object Palette {
    val Background = Color(0xFF15171A)
    val Surface = Color(0xFF1E2125)
    val Border = Color(0xFF2C3036)
    val Text = Color(0xFFE8EAED)
    val Muted = Color(0xFF9AA0A6)
    val Accent = Color(0xFF7EE0A8)
    val Danger = Color(0xFFF28B82)
}

private val Scheme = darkColorScheme(
    primary = Palette.Accent,
    onPrimary = Palette.Background,
    secondary = Palette.Accent,
    background = Palette.Background,
    onBackground = Palette.Text,
    surface = Palette.Surface,
    onSurface = Palette.Text,
    surfaceVariant = Palette.Surface,
    onSurfaceVariant = Palette.Muted,
    outline = Palette.Border,
    error = Palette.Danger,
    onError = Palette.Background,
)

@Composable
fun PhoneCamTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = Scheme, content = content)
}
