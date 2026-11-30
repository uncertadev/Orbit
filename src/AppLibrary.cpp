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

// .lnk → GetIconLocation (örn. OUTLOOK.EXE,12); yoksa lnk yolu
std::wstring IconFromLnkFile(const std::wstring& lnk) {
    if (lnk.empty() || GetFileAttributesW(lnk.c_str()) == INVALID_FILE_ATTRIBUTES) return lnk;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> pf;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&pf)) || FAILED(pf->Load(lnk.c_str(), STGM_READ))) {
        return lnk;
    }
    wchar_t iconFile[MAX_PATH]{};
    int iconIndex = 0;
    if (SUCCEEDED(link->GetIconLocation(iconFile, MAX_PATH, &iconIndex)) && iconFile[0]) {
        return ExpandEnv(iconFile) + L"," + std::to_wstring(iconIndex);
    }
    return lnk;
}

void ApplyDefaultIcon(AppItem& item) {
    if (item.isFolder) {
        item.iconPath = item.targetPath;
        return;
    }
    const auto tl = ToLower(item.targetPath);
    if (tl.ends_with(L".lnk")) {
        item.iconPath = IconFromLnkFile(item.targetPath);
        return;
    }
    item.iconPath = item.targetPath;
}

}  // namespace

std::wstring AppLibrary::LibraryPath() {
    wchar_t buf[MAX_PATH]{};
    ExpandEnvironmentStringsW(L"%APPDATA%\\Orbit\\pins.txt", buf, MAX_PATH);
    return buf;
}

bool AppLibrary::ResolveShortcut(const std::wstring& lnk, std::wstring& target, std::wstring& args,
                                 std::wstring& workDir) {
    target.clear();
    args.clear();
    workDir.clear();
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        return false;
    }
    ComPtr<IPersistFile> file;
    if (FAILED(link.As(&file))) return false;
    if (FAILED(file->Load(lnk.c_str(), STGM_READ))) return false;

    wchar_t path[MAX_PATH]{};
    WIN32_FIND_DATAW wfd{};
    if (FAILED(link->GetPath(path, MAX_PATH, &wfd, SLGP_RAWPATH)) &&
        FAILED(link->GetPath(path, MAX_PATH, &wfd, SLGP_UNCPRIORITY))) {
        return false;
    }
    target = path;

    wchar_t argBuf[4096]{};
    if (SUCCEEDED(link->GetArguments(argBuf, 4096))) args = argBuf;

    wchar_t wd[MAX_PATH]{};
    if (SUCCEEDED(link->GetWorkingDirectory(wd, MAX_PATH))) workDir = wd;
    return !target.empty();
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
    for (int i = 0; i < static_cast<int>(items.size()); ++i) items[i].gridSlot = i;
    return items;
}

