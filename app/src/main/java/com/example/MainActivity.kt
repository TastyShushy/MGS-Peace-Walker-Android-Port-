package com.example

import android.content.pm.ActivityInfo
import android.os.Bundle
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Build
import androidx.compose.material.icons.filled.Dashboard
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Tune
import androidx.compose.material.icons.outlined.Build
import androidx.compose.material.icons.outlined.Dashboard
import androidx.compose.material.icons.outlined.FolderOpen
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Tune
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationRail
import androidx.compose.material3.NavigationRailItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.example.ui.screens.DiagnosticsScreen
import com.example.ui.screens.GameDataScreen
import com.example.ui.screens.HomeScreen
import com.example.ui.screens.RendererTestScreen
import com.example.ui.screens.SettingsScreen
import com.example.ui.theme.PeaceWalkerTheme
import com.example.viewmodel.LauncherViewModel
import kotlin.math.abs
import kotlin.math.roundToInt

enum class LauncherDestination(
    val labelRes: Int,
    val selectedIcon: ImageVector,
    val unselectedIcon: ImageVector,
    val testTag: String
) {
    HOME(R.string.nav_home, Icons.Filled.Dashboard, Icons.Outlined.Dashboard, "nav_home"),
    RENDERER(R.string.nav_renderer, Icons.Filled.PlayArrow, Icons.Outlined.PlayArrow, "nav_renderer"),
    GAME_DATA(R.string.nav_gamedata, Icons.Filled.FolderOpen, Icons.Outlined.FolderOpen, "nav_gamedata"),
    SETTINGS(R.string.nav_settings, Icons.Filled.Tune, Icons.Outlined.Tune, "nav_settings"),
    DIAGNOSTICS(R.string.nav_diagnostics, Icons.Filled.Build, Icons.Outlined.Build, "nav_diagnostics")
}

private object PspCtrlBits {
    const val SELECT = 0x000001
    const val START = 0x000008
    const val UP = 0x000010
    const val RIGHT = 0x000020
    const val DOWN = 0x000040
    const val LEFT = 0x000080
    const val LTRIGGER = 0x000100
    const val RTRIGGER = 0x000200
    const val TRIANGLE = 0x001000
    const val CIRCLE = 0x002000
    const val CROSS = 0x004000
    const val SQUARE = 0x008000
    const val HOME = 0x010000
}

class MainActivity : ComponentActivity() {

    private val launcherViewModel: LauncherViewModel by viewModels()

