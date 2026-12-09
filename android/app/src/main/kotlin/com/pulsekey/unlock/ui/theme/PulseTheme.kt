package com.pulsekey.unlock.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

val BgDark = Color(0xFF080D1A)
val CardDark = Color(0xFF0F172A)
val CardBorder = Color(0xFF1E293B)
val CyanAccent = Color(0xFF22D3EE)
val TealAccent = Color(0xFF06B6D4)
val GreenOk = Color(0xFF34D399)
val AmberWarn = Color(0xFFFBBF24)
val RoseErr = Color(0xFFFB7185)
val TextPrimary = Color(0xFFF1F5F9)
val TextMuted = Color(0xFF94A3B8)

private val DarkPalette = darkColorScheme(
    primary = CyanAccent,
    onPrimary = Color(0xFF04131B),
    secondary = TealAccent,
    background = BgDark,
    surface = CardDark,
    onBackground = TextPrimary,
    onSurface = TextPrimary,
    error = RoseErr
)

@Composable
fun PulseKeyTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = DarkPalette,
        content = content
    )
}
