#include "IconCache.h"

#include <commctrl.h>
#include <commoncontrols.h>
#include <shellapi.h>
#include <shlobj.h>

namespace orbit {
namespace {

bool IsAppLikeExtension(const std::wstring& extLower) {
    return extLower == L".exe" || extLower == L".dll" || extLower == L".lnk" || extLower == L".url" ||
           extLower == L".msc" || extLower == L".bat" || extLower == L".cmd" || extLower == L".msi" ||
           extLower == L".com" || extLower == L".scr" || extLower == L".cpl" || extLower == L".ico";
}

bool IsRasterImageExtension(const std::wstring& extLower) {
    return extLower == L".png" || extLower == L".jpg" || extLower == L".jpeg" || extLower == L".bmp" ||
           extLower == L".gif" || extLower == L".tif" || extLower == L".tiff" || extLower == L".webp" ||
           extLower == L".ico";
}

std::wstring ExtensionOf(const std::wstring& pathLower) {
    auto slash = pathLower.find_last_of(L"\\/");
    auto base = (slash == std::wstring::npos) ? pathLower : pathLower.substr(slash + 1);
    auto dot = base.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0 || dot + 1 >= base.size()) return {};
    return base.substr(dot);
}

bool IsDirectoryPath(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Launchpad: uzantısız yollar neredeyse hep klasör. GetFileAttributes bulutta
// ilk karede FAIL ederse belge ikonu cache'lenmesin diye agresif klasör varsayımı.
bool TreatAsFolderIcon(const std::wstring& file, const std::wstring& ext, bool folderHint) {
    if (folderHint) return true;
    if (file.rfind(L"group:", 0) == 0) return true;
    if (file.rfind(L"shell:", 0) == 0 || file.rfind(L"ms-", 0) == 0 || file.rfind(L"::", 0) == 0) {
        return false;
    }
    if (IsDirectoryPath(file)) return true;
    if (!ext.empty()) return false;
    // uzantısız + yol ayırıcı → klasör (veya geçici erişilemez bulut klasörü)
    if (file.find(L'\\') != std::wstring::npos || file.find(L'/') != std::wstring::npos) {
        const DWORD attr = GetFileAttributesW(file.c_str());
        // Açıkça normal dosya ise klasör değil
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) return false;
        return true;
    }
    return false;
}

// "C:\...\file.exe,12" → path + index
bool ParseIconSpec(const std::wstring& spec, std::wstring& file, int& index) {
    file = spec;
    index = 0;
    const auto comma = spec.find_last_of(L',');
    if (comma == std::wstring::npos || comma + 1 >= spec.size()) return !file.empty();
    const std::wstring tail = spec.substr(comma + 1);
    if (tail.empty()) return !file.empty();
    for (wchar_t c : tail) {
        if (!(iswdigit(c) || c == L'-' || c == L'+' || iswspace(c))) return !file.empty();
    }
    file = spec.substr(0, comma);
    index = _wtoi(tail.c_str());
    return !file.empty();
}

bool ExtractIconAtIndex(const std::wstring& file, int index, HICON* outLarge, HICON* outSmall) {
    if (file.empty() || !outLarge) return false;
    *outLarge = nullptr;
    if (outSmall) *outSmall = nullptr;

    HICON lg = nullptr;
    HICON sm = nullptr;
    if (ExtractIconExW(file.c_str(), index, &lg, &sm, 1) > 0 && (lg || sm)) {
        *outLarge = lg;
        if (outSmall) *outSmall = sm;
        else if (sm && sm != lg) DestroyIcon(sm);
        return true;
    }

    HICON hi = nullptr;
    if (PrivateExtractIconsW(file.c_str(), index, 256, 256, &hi, nullptr, 1, LR_DEFAULTCOLOR) && hi) {
        *outLarge = hi;
        return true;
    }
    hi = nullptr;
    if (PrivateExtractIconsW(file.c_str(), index, 48, 48, &hi, nullptr, 1, LR_DEFAULTCOLOR) && hi) {
        *outLarge = hi;
        return true;
    }
    return false;
}

// Sistem görüntü listesinden yüksek çözünürlüklü HICON (Jumbo → ExtraLarge)
bool IconFromSysIndex(int index, HICON* out) {
    if (!out || index < 0) return false;
    *out = nullptr;
    ComPtr<IImageList> il;
    if (FAILED(SHGetImageList(SHIL_JUMBO, IID_PPV_ARGS(&il))) || !il) {
        if (FAILED(SHGetImageList(SHIL_EXTRALARGE, IID_PPV_ARGS(&il))) || !il) return false;
    }
    // ILD_NORMAL — jumbo kalitesi. (ILD_IMAGE bazı indekslerde boş/bozuk döndü.)
    if (FAILED(il->GetIcon(index, ILD_NORMAL, out)) || !*out) {
        if (FAILED(il->GetIcon(index, ILD_TRANSPARENT, out)) || !*out) return false;
    }
    return true;
}

bool StockFolderIcon(HICON* out) {
    if (!out) return false;
    *out = nullptr;
    // Önce klasik SHGFI — jumbo listesinde yanlış indeks (belge) riski olmasın
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                       SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) &&
        sfi.hIcon) {
        *out = sfi.hIcon;
        return true;
    }
    sfi = {};
    if (!SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                        SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES) ||
        sfi.iIcon <= 0) {
        return false;
    }
    return IconFromSysIndex(sfi.iIcon, out);
}

