# CS2 Auto Music & Volume Controller

> **Türkçe:** Dokümantasyonun Türkçe sürümü için [README.tr.md](README.tr.md) dosyasına bakın.

A lightweight, VAC-safe, event-driven background utility for **Counter-Strike 2** that automatically manages media playback and audio session volumes (game & music) using **Game State Integration (GSI)**.

## Features
- **VAC-Safe GSI Integration:** Reads CS2's official local JSON telemetry (`127.0.0.1:3000`) without touching game memory or files outside `cfg`. Auto-generates `gamestate_integration_music.cfg` on startup.
- **Smart Round & Match Automation:** Automatically pauses/resumes media or adjusts music/game volumes based on live state (alive combat vs. dead, warmup, freezetime, or round end).
- **Bomb Focus Mode:** Lowers music and prioritizes game audio when the C4 bomb is planted.
- **Smooth Audio Fading:** Uses Windows WASAPI audio sessions with event-driven fading instead of abrupt volume jumps.
- **Keyboard & Mouse Hotkey:** Toggle automation on/off anytime using keyboard keys (such as `F9`) or mouse buttons (`Mouse 3`, `Mouse 4`, `Mouse 5`).
- **Low Resource Footprint & Auto-Exit:** Event-driven threads keep idle CPU near `0%` with minimal RAM usage, and the app automatically closes when `cs2.exe` exits.
- **Steam Launch Integration:** Copies a ready-to-use Steam launch option (`"path\to\CS2_OtoMuzik.exe" %command%`) that starts the controller and launches CS2 seamlessly.

## Installation & Setup
1. Download the latest `CS2_OtoMuzik.exe` from the **Releases** page and place it in a permanent folder.
2. Run `CS2_OtoMuzik.exe` once so it automatically creates `gamestate_integration_music.cfg` inside your CS2 `cfg` folder.
3. Click **Steam Komutu** in the app window to copy the launch command to your clipboard.
4. Open **Steam -> Library -> Right-click Counter-Strike 2 -> Properties -> General -> Launch Options** and paste the command:
   ```text
   "C:\Path\To\CS2_OtoMuzik.exe" %command%