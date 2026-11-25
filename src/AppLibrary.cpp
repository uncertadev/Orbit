#include "AppLibrary.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>

#include <fstream>
#include <sstream>
#include <map>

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

std::wstring KnownFolderPath(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
}

std::wstring Trim(std::wstring s) {
    auto notSpace = [](wchar_t c) { return !iswspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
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

std::vector<AppItem> AppLibrary::DefaultItems() {
    std::vector<AppItem> items;
    items.push_back(MakeDefault(L"Bilgisayarım", L"shell:MyComputerFolder"));
    {
        auto docs = KnownFolderPath(FOLDERID_Documents);
        items.push_back(MakeDefault(L"Belgelerim", docs.empty() ? L"shell:Personal" : docs,
                                    docs.empty() ? L"" : docs));
    }
    {
        auto dl = KnownFolderPath(FOLDERID_Downloads);
        items.push_back(MakeDefault(L"İndirilenler", dl.empty() ? L"shell:Downloads" : dl, dl.empty() ? L"" : dl));
    }
    {
        auto pics = KnownFolderPath(FOLDERID_Pictures);
        items.push_back(MakeDefault(L"Resimler", pics.empty() ? L"shell:My Pictures" : pics,
                                    pics.empty() ? L"" : pics));
    }
    {
        auto desk = KnownFolderPath(FOLDERID_Desktop);
        items.push_back(MakeDefault(L"Masaüstü", desk.empty() ? L"shell:Desktop" : desk, desk.empty() ? L"" : desk));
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

    struct Flat {
        std::wstring kind;  // item|group or legacy
        std::wstring name, target, icon, work, parent;
        bool legacyFolder = false;
    };
    std::vector<Flat> flats;
    bool v2 = false;

    std::wstring line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == L';') continue;
        if (line.rfind(L"# Orbit pins v2", 0) == 0 || line.rfind(L"# kind|", 0) == 0) {
            v2 = true;
            continue;
        }
        if (line[0] == L'#') continue;

        std::wstringstream ss(line);
        std::wstring a, b, c, d, e, f;
        if (!std::getline(ss, a, L'|')) continue;
        std::getline(ss, b, L'|');
        std::getline(ss, c, L'|');
        std::getline(ss, d, L'|');
        std::getline(ss, e, L'|');
        std::getline(ss, f, L'|');

        Flat flat;
        if (a == L"item" || a == L"group") {
            v2 = true;
            flat.kind = a;
            flat.name = b;
            flat.target = ExpandEnv(c);
            flat.icon = ExpandEnv(d);
            flat.work = ExpandEnv(e);
            flat.parent = f;
        } else {
            // legacy: name|target|icon|workdir|folder
            flat.kind = (e == L"1") ? L"group" : L"item";
            flat.name = a;
            flat.target = ExpandEnv(b);
            flat.icon = ExpandEnv(c);
            flat.work = ExpandEnv(d);
            flat.legacyFolder = (e == L"1");
        }
        if (!flat.name.empty()) flats.push_back(std::move(flat));
    }

    std::vector<AppItem> roots;
    std::map<std::wstring, size_t> groupIndex;

    // Create groups first
    for (const auto& f : flats) {
        if (f.kind != L"group" && !f.legacyFolder) continue;
        AppItem g;
        g.name = f.name;
        g.isFolder = true;
        g.targetPath = f.target.empty() ? (L"group:" + f.name) : f.target;
        g.iconPath = f.icon.empty() ? g.targetPath : f.icon;
        groupIndex[ToLower(g.name)] = roots.size();
        roots.push_back(std::move(g));
    }

    for (const auto& f : flats) {
        if (f.kind == L"group" || f.legacyFolder) continue;
        AppItem item;
        item.name = f.name;
        item.targetPath = f.target;
        item.iconPath = f.icon.empty() ? f.target : f.icon;
        item.workingDir = f.work;
        if (item.targetPath.empty()) continue;

        if (!f.parent.empty()) {
            auto it = groupIndex.find(ToLower(f.parent));
            if (it != groupIndex.end()) {
                roots[it->second].children.push_back(std::move(item));
                continue;
            }
        }
        roots.push_back(std::move(item));
    }

    if (roots.empty()) {
        roots = DefaultItems();
        Save(roots);
    } else if (!v2) {
        Save(roots);  // migrate
    }
    return roots;
}

bool AppLibrary::Save(const std::vector<AppItem>& items) {
    const auto path = LibraryPath();
    EnsureDir(path);
    std::wofstream out(path);
    if (!out) return false;

    out << L"# Orbit pins v2 — kind|name|target|icon|workdir|parent\n";
    for (const auto& item : items) {
        if (item.isAddButton) continue;
        if (item.isFolder) {
            out << L"group|" << EscapeField(item.name) << L'|'
                << EscapeField(item.targetPath) << L'|'
                << EscapeField(item.iconPath) << L'|'
                << EscapeField(item.workingDir) << L"|\n";
            for (const auto& child : item.children) {
                out << L"item|" << EscapeField(child.name) << L'|'
                    << EscapeField(child.targetPath) << L'|'
                    << EscapeField(child.iconPath) << L'|'
                    << EscapeField(child.workingDir) << L'|'
                    << EscapeField(item.name) << L'\n';
            }
        } else {
            out << L"item|" << EscapeField(item.name) << L'|'
                << EscapeField(item.targetPath) << L'|'
                << EscapeField(item.iconPath) << L'|'
                << EscapeField(item.workingDir) << L"|\n";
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
            item.targetPath = path;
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
