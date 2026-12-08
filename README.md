# Spotify Radio for LARP

**v1.1.0 pre-release · Windows x64 · Alex Guale Muñoz**

Listen to Spotify desktop through the game's native radio selector. This pre-release uses the WKTT slot for Spotify Radio. Music plays in stereo inside the cabin and follows the vehicle outside, with directional audio and distance attenuation.

## Features

- Custom station logo and a Spotify Radio label in the Spanish game localization.
- Track title and artist in the native selector via Windows GSMTC. Reopen the selector to see the current track.
- Real-time WASAPI capture of Spotify desktop and spatial playback through XAudio2. No Spotify API key required.
- Automatic pause and resume with the map and pause menu. Tracks paused manually stay paused.
- Playback follows the vehicle's radio state. Changing stations or turning the receiver off silences the mod's audio.
- Adjustable master, cabin and exterior levels in `mods/SpotifyRadio.ini`.

## Requirements

- Windows x64 with support for WASAPI process loopback.
- A working LARP installation with ViceHook and the Xbox Series 1.0.2.1 game build. The installer checks the original game resources before applying its changes. The confirmed setup used LarpCity 1.2.4 for Windows NVIDIA and ViceHook 0.3.2.
- Node.js on Windows for the installer, plus the Spotify desktop app playing locally on **This computer**.
- A separate playback endpoint whose direct Spotify audio is physically inaudible. The game and the mod's spatial output use your usual Windows speakers or headphones.

The release provides the mod binaries, configuration, installer and uninstaller, patch tools, custom artwork and the English/Spanish `README.txt`. Obtain LARP, ViceHook, Node.js, Spotify and the game separately.

## Install

1. Download `SpotifyRadio-v1.1.0-pre-release.zip` from **Releases** and extract it into a new folder.
2. Close LARP and open PowerShell in the extracted folder. Install the mod using the path to your LARP folder.

   ```powershell
   node .\Install.mjs install "YOUR_LARP_FOLDER"
   ```

   If LARP's `game-dir.txt` is missing or points to the wrong location, add the game folder as the last argument.
3. Start a track in Spotify desktop. In **Settings → System → Sound → Volume mixer**, assign **Spotify only** to a separate output you have verified is inaudible. Keep Windows and LARP on your main output.
4. With LARP closed and Spotify playing, confirm the assigned endpoint.

   ```powershell
   node .\Install.mjs audio "YOUR_LARP_FOLDER"
   ```

5. Launch LARP, enter a vehicle with an active receiver and select **Spotify Radio**. Keep Spotify running in the background.

See [README.txt](README.txt) for the automatic routing option, troubleshooting and the Spanish instructions.

## Uninstall

Close LARP with Spotify still running and wait for the helpers to exit. In PowerShell, from the extracted release folder, run:

```powershell
node .\Install.mjs uninstall "YOUR_LARP_FOLDER"
```

The uninstaller verifies and restores the two game resources. If you changed Spotify's output manually in Windows, return only that app to its previous output.

## Known limitations

- This pre-release was verified on one PC. Other computers, Windows audio configurations, adapters and game builds are still pending validation.
- The station uses the WKTT slot. The station name change applies to the Spanish localization.
- Track text may remain stale while the selector stays open.
- If the helper cannot verify a safe Spotify route, it leaves spatial playback disabled. Automatic routing, device changes and recovery still need wider testing.
- VB-CABLE may provide an alternate endpoint. Compatibility remains unverified and the mod does not install it.

## Build from source

Run `build.cmd` with the Visual Studio desktop C++ tools and a Windows SDK that includes Union Metadata. The script uses the Windows .NET Framework C# compiler for the GSMTC helper and builds the mod files in `build/mods`.

## Credits and license

LarpCity provides the runtime and mod loader. ViceHook provides game integration. Windows provides WASAPI, XAudio2 and GSMTC. SixNG and Xbox-Radio-Modding were references for the texture format. EarTrumpet's research documents the per-application routing interfaces.

Spotify Radio is licensed under [GPL-3.0-or-later](LICENSE). The release archive contains no original game resources.
