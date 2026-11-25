#include "AppLibrary.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>

#include <fstream>
#include <sstream>

namespace orbit {
namespace {

void EnsureDir(const std::wstring& filePath) {
    auto pos = filePath.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return;
    CreateDirectoryW(filePath.substr(0, pos).c_str(), nullptr);
}

std::wstring EscapeField(std::wstring s) {
    for (auto& c : s) {
        if (c == L'|' || c == L'\n' || c == L'\r') c = L' ';
    }
    return s;
}

std::wstring DisplayNameFromPath(const std::wstring& path) {
    auto slash = path.find_last_of(L"\\/");
    std::wstring file = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    auto lower = ToLower(file);
    if (lower.ends_with(L".lnk") || lower.ends_with(L".exe") || lower.ends_with(L".url")) {
        file.resize(file.size() - 4);
    }
    return file;
}

bool ResolveShortcut(const std::wstring& lnk, std::wstring& target, std::wstring& workDir) {
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        return false;
    }
    ComPtr<IPersistFile> file;
    if (FAILED(link.As(&file))) return false;
    if (FAILED(file->Load(lnk.c_str(), STGM_READ))) return false;

    wchar_t path[MAX_PATH]{};
    WIN32_FIND_DATAW wfd{};
    if (FAILED(link->GetPath(path, MAX_PATH, &wfd, SLGP_UNCPRIORITY))) return false;
    target = path;

    wchar_t wd[MAX_PATH]{};
    if (SUCCEEDED(link->GetWorkingDirectory(wd, MAX_PATH))) workDir = wd;
    return !target.empty();
}

}  // namespace

std::wstring AppLibrary::LibraryPath() {
    wchar_t buf[MAX_PATH]{};
    ExpandEnvironmentStringsW(L"%APPDATA%\\Orbit\\pins.txt", buf, MAX_PATH);
    return buf;
}

AppItem AppLibrary::MakeDefault(std::wstring name, std::wstring target, std::wstring iconPath) {
    AppItem item;
    item.name = std::move(name);
    item.targetPath = ExpandEnv(target);
    item.iconPath = iconPath.empty() ? item.targetPath : ExpandEnv(iconPath);
    return item;
}

std::wstring KnownFolderPath(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
}

std::vector<AppItem> AppLibrary::DefaultItems() {
    // Az ve tanıdık başlangıç kısayolları — gerisini kullanıcı ekler
    std::vector<AppItem> items;
    items.push_back(MakeDefault(L"Bilgisayarım", L"shell:MyComputerFolder"));
    {
        auto docs = KnownFolderPath(FOLDERID_Documents);
        if (!docs.empty()) items.push_back(MakeDefault(L"Belgelerim", docs, docs));
        else items.push_back(MakeDefault(L"Belgelerim", L"shell:Personal"));
    }
    {
        auto dl = KnownFolderPath(FOLDERID_Downloads);
        if (!dl.empty()) items.push_back(MakeDefault(L"İndirilenler", dl, dl));
        else items.push_back(MakeDefault(L"İndirilenler", L"shell:Downloads"));
    }
    {
        auto pics = KnownFolderPath(FOLDERID_Pictures);
        if (!pics.empty()) items.push_back(MakeDefault(L"Resimler", pics, pics));
        else items.push_back(MakeDefault(L"Resimler", L"shell:My Pictures"));
    }
    {
        auto desk = KnownFolderPath(FOLDERID_Desktop);
        if (!desk.empty()) items.push_back(MakeDefault(L"Masaüstü", desk, desk));
        else items.push_back(MakeDefault(L"Masaüstü", L"shell:Desktop"));
    }
    items.push_back(MakeDefault(L"Ayarlar", L"ms-settings:"));
    return items;
}

std::vector<AppItem> AppLibrary::LoadOrCreateDefaults() {
    const auto path = LibraryPath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        auto defaults = DefaultItems();
        Save(defaults);
        return defaults;
    }

    std::wifstream in(path);
    if (!in) {
        auto defaults = DefaultItems();
        Save(defaults);
        return defaults;
    }

    std::vector<AppItem> items;
    std::wstring line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == L'#' || line[0] == L';') continue;

        // name|target|icon|workdir|folder(0/1)
        std::wstringstream ss(line);
        std::wstring name, target, icon, work, folderFlag;
        if (!std::getline(ss, name, L'|')) continue;
        if (!std::getline(ss, target, L'|')) continue;
        std::getline(ss, icon, L'|');
        std::getline(ss, work, L'|');
        std::getline(ss, folderFlag, L'|');

        AppItem item;
        item.name = name;
        item.targetPath = ExpandEnv(target);
        item.iconPath = icon.empty() ? item.targetPath : ExpandEnv(icon);
        item.workingDir = ExpandEnv(work);
        item.isFolder = (folderFlag == L"1");
        if (!item.name.empty() && !item.targetPath.empty()) {
            items.push_back(std::move(item));
        }
    }

    if (items.empty()) {
        items = DefaultItems();
        Save(items);
    }
    return items;
}

bool AppLibrary::Save(const std::vector<AppItem>& items) {
    const auto path = LibraryPath();
    EnsureDir(path);
    std::wofstream out(path);
    if (!out) return false;

    out << L"# Orbit kütüphanesi — name|target|icon|workdir|folder\n";
    for (const auto& item : items) {
        if (item.isAddButton) continue;
        out << EscapeField(item.name) << L'|'
            << EscapeField(item.targetPath) << L'|'
            << EscapeField(item.iconPath) << L'|'
            << EscapeField(item.workingDir) << L'|'
            << (item.isFolder ? L'1' : L'0') << L'\n';

        // Klasör çocukları: aynı satır formatında alt kayıt (basit MVP: klasörleri düz tut)
        for (const auto& child : item.children) {
            out << EscapeField(child.name) << L'|'
                << EscapeField(child.targetPath) << L'|'
                << EscapeField(child.iconPath) << L'|'
                << EscapeField(child.workingDir) << L"|0\n";
        }
    }
    return true;
}

std::optional<AppItem> AppLibrary::FromPath(const std::wstring& path) {
    if (path.empty()) return std::nullopt;

    DWORD attr = GetFileAttributesW(path.c_str());
    AppItem item;

    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        item.name = DisplayNameFromPath(path);
        item.targetPath = path;
        item.iconPath = path;
        item.workingDir = path;
        return item;
    }

    auto lower = ToLower(path);
    if (lower.ends_with(L".lnk")) {
        item.name = DisplayNameFromPath(path);
        item.iconPath = path;
        std::wstring target, work;
        if (ResolveShortcut(path, target, work)) {
            item.targetPath = target;
            item.workingDir = work;
        } else {
            item.targetPath = path;  // ShellExecute .lnk
        }
        return item;
    }

    item.name = DisplayNameFromPath(path);
    item.targetPath = path;
    item.iconPath = path;
    auto slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) item.workingDir = path.substr(0, slash);
    return item;
}

}  // namespace orbit
