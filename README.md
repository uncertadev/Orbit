# Orbit

Windows için modern macOS LaunchPad tarzı uygulama başlatıcı. C++ / Win32 / Direct2D — Electron yok.

![Orbit LaunchPad](screenshots/orbit-launchpad.png)

## Özellikler (MVP)

- Tam ekran overlay; **Esc** ile kapatma
- Global kısayol: **Ctrl+Space** (`%APPDATA%\Orbit\config.ini` ile ayarlanır)
- Acrylic / blur arka plan
- Üstte arama kutusu; yazdıkça filtreleme
- İkon ızgarası + sayfalama (noktalar, fare tekeri, ←/→)
- Klasörler (Start Menü alt klasörleri); tıklanınca panel
- Start Menü `.lnk` + yaygın kurulum yollarından tarama; `ShellExecute` ile başlatma
- Türkçe arayüz metinleri
- Sistem tepsisi menüsü (Aç / Yenile / Çıkış)

## Gereksinimler

- Windows 10/11
- Visual Studio 2022 (MSVC + Windows SDK)
- CMake 3.20+ (VS ile gelen CMake yeterli)

## Derleme (Developer PowerShell / cmd)

Visual Studio ortamını yükleyin, sonra:

```bat
call "D:\Development\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G "Ninja" -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Ninja yoksa Visual Studio üreteci:

```bat
call "...\vcvars64.bat"
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

Çıktı:

- Ninja: `build\Orbit.exe`
- VS generator: `build\Release\Orbit.exe`

## Çalıştırma

```bat
build\Orbit.exe
```

veya

```bat
build\Release\Orbit.exe
```

İlk açılışta LaunchPad görünür. Sonrasında tepsi ikonundan veya **Ctrl+Space** ile aç/kapa.

## Yapılandırma

`%APPDATA%\Orbit\config.ini`:

```ini
[hotkey]
modifiers=CTRL
key=SPACE

[ui]
columns=7
rows=4
show_all_monitors=0
```

`modifiers`: `CTRL`, `ALT`, `SHIFT`, `WIN` (ör. `CTRL+ALT`)  
`key`: `SPACE`, `A`–`Z`, `F1`–`F12` veya `0x20`

## Kısayollar

| Eylem | Tuş |
|--------|-----|
| Aç / kapat | Ctrl+Space (varsayılan) |
| Kapat / klasörü kapat / aramayı temizle | Esc |
| İlk sonucu çalıştır | Enter |
| Sayfa | ← → / PageUp / PageDown / tekerlek |

## Mimari

| Bileşen | Rol |
|---------|-----|
| `OverlayWindow` | Overlay UI, girdi, tepsi, hotkey |
| `AppScanner` | Start Menü + Program Files tarama |
| `IconCache` | HICON → Direct2D bitmap |
| `Acrylic` | `SetWindowCompositionAttribute` blur |
| `Config` | INI okuma/yazma |
