#pragma once

#include "AppItem.h"

namespace orbit {

class AppScanner {
public:
    static std::vector<AppItem> Scan();
};

}  // namespace orbit
