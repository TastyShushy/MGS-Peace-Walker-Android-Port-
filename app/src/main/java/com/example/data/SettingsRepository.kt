package com.example.data

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import com.example.model.FpsTarget
import com.example.model.GraphicsBackendPreference
import com.example.model.LauncherSettings
import com.example.model.PerformanceProfile
import com.example.model.ResolutionTier
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

private val Context.settingsDataStore: DataStore<Preferences> by preferencesDataStore(name = "pw_launcher_settings")

class SettingsRepository(private val context: Context) {

    private object Keys {
        val ADVANCED_MODE = booleanPreferencesKey("advanced_mode")
        val PROFILE = stringPreferencesKey("performance_profile")
        val BACKEND = intPreferencesKey("backend_preference")
        val RESOLUTION_TIER = intPreferencesKey("resolution_tier")
        val RESOLUTION_SCALE = floatPreferencesKey("resolution_scale")
        val FPS_TARGET = intPreferencesKey("fps_target")
        val DYNAMIC_RESOLUTION = booleanPreferencesKey("dynamic_resolution")
        val ANISOTROPIC_LEVEL = intPreferencesKey("anisotropic_level")
        val SHOW_OVERLAY = booleanPreferencesKey("show_performance_overlay")
    }

    val settingsFlow: Flow<LauncherSettings> = context.settingsDataStore.data.map { prefs ->
        LauncherSettings(
            advancedMode = prefs[Keys.ADVANCED_MODE] ?: false,
            profile = PerformanceProfile.fromName(prefs[Keys.PROFILE] ?: PerformanceProfile.BALANCED.name),
            backendPreference = GraphicsBackendPreference.fromCode(prefs[Keys.BACKEND] ?: 0),
            resolutionTier = ResolutionTier.fromCode(prefs[Keys.RESOLUTION_TIER] ?: ResolutionTier.R720P.nativeCode),
            resolutionScale = prefs[Keys.RESOLUTION_SCALE] ?: 1.0f,
            fpsTarget = FpsTarget.fromFps(prefs[Keys.FPS_TARGET] ?: 60),
            dynamicResolution = prefs[Keys.DYNAMIC_RESOLUTION] ?: true,
            anisotropicLevel = prefs[Keys.ANISOTROPIC_LEVEL] ?: 1,
            showPerformanceOverlay = prefs[Keys.SHOW_OVERLAY] ?: true
        )
    }

    suspend fun saveSettings(settings: LauncherSettings) {
        context.settingsDataStore.edit { prefs ->
            prefs[Keys.ADVANCED_MODE] = settings.advancedMode
            prefs[Keys.PROFILE] = settings.profile.name
            prefs[Keys.BACKEND] = settings.backendPreference.nativeCode
            prefs[Keys.RESOLUTION_TIER] = settings.resolutionTier.nativeCode
            prefs[Keys.RESOLUTION_SCALE] = settings.resolutionScale
            prefs[Keys.FPS_TARGET] = settings.fpsTarget.fps
            prefs[Keys.DYNAMIC_RESOLUTION] = settings.dynamicResolution
            prefs[Keys.ANISOTROPIC_LEVEL] = settings.anisotropicLevel
            prefs[Keys.SHOW_OVERLAY] = settings.showPerformanceOverlay
        }
    }
}
