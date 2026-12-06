package com.example.data

import android.app.ActivityManager
import android.content.Context
import android.hardware.display.DisplayManager
import android.os.Build
import android.os.Debug
import android.os.PowerManager
import android.view.Display
import com.example.model.DeviceEnvironmentInfo

object DeviceSystemProbe {

    fun collect(context: Context): DeviceEnvironmentInfo {
        val abis = Build.SUPPORTED_ABIS?.toList().orEmpty()
        val refreshRates = querySupportedRefreshRates(context)
        val maxHz = refreshRates.maxOrNull() ?: 60f
        val thermal = queryThermalStatus(context)
        val (usedMb, totalMb) = queryMemoryMb(context)

        return DeviceEnvironmentInfo(
            deviceModel = Build.MODEL ?: "Unknown",
            manufacturer = Build.MANUFACTURER ?: "Unknown",
            androidVersion = Build.VERSION.RELEASE ?: "Unknown",
            apiLevel = Build.VERSION.SDK_INT,
            supportedAbis = abis,
            primaryAbi = abis.firstOrNull() ?: "Unknown",
            maxDisplayRefreshHz = maxHz,
            supportedRefreshRatesHz = refreshRates,
            thermalStatusLabel = thermal,
            usedMemoryMb = usedMb,
            totalMemoryMb = totalMb
        )
    }

    private fun querySupportedRefreshRates(context: Context): List<Float> {
        val dm = context.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager
        val display = dm?.getDisplay(Display.DEFAULT_DISPLAY) ?: return listOf(60f)
        val rates = display.supportedModes
            ?.map { it.refreshRate }
            ?.distinctBy { it.toInt() }
            ?.sorted()
            .orEmpty()
        return rates.ifEmpty { listOf(display.refreshRate) }
    }

    private fun queryThermalStatus(context: Context): String {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return "API < 29 (Unavailable)"
        }
        val pm = context.getSystemService(Context.POWER_SERVICE) as? PowerManager
            ?: return "Unavailable"
        return when (pm.currentThermalStatus) {
            PowerManager.THERMAL_STATUS_NONE -> "Nominal (None)"
            PowerManager.THERMAL_STATUS_LIGHT -> "Light"
            PowerManager.THERMAL_STATUS_MODERATE -> "Moderate"
            PowerManager.THERMAL_STATUS_SEVERE -> "Severe (Throttling)"
            PowerManager.THERMAL_STATUS_CRITICAL -> "Critical"
            PowerManager.THERMAL_STATUS_EMERGENCY -> "Emergency"
            PowerManager.THERMAL_STATUS_SHUTDOWN -> "Shutdown Imminent"
            else -> "Unknown"
        }
    }

    private fun queryMemoryMb(context: Context): Pair<Long, Long> {
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        am?.getMemoryInfo(memInfo)
        val totalMb = memInfo.totalMem / (1024L * 1024L)
        val nativeHeapMb = Debug.getNativeHeapAllocatedSize() / (1024L * 1024L)
        val jvmUsedMb = (Runtime.getRuntime().totalMemory() - Runtime.getRuntime().freeMemory()) / (1024L * 1024L)
        return (nativeHeapMb + jvmUsedMb) to totalMb
    }
}
