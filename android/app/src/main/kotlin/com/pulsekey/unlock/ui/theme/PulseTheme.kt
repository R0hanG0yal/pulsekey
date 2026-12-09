package com.pulsekey.unlock.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color

@Immutable
data class PulseApplePalette(
    val isDark: Boolean,
    val bg: Color,
    val surface: Color,
    val surface2: Color,
    val border: Color,
    val borderStrong: Color,
    val textPrimary: Color,
    val textMuted: Color,
    val priBtnBg: Color,
    val priBtnFg: Color,
    val secBtnBg: Color,
    val secBtnFg: Color,
    val champagneTop: Color,
    val champagneBottom: Color,
    val orbIconTint: Color,
    val green: Color,
    val amber: Color,
    val red: Color
)

val DarkApplePalette = PulseApplePalette(
    isDark = true,
    bg = Color(0xFF0A0A0B),
    surface = Color(0xFF141416),
    surface2 = Color(0xFF1C1C20),
    border = Color(0xFF252529),
    borderStrong = Color(0xFF35353B),
    textPrimary = Color(0xFFF5F5F7),
    textMuted = Color(0xFF8E8E93),
    priBtnBg = Color(0xFFF5F5F7),
    priBtnFg = Color(0xFF0A0A0B),
    secBtnBg = Color(0xFF1A1A1E),
    secBtnFg = Color(0xFFF5F5F7),
    champagneTop = Color(0xFFE7E2D8),
    champagneBottom = Color(0xFFB9B2A5),
    orbIconTint = Color(0xFF141416),
    green = Color(0xFF30D158),
    amber = Color(0xFFFFD60A),
    red = Color(0xFFFF453A)
)

val LightApplePalette = PulseApplePalette(
    isDark = false,
    bg = Color(0xFFF2F2F7),
    surface = Color(0xFFFFFFFF),
    surface2 = Color(0xFFEBEBF0),
    border = Color(0xFFE2E2E8),
    borderStrong = Color(0xFFD0D0D8),
    textPrimary = Color(0xFF111114),
    textMuted = Color(0xFF6E6E73),
    priBtnBg = Color(0xFF111114),
    priBtnFg = Color(0xFFFFFFFF),
    secBtnBg = Color(0xFFE5E5EA),
    secBtnFg = Color(0xFF111114),
    champagneTop = Color(0xFF27272B),
    champagneBottom = Color(0xFF111114),
    orbIconTint = Color(0xFFF5F5F7),
    green = Color(0xFF28CD41),
    amber = Color(0xFFD97706),
    red = Color(0xFFFF3B30)
)

val LocalPulsePalette = staticCompositionLocalOf { DarkApplePalette }

private val DarkScheme = darkColorScheme(
    primary = DarkApplePalette.priBtnBg,
    onPrimary = DarkApplePalette.priBtnFg,
    secondary = DarkApplePalette.secBtnBg,
    background = DarkApplePalette.bg,
    surface = DarkApplePalette.surface,
    onBackground = DarkApplePalette.textPrimary,
    onSurface = DarkApplePalette.textPrimary,
    error = DarkApplePalette.red
)

private val LightScheme = lightColorScheme(
    primary = LightApplePalette.priBtnBg,
    onPrimary = LightApplePalette.priBtnFg,
    secondary = LightApplePalette.secBtnBg,
    background = LightApplePalette.bg,
    surface = LightApplePalette.surface,
    onBackground = LightApplePalette.textPrimary,
    onSurface = LightApplePalette.textPrimary,
    error = LightApplePalette.red
)

@Composable
fun PulseKeyTheme(
    darkTheme: Boolean = true,
    content: @Composable () -> Unit
) {
    val palette = if (darkTheme) DarkApplePalette else LightApplePalette
    val scheme = if (darkTheme) DarkScheme else LightScheme
    CompositionLocalProvider(LocalPulsePalette provides palette) {
        MaterialTheme(
            colorScheme = scheme,
            content = content
        )
    }
}