bool StockExtensionIcon(const std::wstring& extLower, HICON* out) {
    if (!out) return false;
    *out = nullptr;
    // Boş uzantı = bilinmeyen dosya değil; klasör yoluna düşmemeli
    if (extLower.empty()) return StockFolderIcon(out);

    std::wstring fake = L"file";
    if (extLower[0] == L'.') fake += extLower;
    else fake += L"." + extLower;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(fake.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                       SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) &&
        sfi.hIcon) {
        *out = sfi.hIcon;
        return true;
    }
    sfi = {};
    if (!SHGetFileInfoW(fake.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                        SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES) ||
        sfi.iIcon < 0) {
        return false;
    }
    return IconFromSysIndex(sfi.iIcon, out);
}

// Gerçek yol ikonu (dosya). Bulut klasörlerinde kullanma — bozuk yer tutucu dönebilir.
bool ShellIcon(const std::wstring& path, HICON* out) {
    if (!out || path.empty()) return false;
    *out = nullptr;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX) && sfi.iIcon >= 0) {
        if (IconFromSysIndex(sfi.iIcon, out)) return true;
    }
    sfi = {};
    if (!SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) || !sfi.hIcon) {
        return false;
    }
    *out = sfi.hIcon;
    return true;
}

bool ShellIconPidl(PCIDLIST_ABSOLUTE pidl, HICON* out) {
    if (!out || !pidl) return false;
    *out = nullptr;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi),
                       SHGFI_PIDL | SHGFI_SYSICONINDEX) &&
        sfi.iIcon >= 0) {
        if (IconFromSysIndex(sfi.iIcon, out)) return true;
    }
    sfi = {};
    if (!SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi),
                        SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON) ||
        !sfi.hIcon) {
        return false;
    }
    *out = sfi.hIcon;
    return true;
}

// .lnk → GetIconLocation / hedef (çengel yok)
bool IconFromShortcut(const std::wstring& lnk, HICON* outLarge, HICON* outSmall) {
    if (!outLarge) return false;
    *outLarge = nullptr;
    if (outSmall) *outSmall = nullptr;

    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        return false;
    }
    ComPtr<IPersistFile> pf;
    if (FAILED(link.As(&pf)) || FAILED(pf->Load(lnk.c_str(), STGM_READ))) return false;

    wchar_t iconFile[MAX_PATH]{};
    int iconIndex = 0;
    if (SUCCEEDED(link->GetIconLocation(iconFile, MAX_PATH, &iconIndex)) && iconFile[0] != L'\0') {
        if (ExtractIconAtIndex(ExpandEnv(iconFile), iconIndex, outLarge, outSmall)) return true;
    }

    wchar_t target[MAX_PATH]{};
    WIN32_FIND_DATAW wfd{};
    if (SUCCEEDED(link->GetPath(target, MAX_PATH, &wfd, SLGP_RAWPATH)) ||
        SUCCEEDED(link->GetPath(target, MAX_PATH, &wfd, SLGP_UNCPRIORITY))) {
        if (target[0] != L'\0') {
            if (ShellIcon(target, outLarge)) return true;
            return ExtractIconAtIndex(target, 0, outLarge, outSmall);
        }
    }
    return false;
}

}  // namespace

IconCache::IconCache(ID2D1RenderTarget* rt) : rt_(rt) {
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_));
    EnsureWorker();
}

IconCache::~IconCache() {
    StopWorker();
}

