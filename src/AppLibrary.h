#pragma once

#include "AppItem.h"

namespace orbit {

class AppLibrary {
public:
    static std::wstring LibraryPath();
    static std::vector<AppItem> LoadOrCreateDefaults();
    static bool Save(const std::vector<AppItem>& items);

    static AppItem MakeDefault(std::wstring name, std::wstring target, std::wstring iconPath = {});
    static std::vector<AppItem> DefaultItems();

    // .lnk / .exe / klasör yolundan öğe oluştur
    static std::optional<AppItem> FromPath(const std::wstring& path);
};

}  // namespace orbit
