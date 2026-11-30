#pragma once

#include "Common.h"

namespace orbit {

struct AppItem {
    std::wstring name;
    std::wstring targetPath;   // .lnk or .exe
    std::wstring iconPath;     // path used for icon extraction
    std::wstring workingDir;
    bool isFolder = false;
    bool isAddButton = false;
    std::vector<AppItem> children;
    int gridSlot = -1;  // mutlak grid hücresi (boşluk bırakılabilir)

    // Layout (filled each frame / layout pass)
    D2D1_RECT_F bounds{};
    int pageIndex = 0;
};

}  // namespace orbit
