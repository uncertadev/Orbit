# Orbit installer

## Kurulum paketi

```powershell
# Release derle → ISCC
.\installer\build-installer.ps1
```

Çıktı: `dist\OrbitSetup-0.2.2.exe`

Kurulum yolu (varsayılan): `%LOCALAPPDATA%\Programs\Orbit`  
Yönetici gerekmez (HKCU).

### Kurulum seçenekleri

| Görev | Açıklama |
|--------|----------|
| Masaüstü kısayolu | İsteğe bağlı |
| Windows ile başlat | HKCU Run |
| Explorer: Orbit'e Ekle | `--register-shell` |

Kaldırmada shell kaydı silinir.

## Explorer: “Orbit'e Ekle”

```bat
"%DIR%\Orbit.exe" --register-shell
"%DIR%\Orbit.exe" --unregister-shell
```

| Argüman | Etki |
|--------|------|
| `--add "C:\yol\dosya.exe"` | Pin ekler |
| `--register-shell` | Sağ tık menüsünü kaydet |
| `--unregister-shell` | Kaydı sil |
