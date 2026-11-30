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

    // .lnk → hedef exe + argümanlar (--new-window vb.) + çalışma dizini
    static bool ResolveShortcut(const std::wstring& lnk, std::wstring& target, std::wstring& args,
                                std::wstring& workDir);

    // pins.txt'ye ekle (yinelenen hedef atlanır). true = eklendi.
    static bool AddPath(const std::wstring& path);

    // Tüm özel simgeleri hedefe göre yeniden çözümle (kurulum / --reset-icons).
    static bool ResetIconsToDefault();
};

}  // namespace orbit