std::vector<AppItem> AppLibrary::LoadOrCreateDefaults() {
    const auto path = LibraryPath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        auto defaults = DefaultItems();
        Save(defaults);
        return defaults;
    }

    std::wstring fileText;
    if (!ReadTextFileUtf8(path, fileText)) {
        auto defaults = DefaultItems();
        Save(defaults);
        return defaults;
    }

    struct Flat {
        std::wstring kind;
        std::wstring name, target, icon, work, parent;
        int slot = -1;
        bool legacyFolder = false;
    };
    std::vector<Flat> flats;
    bool v2 = false;

    std::wstringstream in(fileText);
    std::wstring line;
    while (std::getline(in, line)) {
        if (!line.empty() && !line.empty() && line.back() == L'\r') line.pop_back();
        if (!line.empty() && line[0] == L'\xFEFF') line.erase(0, 1);
        line = Trim(line);
        if (line.empty() || line[0] == L'#') continue;
        if (line.rfind(L"# Orbit pins v2", 0) == 0 || line.rfind(L"# Orbit pins v3", 0) == 0 ||
            line.rfind(L"# kind|", 0) == 0) {
            v2 = true;
            continue;
        }
        if (line[0] == L'#') continue;

        std::wstringstream ss(line);
        std::wstring a, b, c, d, e, f, g;
        if (!std::getline(ss, a, L'|')) continue;
        std::getline(ss, b, L'|');
        std::getline(ss, c, L'|');
        std::getline(ss, d, L'|');
        std::getline(ss, e, L'|');
        std::getline(ss, f, L'|');
        std::getline(ss, g, L'|');

        Flat flat;
        if (a == L"item" || a == L"group") {
            v2 = true;
            flat.kind = a;
            flat.name = b;
            flat.target = ExpandEnv(c);
            flat.icon = ExpandEnv(d);
            flat.work = ExpandEnv(e);
            flat.parent = f;
            if (!g.empty()) flat.slot = _wtoi(g.c_str());
        } else {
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
    bool healed = false;

    for (const auto& f : flats) {
        if (f.kind != L"group" && !f.legacyFolder) continue;
        AppItem g;
        g.name = f.name;
        g.isFolder = true;
        g.targetPath = f.target.empty() ? (L"group:" + f.name) : f.target;
        g.iconPath = f.icon.empty() ? g.targetPath : f.icon;
        g.gridSlot = f.slot;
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
        item.gridSlot = f.slot;
        // Eski kayıt: .lnk exe'ye çözülmüş → kısayol yoluna geri al
        {
            const auto il = ToLower(item.iconPath);
            const auto tl = ToLower(item.targetPath);
            if ((il.ends_with(L".lnk") || il.ends_with(L".url")) && il != tl &&
                GetFileAttributesW(item.iconPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                item.targetPath = item.iconPath;
                item.workingDir.clear();
            }
        }
        // .lnk simgesi hâlâ .lnk ise GetIconLocation ile düzelt (Yeni Posta → OUTLOOK.EXE,12)
        {
            std::wstring lnk;
            if (ToLower(item.targetPath).ends_with(L".lnk")) lnk = item.targetPath;
            else if (ToLower(item.iconPath).ends_with(L".lnk")) lnk = item.iconPath;
            const bool iconStillLnk =
                item.iconPath.empty() || ToLower(item.iconPath).ends_with(L".lnk");
            if (!lnk.empty() && iconStillLnk) {
                const auto resolved = IconFromLnkFile(lnk);
                if (resolved != item.iconPath) {
                    item.iconPath = resolved;
                    healed = true;
                }
            }
        }
        if (item.targetPath.empty()) continue;

        if (!f.parent.empty()) {
            auto it = groupIndex.find(ToLower(f.parent));
            if (it != groupIndex.end()) {
                item.gridSlot = -1;
                roots[it->second].children.push_back(std::move(item));
                continue;
            }
        }
        roots.push_back(std::move(item));
    }

    {
        std::map<int, bool> used;
        for (auto& r : roots) {
            if (r.gridSlot >= 0) used[r.gridSlot] = true;
        }
        int next = 0;
        for (auto& r : roots) {
            if (r.gridSlot >= 0) continue;
            while (used[next]) ++next;
            r.gridSlot = next;
            used[next] = true;
            ++next;
        }
    }

    if (roots.empty()) {
        roots = DefaultItems();
        Save(roots);
    } else if (!v2 || healed) {
        Save(roots);
    }
    return roots;
}

bool AppLibrary::ResetIconsToDefault() {
    auto items = LoadOrCreateDefaults();
    for (auto& item : items) {
        ApplyDefaultIcon(item);
        for (auto& child : item.children) ApplyDefaultIcon(child);
    }
    return Save(items);
}

bool AppLibrary::Save(const std::vector<AppItem>& items) {
    const auto path = LibraryPath();
    EnsureDir(path);
    std::wstring body = L"# Orbit pins v3 — kind|name|target|icon|workdir|parent|slot\n";
    for (const auto& item : items) {
        if (item.isAddButton) continue;
        if (item.isFolder) {
            body += L"group|" + EscapeField(item.name) + L'|' + EscapeField(item.targetPath) + L'|' +
                    EscapeField(item.iconPath) + L'|' + EscapeField(item.workingDir) + L'|' + L'|' +
                    std::to_wstring(item.gridSlot) + L'\n';
            for (const auto& child : item.children) {
                body += L"item|" + EscapeField(child.name) + L'|' + EscapeField(child.targetPath) + L'|' +
                        EscapeField(child.iconPath) + L'|' + EscapeField(child.workingDir) + L'|' +
                        EscapeField(item.name) + L"|-1\n";
            }
        } else {
            body += L"item|" + EscapeField(item.name) + L'|' + EscapeField(item.targetPath) + L'|' +
                    EscapeField(item.iconPath) + L'|' + EscapeField(item.workingDir) + L'|' + L'|' +
                    std::to_wstring(item.gridSlot) + L'\n';
        }
    }
    return WriteTextFileAtomic(path, body);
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
    if (lower.ends_with(L".lnk") || lower.ends_with(L".url")) {
        // .lnk/.url'nin kendisini sakla — ShellExecute / CreateProcess argümanları korur.
        item.name = DisplayNameFromPath(path);
        item.targetPath = path;
        item.iconPath = lower.ends_with(L".lnk") ? IconFromLnkFile(path) : path;
        return item;
    }

    item.name = DisplayNameFromPath(path);
    item.targetPath = path;
    item.iconPath = path;
    auto slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) item.workingDir = path.substr(0, slash);
    return item;
}

bool AppLibrary::AddPath(const std::wstring& path) {
    auto item = FromPath(path);
    if (!item) return false;

    auto items = LoadOrCreateDefaults();
    const auto key = ToLower(item->targetPath.empty() ? path : item->targetPath);
    auto sameTarget = [&](const AppItem& a) {
        return ToLower(a.targetPath) == key || ToLower(a.iconPath) == ToLower(path);
    };
    for (const auto& a : items) {
        if (sameTarget(a)) return false;
        for (const auto& c : a.children) {
            if (sameTarget(c)) return false;
        }
    }

    item->gridSlot = -1;
    items.push_back(std::move(*item));

    std::vector<char> used(512, 0);
    for (auto& r : items) {
        if (r.gridSlot >= 0 && r.gridSlot < static_cast<int>(used.size())) {
            if (used[r.gridSlot]) r.gridSlot = -1;
            else used[r.gridSlot] = 1;
        } else if (r.gridSlot >= static_cast<int>(used.size())) {
            r.gridSlot = -1;
        }
    }
    int next = 0;
    for (auto& r : items) {
        if (r.gridSlot >= 0) continue;
        while (next < static_cast<int>(used.size()) && used[next]) ++next;
        if (next >= static_cast<int>(used.size())) break;
        r.gridSlot = next;
        used[next] = 1;
    }

    return Save(items);
}

}  // namespace orbit
