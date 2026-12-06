package com.example.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable

private val ColorTokenDivider = androidx.compose.ui.graphics.Color(0xFF232D27)

private val TacticalDarkColorScheme = darkColorScheme(
    primary = PhosphorAmber,
    onPrimary = ObsidianBase,
    primaryContainer = PhosphorAmberContainer,
    onPrimaryContainer = PhosphorAmber,
    secondary = SignalEmerald,
    onSecondary = ObsidianBase,
    secondaryContainer = SignalEmeraldContainer,
    onSecondaryContainer = SignalEmerald,
    tertiary = SteelSage,
    onTertiary = ObsidianBase,
    background = ObsidianBase,
    onBackground = TitaniumText,
    surface = GunmetalSurface,
    onSurface = TitaniumText,
    surfaceVariant = GunmetalElevated,
    onSurfaceVariant = MutedTitanium,
    surfaceContainerHigh = GunmetalElevated,
    surfaceContainerHighest = GunmetalHighest,
    outline = HairlineOutline,
    outlineVariant = ColorTokenDivider,
    error = WarningCoral,
    onError = ObsidianBase,
    errorContainer = WarningCoralContainer,
    onErrorContainer = WarningCoral
)

@Composable
fun PeaceWalkerTheme(
    content: @Composable () -> Unit
) {
    MaterialTheme(
        colorScheme = TacticalDarkColorScheme,
        typography = AppTypography,
        content = content
    )
}
