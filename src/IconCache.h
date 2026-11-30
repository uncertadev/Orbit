#pragma once

#include "Common.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace orbit {

// UI thread'e PostMessage ile gelen yükleme sonucu (IconCache::ApplyLoaded)
struct IconLoadedPayload {
    std::wstring key;
    UINT width = 0;
    UINT height = 0;
    std::vector<uint8_t> bgra;  // premultiplied BGRA32
};

class IconCache {
public:
    explicit IconCache(ID2D1RenderTarget* rt);
    ~IconCache();

    void SetRenderTarget(ID2D1RenderTarget* rt);
    void SetNotifyHwnd(HWND hwnd, UINT msg);
    void Clear();

    // Cache hit veya hızlı uzantı ikonu. Ağır yol (exe/lnk) arka planda yüklenir;
    // hazır olunca notify hwnd'e msg gönderilir (lParam = IconLoadedPayload*).
    ID2D1Bitmap* Get(const std::wstring& path, bool folderHint);

    // WndProc'da çağır — payload'ı yer. true ise InvalidateRect önerilir.
    bool ApplyLoaded(IconLoadedPayload* payload);

private:
    struct Job {
        std::wstring key;
        std::wstring path;
        bool folderHint = false;
    };

    ID2D1RenderTarget* rt_ = nullptr;
    ComPtr<IWICImagingFactory> wic_;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> cache_;

    HWND notifyHwnd_ = nullptr;
    UINT notifyMsg_ = 0;

    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::unordered_set<std::wstring> queued_;
    std::thread worker_;
    std::atomic<bool> stop_{false};

    void EnsureWorker();
    void StopWorker();
    void WorkerLoop();
    void Enqueue(Job job);

    ComPtr<ID2D1Bitmap> FromHIcon(HICON icon);
    ComPtr<ID2D1Bitmap> FromBgra(UINT width, UINT height, const uint8_t* bgra);
    ComPtr<ID2D1Bitmap> FromImageFile(const std::wstring& path);
    ComPtr<ID2D1Bitmap> LoadByExtension(const std::wstring& extLower, bool folderHint);
    ComPtr<ID2D1Bitmap> LoadDirectoryIconSync(const std::wstring& path);
    ComPtr<ID2D1Bitmap> LoadPathSync(const std::wstring& path, bool folderHint);

    ID2D1Bitmap* CacheExtensionPlaceholder(const std::wstring& extLower, bool folderHint);
    static bool NeedsAsyncLoad(const std::wstring& pathLower, bool folderHint);
    static std::wstring MakeKey(const std::wstring& path, bool folderHint);
    static bool HIconToBgra(HICON icon, UINT& width, UINT& height, std::vector<uint8_t>& bgra);
    static bool ExtractIconPixels(const std::wstring& path, bool folderHint, UINT& width, UINT& height,
                                  std::vector<uint8_t>& bgra);
};

}  // namespace orbit
