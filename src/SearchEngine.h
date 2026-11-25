#pragma once

#include "AppItem.h"

namespace orbit {

enum class SearchKind {
    App,
    File,
    Folder
};

struct SearchHit {
    SearchKind kind = SearchKind::File;
    std::wstring title;
    std::wstring subtitle;
    std::wstring path;
    std::wstring iconPath;
};

class SearchEngine {
public:
    // query boşsa sadece uygulamalar / ipucu; doluysa app + dosya
    static std::vector<SearchHit> Query(const std::wstring& query,
                                        const std::vector<AppItem>& apps,
                                        int maxResults = 24);
};

}  // namespace orbit
