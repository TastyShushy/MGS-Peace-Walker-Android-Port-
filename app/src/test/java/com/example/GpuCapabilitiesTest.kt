package com.example

import com.example.model.FpsTarget
import com.example.model.GpuCapabilitiesModel
import com.example.model.ResolutionTier
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GpuCapabilitiesTest {

    @Test
    fun `flagship Vulkan GPU supports up to 4K when memory and texture limits allow`() {
        val flagship = GpuCapabilitiesModel(
            nativeLoaded = true,
            vulkanSupported = true,
            glesSupported = true,
            glesMajor = 3,
            maxTextureDimension2D = 16384,
            estimatedMemoryBudgetMb = 4096,
            isSoftwareRenderer = false
        )

        assertTrue(flagship.evaluateResolutionSupport(ResolutionTier.PSP_NATIVE).supported)
        assertTrue(flagship.evaluateResolutionSupport(ResolutionTier.R1080P).supported)
        assertTrue(flagship.evaluateResolutionSupport(ResolutionTier.R1440P).supported)
        assertTrue(flagship.evaluateResolutionSupport(ResolutionTier.R4K).supported)
    }

    @Test
    fun `entry level GLES2 GPU gates out 1440p and 4K with explanation`() {
        val lowEnd = GpuCapabilitiesModel(
            nativeLoaded = true,
            vulkanSupported = false,
            glesSupported = true,
            glesMajor = 2,
            maxTextureDimension2D = 2048,
            estimatedMemoryBudgetMb = 512,
            isSoftwareRenderer = false
        )

        assertTrue(lowEnd.evaluateResolutionSupport(ResolutionTier.R720P).supported)
        assertFalse(lowEnd.evaluateResolutionSupport(ResolutionTier.R1440P).supported)
        assertFalse(lowEnd.evaluateResolutionSupport(ResolutionTier.R4K).supported)
    }

    @Test
    fun `fps target respects device display maximum refresh rate`() {
        val gpu = GpuCapabilitiesModel(nativeLoaded = true, vulkanSupported = true)

        assertTrue(gpu.evaluateFpsSupport(FpsTarget.FPS_30, 60f).supported)
        assertTrue(gpu.evaluateFpsSupport(FpsTarget.FPS_60, 60f).supported)
        assertFalse(gpu.evaluateFpsSupport(FpsTarget.FPS_90, 60f).supported)
        assertFalse(gpu.evaluateFpsSupport(FpsTarget.FPS_120, 60f).supported)

        assertTrue(gpu.evaluateFpsSupport(FpsTarget.FPS_90, 120f).supported)
        assertTrue(gpu.evaluateFpsSupport(FpsTarget.FPS_120, 120f).supported)
        assertTrue(gpu.evaluateFpsSupport(FpsTarget.UNLOCKED, 60f).supported)
    }
}
