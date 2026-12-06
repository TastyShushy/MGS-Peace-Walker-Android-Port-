package com.example

import android.content.Context
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performClick
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [36])
class ExampleRobolectricTest {

    @get:Rule
    val composeRule = createAndroidComposeRule<MainActivity>()

    @Test
    fun `app name string matches synced branding`() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        assertEquals("PW Native", context.getString(R.string.app_name))
    }

    @Test
    fun `command deck navigates cleanly to settings and diagnostics`() {
        composeRule.waitForIdle()
        composeRule.onNodeWithTag("launch_renderer_test_button").assertIsDisplayed()
        composeRule.onNodeWithTag("open_iso_validator_button").assertIsDisplayed()

        composeRule.onNodeWithTag("nav_settings").performClick()
        composeRule.waitForIdle()
        composeRule.onNodeWithTag("advanced_mode_switch").assertIsDisplayed()

        composeRule.onNodeWithTag("nav_diagnostics").performClick()
        composeRule.waitForIdle()
        composeRule.onNodeWithTag("diag_tab_1").performClick()
        composeRule.waitForIdle()
        composeRule.onNodeWithTag("diag_tab_1").assertIsDisplayed()
    }
}
