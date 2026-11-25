#pragma once

#include "Common.h"

namespace orbit {

// Basit modal metin girişi; iptalde nullopt
std::optional<std::wstring> PromptText(HWND owner, const wchar_t* title, const wchar_t* prompt,
                                       const wchar_t* initial = L"");

}  // namespace orbit
