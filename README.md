# Godroll Launcher

A desktop launcher for quick Destiny 2 weapon search on [Godroll.tv](https://godroll.tv). Built with Qt 6 and QML.

![Platform](https://img.shields.io/badge/Platform-Windows-blue)
![Qt](https://img.shields.io/badge/Qt-6.10.2+-green)
![License](https://img.shields.io/badge/License-MIT-yellow)

<div align="center">
  <img src="docs/screenshot.png" alt="Godroll Launcher Screenshot" width="500">
  <p><em>App screenshot</em></p>
</div>

## Features

### Search
- Search by weapon name, weapon type, frame type, season, damage type, ammo type, equipment slot, or RPM
- Multi-term queries - Type "pulse high-impact void" to find High-Impact Void Pulse Rifles
- Fuzzy matching - Handles typos and partial matches
- Season search - Type "s28", "Season 28", or "Revenant" to filter by season
- Exact ID search - ID mode activates only when the complete numeric query exactly matches a weapon hash; partial hashes are ignored

### Advanced Filters
- **`-h`** - Show only holofoil weapons (or use "holofoil"/"holo" keyword)
- **`-!`** - Show only one weapon per name (removes duplicates)
- **`-*`** - Remove 50-result limit, show all matches
- **`-a`** - Show only Adept/Harrowed/Timelost weapons (or use "adept" keyword)
- **`-e`** - Show only Exotic weapons (or use "exotic" keyword)
- **`-c`** - Show only craftable weapons
- **`-s <source>`** - Filter by source (raid, dungeon, activity, etc.)
- **`-t <perk>`** - Filter by perk or origin trait (e.g., `-t firefly`, `-t kc` for Kill Clip)
- **Damage Types** - Use `solar`, `arc`, `void`, `stasis`, `strand`, `kinetic` keywords
- **Ammo Types** - Use `primary`, `special`, `heavy` keywords
- **Equipment Slots** - Use `kinetic`, `energy`, or `power`; `kinetic` matches Kinetic damage or the Kinetic slot
- **RPM** - Use an exact 2-4 digit value such as `90`, `140`, or `900`; numeric weapon names remain searchable
- **Combined** - Use together like `primary 140 solar hc -c`

### Perk Aliases
Common community shorthand is supported for trait search:
- `kc` → Kill Clip, `mkc` → Multikill Clip
- `ff` → Feeding Frenzy, `tt` → Triple Tap
- `ea` → Envious Arsenal, `recon` → Reconstruction
- `bns` → Bait and Switch, `demo` → Demolitionist

### Keyboard Shortcuts
- **`Alt + G`** - Toggle launcher (works globally)
- **My Inventory** - No shortcut assigned by default; choose one in Settings. With In-app browser enabled, it brings the inventory window to the foreground or hides it if already active
- **`Alt + F4` / `Ctrl + W`** - Close the app window
- **`↑` / `↓`** - Navigate results
- **`Enter`** - Open selected weapon on Godroll.tv
- **`Ctrl + Enter` / `Ctrl + click`** - Open in the normal browser instead of app mode
- **`Middle-click`** - Open weapon without closing launcher
- **`ESC`** - Close launcher or clear search
- **`F5`** - Reload weapon data in the launcher; reload the page in an app window
- **`Ctrl + R`** (`Cmd + R` on macOS) - Reload the app window's page
- **`Ctrl + Shift + R`** (`Cmd + Shift + R`), **`Ctrl + F5`**, **`Shift + F5`** - Reload the app window's page without using its cache
- **`Shift + R`** - Also reload without cache when not typing in a text field

### Interface
- Weapon icons with damage type and ammo indicators
- Animated holofoil badge for holofoil weapons
- Season information with expansion names
- Active filter badges (source filters, trait filters)
- Red craftable filter badge for `-c`
- Tier 3 weapons use a gold border; Tier 5 weapons use the gold border plus five diamonds
- System tray integration
- Auto-start with Windows option

### Auto-Updater
- Checks for updates at startup and when the launcher regains focus after at least 4 hours since the last check. Failed automatic checks retry silently up to 3 times, 30 seconds apart.
- "Update Available" hint in search window (click to open dialog)
- Manual "Check for Updates" from tray menu
- One-click download and install
- Automatic ZIP extraction and file replacement

## Installation

### Download Release
1. Go to [Releases](../../releases)
2. Download the latest `GodrollLauncher-vX.X.X.zip`
3. Extract to your preferred location
4. Run `GodrollLauncher.exe`
5. (Optional) Open Settings from the system tray menu and enable "Start at Login"

### Build from Source

Requirements: Qt 6.10.2+ for MSVC 2022 with Qt WebEngine, WebChannel, Positioning and Shader Tools; Visual Studio 2022 C++ tools; CMake 3.16+. Qt WebEngine is not supported by the MinGW build. Qt 6.10.2 includes the GPU initialization crash fix required by the embedded browser (QTBUG-142720).

```bash
mkdir build
cd build
cmake -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=C:/Qt/6.10.2/msvc2022_64 ..
cmake --build . --config Release
ctest -C Release --output-on-failure
C:/Qt/6.10.2/msvc2022_64/bin/windeployqt --release --compiler-runtime --qmldir ../qml Release/GodrollLauncher.exe
./Release/GodrollLauncher.exe
```

Browser window open/close tests are disabled by default. To run those interactive scenarios explicitly, set `GODROLL_TEST_WINDOW_LIFECYCLE=1` for the test process. Non-interactive regression checks remain enabled.

## Usage

**In-app browser** is enabled by default in Settings and uses bundled Qt WebEngine. Turn it off to use your default browser. **Prefer App Mode** then becomes available: when enabled and Chrome is your default browser, links open in a separate Chrome app window. Its saved preference is preserved while In-app browser is enabled. Ctrl opens a weapon in your default browser once, regardless of these settings. The embedded browser has its own persistent login session, separate from Chrome. Sign-in providers may impose restrictions on embedded browsers, so test your account's login flow before relying on this mode.

Weapons reuse one dedicated window; My Inventory reuses a separate window. Both share the same login session, but navigating or closing one does not replace or close the other.

When In-app browser is enabled, it prepares silently in the background. Browser windows use native window controls, show the page title, and remember their size and position. If you open the browser before it is ready, a preparation screen appears.

Bungie and the allowed PlayStation, Xbox, Steam, Twitch, and Epic sign-in routes open inside the app. Other external links open in your default browser. The in-app login session is separate from your default browser, and provider-specific sign-in restrictions may still apply.

### Search Examples

**Basic Search**
```
ace                    → Ace of Spades
pulse                 → All Pulse Rifles
aggressive            → All Aggressive Frame weapons
void                  → All Void damage weapons
```

**Multi-Term Search**
```
pulse high-impact     → High-Impact Pulse Rifles
void sword            → Void damage Swords
hand cannon solar     → Solar Hand Cannons
```

**Season Search**
```
s28                   → Season 28 weapons
season 28             → Season 28 weapons
revenant              → Season of the Revenant weapons
```

**Ammo, Equipment Slot, RPM & Exact ID Search**
```
primary 140 solar hc -c  -> Craftable 140 RPM Solar Hand Cannons using Primary ammo
energy 140 hc            -> 140 RPM Hand Cannons in the Energy slot
900 heavy                -> 900 RPM Heavy-ammo weapons
1769847435               -> Exact weapon hash match only
1769847                  -> Never treated as a partial hash match
```

**Advanced Filters**
```
-h                    → Holofoil weapons only
-h pulse              → Holofoil Pulse Rifles
-! s28                → Unique weapons from Season 28
-* pulse              → All Pulse Rifles (no limit)
-a                    → All Adept/Harrowed/Timelost weapons
-e                    → All Exotic weapons
-!*h                  → All unique holofoil weapons
exotic hand cannon    → Exotic Hand Cannons
```

**Anti-Champion Filter**
```
-b barrier            → Weapons that counter Barrier Champions
-b overload           → Weapons that counter Overload Champions
-b unstoppable        → Weapons that counter Unstoppable Champions
-b barrier -b overload → Barrier or Overload countering weapons
```

The breaker value resolves from its first unique letter, so `-b b`, `-b o`, and `-b u` work while typing. Anti-champion capabilities come directly from Godroll.tv. The launcher does not infer them from weapon type, frame, hash, or exotic status.

**Source Filter**
```
-s se                 → Salvation's Edge weapons
-s vog                → Vault of Glass weapons
-s gambit             → Gambit weapons
-s trials             → Trials of Osiris weapons
-s nightfall          → Nightfall weapons
-s iron               → Iron Banner weapons
-s duality            → Duality dungeon weapons
-s crotas             → Crota's End weapons
```

**Perk/Trait Filter**
```
-t firefly            → Weapons with Firefly perk
-t kc                 → Weapons with Kill Clip (alias)
-t recon ea           → Weapons with Reconstruction AND Envious Arsenal
void shotgun -t one   → Void Shotguns with One for All
-t destab -e          → Exotic weapons with Destabilizing Rounds
```

**Damage & Ammo Type Filter**
```
solar sniper          → Solar Snipers
void heavy            → Void Heavy weapons
strand primary        → Strand Primary weapons
arc special           → Arc Special weapons
```

### System Tray
- Left-click to show/hide launcher
- Right-click for launcher controls with short hover descriptions
- **Show**, **Settings**, **Check for Updates**, and **Exit** are available directly
- Settings opens over the launcher, with General and Shortcuts tabs. Browser, startup, and refresh preferences save automatically

## Troubleshooting

**Launcher won't start**
- Check if another instance is already running (check system tray)
- Run from command line to see error messages

**Global hotkey not working**
- Check if another application is using `Alt+G`
- Restart the launcher after closing conflicting applications

**Weapons not loading**
- Check internet connection
- Press `F5` to reload

## Links

- Godroll.tv: https://godroll.tv
- Repository: https://github.com/godrolltv/app

## License

MIT License