void IconCache::EnsureWorker() {
    if (worker_.joinable()) return;
    stop_ = false;
    worker_ = std::thread([this] { WorkerLoop(); });
}

void IconCache::StopWorker() {
    {
        std::lock_guard lock(mu_);
        stop_ = true;
        queue_.clear();
        queued_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void IconCache::SetRenderTarget(ID2D1RenderTarget* rt) {
    if (rt_ != rt) {
        Clear();
        rt_ = rt;
    }
}

void IconCache::SetNotifyHwnd(HWND hwnd, UINT msg) {
    notifyHwnd_ = hwnd;
    notifyMsg_ = msg;
}

void IconCache::Clear() {
    {
        std::lock_guard lock(mu_);
        queue_.clear();
        queued_.clear();
    }
    cache_.clear();
}

std::wstring IconCache::MakeKey(const std::wstring& path, bool folderHint) {
    if (folderHint) return L"ext:#folder";
    return ToLower(path);
}

bool IconCache::NeedsAsyncLoad(const std::wstring& pathLower, bool folderHint) {
    if (folderHint) return false;
    std::wstring file;
    int idx = 0;
    ParseIconSpec(pathLower, file, idx);
    if (file.rfind(L"shell:", 0) == 0 || file.rfind(L"::", 0) == 0 || file.rfind(L"ms-", 0) == 0) {
        return true;
    }
    if (pathLower.find(L',') != std::wstring::npos) return true;
    const auto ext = ExtensionOf(ToLower(file));
    return IsAppLikeExtension(ext) || IsRasterImageExtension(ext);
}

void IconCache::Enqueue(Job job) {
    {
        std::lock_guard lock(mu_);
        if (queued_.count(job.key)) return;
        queued_.insert(job.key);
        queue_.push_back(std::move(job));
    }
    cv_.notify_one();
}

ID2D1Bitmap* IconCache::CacheExtensionPlaceholder(const std::wstring& extLower, bool folderHint) {
    const std::wstring key = folderHint || extLower.empty() ? L"ext:#folder" : (L"ext:" + extLower);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second.Get();
    const bool asFolder = folderHint || extLower.empty();
    auto bmp = LoadByExtension(asFolder ? L"" : extLower, asFolder);
    ID2D1Bitmap* raw = bmp.Get();
    if (raw) cache_[key] = std::move(bmp);  // null cache'leme — sonraki denemede tekrar dene
    return raw;
}

ComPtr<ID2D1Bitmap> IconCache::FromHIcon(HICON icon) {
    if (!rt_ || !wic_ || !icon) return nullptr;

    ComPtr<IWICBitmap> wicBmp;
    if (FAILED(wic_->CreateBitmapFromHICON(icon, &wicBmp))) return nullptr;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic_->CreateFormatConverter(&converter))) return nullptr;
    if (FAILED(converter->Initialize(wicBmp.Get(), GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.f, WICBitmapPaletteTypeMedianCut))) {
        return nullptr;
    }

    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &bmp))) return nullptr;
    return bmp;
}

ComPtr<ID2D1Bitmap> IconCache::FromBgra(UINT width, UINT height, const uint8_t* bgra) {
    if (!rt_ || !bgra || width == 0 || height == 0) return nullptr;
    ComPtr<ID2D1Bitmap> bmp;
    const D2D1_SIZE_U size = D2D1::SizeU(width, height);
    const D2D1_BITMAP_PROPERTIES props =
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(rt_->CreateBitmap(size, bgra, width * 4, props, &bmp))) return nullptr;
    return bmp;
}

ComPtr<ID2D1Bitmap> IconCache::FromImageFile(const std::wstring& path) {
    if (!rt_ || !wic_ || path.empty()) return nullptr;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic_->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                               WICDecodeMetadataCacheOnLoad, &decoder)))
        return nullptr;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return nullptr;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic_->CreateFormatConverter(&converter))) return nullptr;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                     0.f, WICBitmapPaletteTypeMedianCut)))
        return nullptr;
    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &bmp))) return nullptr;
    return bmp;
}

ComPtr<ID2D1Bitmap> IconCache::LoadByExtension(const std::wstring& extLower, bool folderHint) {
    HICON icon = nullptr;
    if (folderHint) {
        if (!StockFolderIcon(&icon) || !icon) return nullptr;
    } else {
        if (!StockExtensionIcon(extLower, &icon) || !icon) return nullptr;
    }
    auto bmp = FromHIcon(icon);
    DestroyIcon(icon);
    return bmp;
}

