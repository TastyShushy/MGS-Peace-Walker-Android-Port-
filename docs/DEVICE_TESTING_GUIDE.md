# Real Android Device Testing Guide (Phase 1–5 Foundation)

This guide explains how to build, install, and validate the **PW Native** Foundation APK on a real Android 8.0+ smartphone or tablet (such as the **POCO X6 Pro** or any Qualcomm Adreno, ARM Mali, Samsung Xclipse, or PowerVR device).

---

## 1. Prerequisites

- Android device running **Android 8.0 (API 26) or newer** with **USB Debugging** enabled (`Settings -> Developer options -> USB debugging`).
- `adb` (Android Platform Tools) on your workstation.
- Either:
  - Download the `pw-native-arm64-debug-apk` artifact produced by **GitHub Actions** (`.github/workflows/android-ci.yml`), **OR**
  - Build locally using Android Studio / Gradle:
    ```bash
    gradle :app:assembleDebug -PpwAbiFilters=arm64-v8a
    ```
    Output APK path: `app/build/outputs/apk/debug/app-debug.apk`.

---

## 2. Installing on Device

```bash
adb devices
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

---

## 3. Live Diagnostics Logcat Filter

Open a terminal before launching the app to observe native Vulkan, OpenGL ES, and Engine lifecycle logs:

```bash
adb logcat -s PW_Vulkan:I PW_GLES:I PW_Engine:I AndroidRuntime:E
```

---

## 4. Verification Checklist on Physical Hardware

1. **Launch & Hardware Probe (Command Deck):**
   - Confirm the status badge shows **`NDK LOADED`** (proving `libpw_native.so` loaded cleanly on ARM64).
   - Verify **GPU Vendor**, **GPU Model**, **Vulkan API version**, **OpenGL ES version**, **Max 2D Texture**, **Display Refresh Rate**, and **Thermal Status** match your device (e.g., on POCO X6 Pro: ARM Mali-G615 MC6, Vulkan 1.3, 120 Hz max).
2. **Vulkan Primary Testbed (`Renderer` Tab):**
   - Select **Auto (Vulkan -> GLES)** or **Vulkan Only**.
   - Confirm the animated calibration grid, phosphor-amber radar sweep line, and orbiting emerald reticle render smoothly.
   - Verify the **Performance Overlay** displays `HUD // VULKAN`, live FPS, frame-time sparkline, surface dimensions, memory usage, and thermal status.
   - Tap the **Fullscreen** icon to test landscape immersive mode; press Android Back or Exit Fullscreen to verify clean swapchain resize without crashes or leaks.
3. **OpenGL ES Fallback Verification (`Renderer` Tab):**
   - Tap the **OpenGL ES Fallback** chip live while the surface is active.
   - Confirm the viewport transitions smoothly to the GLSL shader calibration ring (`HUD // OPENGL ES`) and logcat reports `PW_GLES: OpenGL ES initialized`.
4. **Hardware-Gated Settings (`Config` Tab):**
   - Toggle **Advanced** mode on.
   - Verify any resolution tier exceeding GPU texture/memory limits or any FPS target above your display's maximum refresh rate is visibly marked **UNAVAILABLE** with an explanation.
   - Toggle settings, force-close the app, and relaunch to confirm DataStore persistence.
5. **User-Supplied `ULUS-10509` ISO Validation (`Game Data` Tab):**
   - Copy your legally owned *Metal Gear Solid: Peace Walker* (USA) `.iso` backup to device storage (e.g., `Downloads/`).
   - Tap **Select User-Supplied PSP ISO (.iso)** (uses zero-permission Android SAF).
   - Confirm the inspector reports:
     - `ULUS-10509 MATCH`
     - `PARAM.SFO DISC_ID = ULUS10509`
     - `EBOOT.BIN Format`: `Encrypted PSP PRX (~PSP)` (retail) or `Decrypted MIPS ELF` (if decrypted)
     - Non-empty SHA-256 checksums for `EBOOT.BIN` and `PARAM.SFO`.
6. **Record Results:**
   - Log your exact device model, Android build, Vulkan driver version, and observed FPS/pass/fail results into `/docs/COMPATIBILITY_MATRIX.md`.
