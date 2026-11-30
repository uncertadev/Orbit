# Orbit

Windows için modern macOS tarzı başlatıcı. C++ / Win32 / Direct2D — Electron yok.

![Orbit](screenshots/orbit-launchpad.png)

## Ne yapar?

| Tetikleyici | Sonuç |
|-------------|--------|
| **Fare köşesi** (varsayılan: sol üst) | Glass LaunchPad paneli |
| **Ctrl+Space** (ayarlanabilir) | Spotlight tarzı arama (uygulama + dosya) |

İlk kurulumda yalnızca birkaç kısayol gelir (Bilgisayarım, Belgelerim, İndirilenler, Resimler, Masaüstü, Ayarlar). Gerisini **Ekle** karosu, sürükle-bırak veya tepsi menüsünden eklersin.

## Gereksinimler

- Windows 10/11
- Visual Studio 2022 (MSVC + Windows SDK)
- CMake 3.20+

## Derleme

```bat
call "...\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G "Ninja" -DCMAKE_BUILD_TYPE=Release
cmake --build build
build\Orbit.exe
```

## Yapılandırma

`%APPDATA%\Orbit\config.ini`:

```ini
[spotlight]
modifiers=CTRL
key=SPACE

[hotcorner]
; top-left | top-right | bottom-left | bottom-right | off
corner=top-left
threshold_px=6
delay_ms=100
cooldown_ms=800

[ui]
columns=5
rows=3
icon_size=72
```

`icon_size`: simge boyutu (48–128).  
Kısayol pinleri: `%APPDATA%\Orbit\pins.txt`  
Tepsi menüsünden köşeyi sırayla değiştirebilirsin. Köşeye tekrar gelince LaunchPad kapanır.

## Kullanım

- Köşeye fare → LaunchPad (Esc / dışarı tık = kapat)
- Ctrl+Space → Spotlight; yaz, ↑↓, Enter
- LaunchPad sağ üst **⚙** → Ayarlar (köşe, simge boyutu, config.ini)
- Tepsi menüsü → Ayarlar
- LaunchPad içinde **Ekle** veya `.lnk`/`.exe`/klasör sürükle
- Explorer sağ tık → **Orbit'e Ekle** (`Orbit.exe --register-shell` ile; bkz. `installer/`)
- Sağ tık → Orbit'ten kaldır / gruba taşı

## Mimari

| Bileşen | Rol |
|---------|-----|
| `OverlayWindow` | Glass LaunchPad |
| `SpotlightWindow` | Spotlight arama kutusu |
| `HotCorner` | Köşe izleme |
| `SearchEngine` | Uygulama + dosya arama |
| `AppLibrary` | Pinler / varsayılanlar |
| `Acrylic` | Cam / rounded corners |