bool IconCache::HIconToBgra(HICON icon, UINT& width, UINT& height, std::vector<uint8_t>& bgra) {
    if (!icon) return false;
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        !wic) {
        return false;
    }
    ComPtr<IWICBitmap> wicBmp;
    if (FAILED(wic->CreateBitmapFromHICON(icon, &wicBmp))) return false;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(&converter))) return false;
    if (FAILED(converter->Initialize(wicBmp.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                     0.f, WICBitmapPaletteTypeMedianCut)))
        return false;
    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) return false;
    bgra.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(bgra.size()), bgra.data()))) return false;
    width = w;
    height = h;
    return true;
}

bool IconCache::ExtractIconPixels(const std::wstring& path, bool folderHint, UINT& width, UINT& height,
                                   std::vector<uint8_t>& bgra) {
    HICON largeIcon = nullptr;
    HICON smallIcon = nullptr;

    auto take = [&](HICON ic) {
        if (ic && !largeIcon) largeIcon = ic;
    };

    if (!path.empty()) {
        std::wstring file;
        int iconIndex = 0;
        ParseIconSpec(path, file, iconIndex);
        file = ExpandEnv(file);

        if (file.rfind(L"shell:", 0) == 0 || file.rfind(L"::", 0) == 0 || file.rfind(L"ms-", 0) == 0) {
            PIDLIST_ABSOLUTE pidl = nullptr;
            if (SUCCEEDED(SHParseDisplayName(file.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
                HICON ic = nullptr;
                if (ShellIconPidl(pidl, &ic)) take(ic);
                CoTaskMemFree(pidl);
            }
            if (!largeIcon && file.rfind(L"ms-settings:", 0) == 0) {
                ExtractIconExW((ExpandEnv(L"%SystemRoot%\\System32\\shell32.dll")).c_str(), 21, &largeIcon,
                               &smallIcon, 1);
            }
        } else {
            auto lower = ToLower(file);
            auto ext = ExtensionOf(lower);
            const bool hasIndex = (path.find(L',') != std::wstring::npos);

            if (hasIndex) {
                ExtractIconAtIndex(file, iconIndex, &largeIcon, &smallIcon);
            }

            if (!largeIcon && IsRasterImageExtension(ext)) {
                ComPtr<IWICImagingFactory> wic;
                if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(&wic))) &&
                    wic) {
                    ComPtr<IWICBitmapDecoder> decoder;
                    if (SUCCEEDED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                                 WICDecodeMetadataCacheOnLoad, &decoder)) &&
                        decoder) {
                        ComPtr<IWICBitmapFrameDecode> frame;
                        if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
                            ComPtr<IWICFormatConverter> converter;
                            if (SUCCEEDED(wic->CreateFormatConverter(&converter)) && converter &&
                                SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                                                WICBitmapDitherTypeNone, nullptr, 0.f,
                                                                WICBitmapPaletteTypeMedianCut))) {
                                UINT w = 0, h = 0;
                                if (SUCCEEDED(converter->GetSize(&w, &h)) && w && h && w <= 512 && h <= 512) {
                                    bgra.resize(static_cast<size_t>(w) * h * 4);
                                    if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4,
                                                                        static_cast<UINT>(bgra.size()),
                                                                        bgra.data()))) {
                                        width = w;
                                        height = h;
                                        return true;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            const bool isDir = folderHint || IsDirectoryPath(file);
            if (!largeIcon && (IsAppLikeExtension(ext) || isDir || hasIndex)) {
                if (ext == L".lnk") {
                    IconFromShortcut(file, &largeIcon, &smallIcon);
                }
                if (!largeIcon) {
                    HICON shellIc = nullptr;
                    if (ShellIcon(file, &shellIc)) take(shellIc);
                }
                if (!largeIcon && !isDir) {
                    ExtractIconAtIndex(file, hasIndex ? iconIndex : 0, &largeIcon, &smallIcon);
                }
                if (!largeIcon && isDir) {
                    SHFILEINFOW sfi2{};
                    if (SHGetFileInfoW(file.c_str(), FILE_ATTRIBUTE_DIRECTORY, &sfi2, sizeof(sfi2),
                                       SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES)) {
                        take(sfi2.hIcon);
                    }
                }
            }
        }
    }

    HICON use = largeIcon ? largeIcon : smallIcon;
    const bool ok = HIconToBgra(use, width, height, bgra);
    if (largeIcon) DestroyIcon(largeIcon);
    if (smallIcon && smallIcon != largeIcon) DestroyIcon(smallIcon);
    return ok;
}

