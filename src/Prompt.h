#pragma once

#include "Common.h"

namespace orbit {

// Basit modal metin girişi; iptalde nullopt
// fontFace: nullptr / boş → sistem GDI fontu
std::optional<std::wstring> PromptText(HWND owner, const wchar_t* title, const wchar_t* prompt,
                                       const wchar_t* initial = L"", const wchar_t* fontFace = nullptr);

// Kurulu yazı tipi seçici. current boş = Sistem. İptalde nullopt.
// Dönüş: boş string = Sistem; aksi halde aile adı.
std::optional<std::wstring> PromptFont(HWND owner, IDWriteFactory* factory, const std::wstring& current);

// Sanal masaüstü değişiminde açık Orbit diyaloglarını kapat
void CloseOpenPrompts();

}  // namespace orbit