    private var pspButtonsMask: Int = 0
    private var analogX: Int = 128
    private var analogY: Int = 128
    private var rightX: Int = 128
    private var rightY: Int = 128

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            PeaceWalkerTheme {
                PeaceWalkerApp(
                    viewModel = launcherViewModel,
                    onFullscreenModeChanged = { fullscreen ->
                        applyFullscreenLandscape(fullscreen)
                    }
                )
            }
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val isGamepad = (event.source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (event.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK ||
            (event.source and InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD

        if (isGamepad) {
            val bit = mapKeyCodeToPspBit(event.keyCode)
            if (bit != 0) {
                when (event.action) {
                    KeyEvent.ACTION_DOWN -> {
                        pspButtonsMask = pspButtonsMask or bit
                        pushControllerState()
                        if (launcherViewModel.uiState.value.runtimeStatus.isRunning) return true
                    }
                    KeyEvent.ACTION_UP -> {
                        pspButtonsMask = pspButtonsMask and bit.inv()
                        pushControllerState()
                        if (launcherViewModel.uiState.value.runtimeStatus.isRunning) return true
                    }
                }
            }
        }
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        val isJoystick = (event.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK &&
            event.action == MotionEvent.ACTION_MOVE

        if (isJoystick) {
            analogX = axisToByte(event.getAxisValue(MotionEvent.AXIS_X))
            analogY = axisToByte(event.getAxisValue(MotionEvent.AXIS_Y))

            val rxRaw = event.getAxisValue(MotionEvent.AXIS_Z).let {
                if (abs(it) > 0.01f) it else event.getAxisValue(MotionEvent.AXIS_RX)
            }
            val ryRaw = event.getAxisValue(MotionEvent.AXIS_RZ).let {
                if (abs(it) > 0.01f) it else event.getAxisValue(MotionEvent.AXIS_RY)
            }
            rightX = axisToByte(rxRaw)
            rightY = axisToByte(ryRaw)

            val hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X)
            val hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
            var dpadMask = 0
            if (hatX < -0.5f) dpadMask = dpadMask or PspCtrlBits.LEFT
            if (hatX > 0.5f) dpadMask = dpadMask or PspCtrlBits.RIGHT
            if (hatY < -0.5f) dpadMask = dpadMask or PspCtrlBits.UP
            if (hatY > 0.5f) dpadMask = dpadMask or PspCtrlBits.DOWN

            val dpadAll = PspCtrlBits.UP or PspCtrlBits.DOWN or PspCtrlBits.LEFT or PspCtrlBits.RIGHT
            pspButtonsMask = (pspButtonsMask and dpadAll.inv()) or dpadMask

            pushControllerState()
            if (launcherViewModel.uiState.value.runtimeStatus.isRunning) return true
        }
        return super.dispatchGenericMotionEvent(event)
    }

    private fun pushControllerState() {
        launcherViewModel.updateControllerInput(pspButtonsMask, analogX, analogY, rightX, rightY)
    }

    private fun axisToByte(value: Float): Int {
        val deadzoned = if (abs(value) < 0.08f) 0f else value.coerceIn(-1f, 1f)
        return ((deadzoned + 1f) * 127.5f).roundToInt().coerceIn(0, 255)
    }

    private fun mapKeyCodeToPspBit(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A -> PspCtrlBits.CROSS
        KeyEvent.KEYCODE_BUTTON_B -> PspCtrlBits.CIRCLE
        KeyEvent.KEYCODE_BUTTON_X -> PspCtrlBits.SQUARE
        KeyEvent.KEYCODE_BUTTON_Y -> PspCtrlBits.TRIANGLE
        KeyEvent.KEYCODE_BUTTON_L1 -> PspCtrlBits.LTRIGGER
        KeyEvent.KEYCODE_BUTTON_R1 -> PspCtrlBits.RTRIGGER
        KeyEvent.KEYCODE_BUTTON_START -> PspCtrlBits.START
        KeyEvent.KEYCODE_BUTTON_SELECT -> PspCtrlBits.SELECT
        KeyEvent.KEYCODE_BUTTON_MODE -> PspCtrlBits.HOME
        KeyEvent.KEYCODE_DPAD_UP -> PspCtrlBits.UP
        KeyEvent.KEYCODE_DPAD_DOWN -> PspCtrlBits.DOWN
        KeyEvent.KEYCODE_DPAD_LEFT -> PspCtrlBits.LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> PspCtrlBits.RIGHT
        else -> 0
    }

    private fun applyFullscreenLandscape(fullscreen: Boolean) {
        val controller = WindowCompat.getInsetsController(window, window.decorView)
        if (fullscreen) {
            requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            controller.systemBarsBehavior =
                WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            controller.hide(WindowInsetsCompat.Type.systemBars())
        } else {
            requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
            controller.show(WindowInsetsCompat.Type.systemBars())
        }
    }
}

@Composable
fun PeaceWalkerApp(
    viewModel: LauncherViewModel,
    onFullscreenModeChanged: (Boolean) -> Unit
) {
    val uiState by viewModel.uiState.collectAsStateWithLifecycle()
    var currentDestination by rememberSaveable { mutableStateOf(LauncherDestination.HOME) }
    var isFullscreenRenderer by rememberSaveable { mutableStateOf(false) }

    DisposableEffect(isFullscreenRenderer) {
        onFullscreenModeChanged(isFullscreenRenderer)
        onDispose {
            if (isFullscreenRenderer) {
                onFullscreenModeChanged(false)
            }
        }
    }

    BackHandler(enabled = isFullscreenRenderer || currentDestination != LauncherDestination.HOME) {
        if (isFullscreenRenderer) {
            isFullscreenRenderer = false
        } else {
            currentDestination = LauncherDestination.HOME
        }
    }

    if (isFullscreenRenderer && currentDestination == LauncherDestination.RENDERER) {
        RendererTestScreen(
            uiState = uiState,
            isFullscreen = true,
            onToggleFullscreen = { isFullscreenRenderer = false },
            onToggleOverlay = {
                viewModel.updateSettings { it.copy(showPerformanceOverlay = !it.showPerformanceOverlay) }
            },
            onSwitchBackend = viewModel::switchBackendLive,
            onSelectFps = { fps ->
                viewModel.updateSettings { it.copy(fpsTarget = fps) }
            },
            onStartRuntime = viewModel::startPeaceWalkerRuntime,
            onStopRuntime = viewModel::stopPeaceWalkerRuntime,
            onSurfaceCreated = viewModel::onSurfaceCreated,
            onSurfaceChanged = viewModel::onSurfaceChanged,
            onSurfaceDestroyed = viewModel::onSurfaceDestroyed,
            modifier = Modifier.fillMaxSize()
        )
        return
    }

    BoxWithConstraints(modifier = Modifier.fillMaxSize()) {
        val useNavigationRail = maxWidth >= 680.dp

        if (useNavigationRail) {
            Scaffold(
                containerColor = MaterialTheme.colorScheme.background,
                contentWindowInsets = WindowInsets.safeDrawing
            ) { innerPadding ->
                Row(
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(innerPadding)
                ) {
                    NavigationRail(
                        containerColor = MaterialTheme.colorScheme.surface
                    ) {
                        LauncherDestination.entries.forEach { dest ->
                            val selected = currentDestination == dest
                            NavigationRailItem(
                                selected = selected,
                                onClick = { currentDestination = dest },
                                icon = {
                                    Icon(
                                        imageVector = if (selected) dest.selectedIcon else dest.unselectedIcon,
                                        contentDescription = stringResource(dest.labelRes)
                                    )
                                },
                                label = { Text(stringResource(dest.labelRes), style = MaterialTheme.typography.labelSmall) },
                                modifier = Modifier.testTag(dest.testTag)
                            )
                        }
                    }

                    Box(modifier = Modifier.weight(1f).fillMaxSize()) {
                        DestinationHost(
                            destination = currentDestination,
                            uiState = uiState,
                            viewModel = viewModel,
                            onNavigate = { currentDestination = it },
                            onEnterFullscreen = {
                                currentDestination = LauncherDestination.RENDERER
                                isFullscreenRenderer = true
                            }
                        )
                    }
                }
            }
        } else {
            Scaffold(
                containerColor = MaterialTheme.colorScheme.background,
                contentWindowInsets = WindowInsets.safeDrawing,
                bottomBar = {
                    NavigationBar(containerColor = MaterialTheme.colorScheme.surface) {
                        LauncherDestination.entries.forEach { dest ->
                            val selected = currentDestination == dest
                            NavigationBarItem(
                                selected = selected,
                                onClick = { currentDestination = dest },
                                icon = {
                                    Icon(
                                        imageVector = if (selected) dest.selectedIcon else dest.unselectedIcon,
                                        contentDescription = stringResource(dest.labelRes)
                                    )
                                },
                                label = { Text(stringResource(dest.labelRes), style = MaterialTheme.typography.labelSmall) },
                                modifier = Modifier.testTag(dest.testTag)
                            )
                        }
                    }
                }
            ) { innerPadding ->
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(innerPadding)
                ) {
                    DestinationHost(
                        destination = currentDestination,
                        uiState = uiState,
                        viewModel = viewModel,
                        onNavigate = { currentDestination = it },
                        onEnterFullscreen = {
                            currentDestination = LauncherDestination.RENDERER
                            isFullscreenRenderer = true
                        }
                    )
                }
            }
        }
    }
}

@Composable
private fun DestinationHost(
    destination: LauncherDestination,
    uiState: com.example.viewmodel.LauncherUiState,
    viewModel: LauncherViewModel,
    onNavigate: (LauncherDestination) -> Unit,
    onEnterFullscreen: () -> Unit
) {
    when (destination) {
        LauncherDestination.HOME -> HomeScreen(
            uiState = uiState,
            onOpenRenderer = { onNavigate(LauncherDestination.RENDERER) },
            onOpenGameData = { onNavigate(LauncherDestination.GAME_DATA) },
            onOpenSettings = { onNavigate(LauncherDestination.SETTINGS) },
            onOpenDiagnostics = { onNavigate(LauncherDestination.DIAGNOSTICS) },
            onRefreshProbe = viewModel::refreshHardwareProbe
        )
        LauncherDestination.RENDERER -> RendererTestScreen(
            uiState = uiState,
            isFullscreen = false,
            onToggleFullscreen = onEnterFullscreen,
            onToggleOverlay = {
                viewModel.updateSettings { it.copy(showPerformanceOverlay = !it.showPerformanceOverlay) }
            },
            onSwitchBackend = viewModel::switchBackendLive,
            onSelectFps = { fps -> viewModel.updateSettings { it.copy(fpsTarget = fps) } },
            onStartRuntime = viewModel::startPeaceWalkerRuntime,
            onStopRuntime = viewModel::stopPeaceWalkerRuntime,
            onSurfaceCreated = viewModel::onSurfaceCreated,
            onSurfaceChanged = viewModel::onSurfaceChanged,
            onSurfaceDestroyed = viewModel::onSurfaceDestroyed
        )
        LauncherDestination.GAME_DATA -> GameDataScreen(
            isoResult = uiState.isoResult,
            isInspecting = uiState.isInspectingIso,
            decryptedEbootName = uiState.decryptedEbootName,
            isCopyingEboot = uiState.isCopyingEboot,
            runtimeStatus = uiState.runtimeStatus,
            onSelectIsoUri = viewModel::inspectIsoUri,
            onSelectEbootUri = viewModel::selectDecryptedEbootUri,
            onStartRuntime = viewModel::startPeaceWalkerRuntime,
            onStopRuntime = viewModel::stopPeaceWalkerRuntime,
            onOpenViewport = { onNavigate(LauncherDestination.RENDERER) }
        )
        LauncherDestination.SETTINGS -> SettingsScreen(
            uiState = uiState,
            onApplyProfile = viewModel::applyProfile,
            onUpdateSettings = viewModel::updateSettings
        )
        LauncherDestination.DIAGNOSTICS -> DiagnosticsScreen(
            uiState = uiState,
            onSelectIsoUri = viewModel::inspectIsoUri,
            onRefreshEbootHeader = viewModel::refreshEbootHeaderDiagnostics,
            onRunLocalEbootDecryption = viewModel::runLocalEbootDecryptionTest
        )
    }
}