ComPtr<ID2D1Bitmap> IconCache::LoadDirectoryIconSync(const std::wstring& /*path*/) {
    // Bulut klasörleri (Google Drive vb.) gerçek yolda bozuk/belge yer tutucusu döndürebilir.
    // Her zaman sistem klasör simgesi — tutarlı sarı klasör.
    if (!rt_) return nullptr;
    return LoadByExtension(L"", true);
}

ComPtr<ID2D1Bitmap> IconCache::LoadPathSync(const std::wstring& path, bool folderHint) {
    std::wstring file;
    int idx = 0;
    ParseIconSpec(path, file, idx);
    auto lower = ToLower(file);
    auto ext = ExtensionOf(lower);
    if (TreatAsFolderIcon(file, ext, folderHint)) return LoadDirectoryIconSync(file.empty() ? path : file);
    if (ext.empty()) return LoadByExtension(L"", true);
    if (!IsAppLikeExtension(ext) && !IsRasterImageExtension(ext)) {
        return LoadByExtension(ext, false);
    }
    return LoadByExtension(ext.empty() ? L".exe" : ext, false);
}

void IconCache::WorkerLoop() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mu_);
            cv_.wait(lock, [&] { return stop_ || !queue_.empty(); });
            if (stop_ && queue_.empty()) break;
            job = std::move(queue_.front());
            queue_.pop_front();
        }

        UINT w = 0, h = 0;
        std::vector<uint8_t> bgra;
        const bool ok = ExtractIconPixels(job.path, job.folderHint, w, h, bgra);

        {
            std::lock_guard lock(mu_);
            queued_.erase(job.key);
        }

        if (!ok || !notifyHwnd_ || !notifyMsg_ || !IsWindow(notifyHwnd_)) continue;

        auto* payload = new IconLoadedPayload{std::move(job.key), w, h, std::move(bgra)};
        if (!PostMessageW(notifyHwnd_, notifyMsg_, 0, reinterpret_cast<LPARAM>(payload))) {
            delete payload;
        }
    }
    CoUninitialize();
}

ID2D1Bitmap* IconCache::Get(const std::wstring& path, bool folderHint) {
    if (folderHint && path.empty()) {
        return CacheExtensionPlaceholder(L"", true);
    }

    std::wstring file;
    int iconIndex = 0;
    ParseIconSpec(path, file, iconIndex);
    const auto fileLower = ToLower(file);
    const auto ext = ExtensionOf(fileLower);
    const bool hasIndex = (path.find(L',') != std::wstring::npos);
    const bool isDir = !hasIndex && TreatAsFolderIcon(file, ext, folderHint);
    // Tüm klasörler aynı stok simgeyi paylaşır
    const std::wstring key = isDir ? L"ext:#folder" : MakeKey(path, false);

    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second.Get();

    if (isDir) {
        return CacheExtensionPlaceholder(L"", true);
    }

    // exe,index veya app/lnk/görsel → async (yer tutucu kısa süre)
    if (NeedsAsyncLoad(ToLower(path), false)) {
        Enqueue(Job{key, path, false});
        if (hasIndex) return CacheExtensionPlaceholder(L".exe", false);
        if (!ext.empty()) return CacheExtensionPlaceholder(ext, false);
        return CacheExtensionPlaceholder(L"", true);
    }

    // Belgeler: senkron uzantı ikonu
    if (!ext.empty() && !IsAppLikeExtension(ext) && !IsRasterImageExtension(ext)) {
        return CacheExtensionPlaceholder(ext, false);
    }

    auto bmp = LoadPathSync(path, false);
    ID2D1Bitmap* raw = bmp.Get();
    if (raw) cache_[key] = std::move(bmp);
    return raw;
}

bool IconCache::ApplyLoaded(IconLoadedPayload* payload) {
    if (!payload) return false;
    std::unique_ptr<IconLoadedPayload> owned(payload);
    if (!rt_ || owned->bgra.empty() || owned->width == 0 || owned->height == 0) return false;

    auto bmp = FromBgra(owned->width, owned->height, owned->bgra.data());
    if (!bmp) return false;
    cache_[owned->key] = std::move(bmp);
    return true;
}

}  // namespace orbit
