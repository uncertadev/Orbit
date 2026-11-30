#pragma once

#include "SearchEngine.h"

#include <set>

namespace orbit {

// Windows Search (SystemIndex) üzerinden dosya/klasör ara.
// Başarısız olursa false (servis kapalı / indeks yok); o zaman klasik tarama kullanılır.
bool QueryWindowsSearchIndex(const std::wstring& query, int maxResults, std::vector<SearchHit>& out,
                             std::set<std::wstring>& seen);

}  // namespace orbit
