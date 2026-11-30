#pragma once

#include "AppItem.h"

#include <atomic>
#include <functional>
#include <set>

namespace orbit {

enum class SearchKind {
    App,
    File,
    Folder,
    Setting
};

struct SearchHit {
    SearchKind kind = SearchKind::File;
    std::wstring title;
    std::wstring subtitle;
    std::wstring path;
    std::wstring iconPath;
    ULONGLONG rankTime = 0;  // son erişim/değişiklik (yeniden eskiye)
};

class SearchEngine {
public:
    static constexpr int kDeepThinThreshold = 8;
    static constexpr int kDeepMaxDepth = 14;
    static constexpr int kDeepBatchSize = 100;
    static constexpr DWORD kDeepFlushMs = 120;

    // Uzantı / glob sorgusu mu? (*.xlsx, .xlsx, xlsx)
    static bool IsExtensionQuery(const std::wstring& query);

    // Orbit pinleri + Start Menü + Ayarlar + Windows Search indeksi (dosya/klasör)
    static std::vector<SearchHit> Query(const std::wstring& query,
                                        const std::vector<AppItem>& apps,
                                        int maxResults = 24);

    // Start Menü indeksini yenile / ısıt
    static void RefreshAppIndex();

    // Dosya adı araması için derin tarama uygun mu? (en az 2 karakter veya uzantı)
    static bool QueryEligibleForDeep(const std::wstring& query);

    // Dosya/klasör hit sayısı (ince sonuç eşiği için)
    static int CountFileFolderHits(const std::vector<SearchHit>& hits);

    // İptal edilebilir derin filesystem taraması — batch'ler onBatch ile gelir (finished=true son).
    // excludePaths: zaten listelenen yollar (lowercase). cancel true olunca durur.
    static void DeepQuery(const std::wstring& query,
                          const std::set<std::wstring>& excludePaths,
                          int maxResults,
                          const std::atomic<bool>* cancel,
                          const std::function<void(std::vector<SearchHit>&& batch, bool finished)>& onBatch);
};

}  // namespace orbit
