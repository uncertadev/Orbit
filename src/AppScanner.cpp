#include "AppScanner.h"

#include <shlwapi.h>
#include <shlobj.h>
#include <shellapi.h>

#include <set>
#include <map>

namespace orbit {
namespace {

struct FlatEntry {
    std::wstring name;
    std::wstring lnkPath;
    std::wstring target;
    std::wstring workDir;
    std::wstring relativeFolder;  // Start Menu relative folder path
};

bool ResolveShortcut(const std::wstring& lnk, std::wstring& target, std::wstring& workDir, std::wstring& name) {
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

    wchar_t desc[INFOTIPSIZE]{};
    if (SUCCEEDED(link->GetDescription(desc, INFOTIPSIZE)) && desc[0]) {
        name = desc;
    }
    return !target.empty();
}

std::wstring DisplayNameFromLnk(const std::wstring& lnk) {
    auto slash = lnk.find_last_of(L"\\/");
    std::wstring file = (slash == std::wstring::npos) ? lnk : lnk.substr(slash + 1);
    if (file.size() > 4 && ToLower(file.substr(file.size() - 4)) == L".lnk") {
        file.resize(file.size() - 4);
    }
    return file;
}

bool IsUnwantedName(const std::wstring& name) {
    auto lower = ToLower(name);
    static const wchar_t* blocked[] = {
        L"uninstall", L"kaldır", L"kaldir", L"help", L"yardım", L"yardim",
        L"readme", L"release notes", L"documentation", L"docs",
        L"eula", L"license", L"website", L"web sitesi", L"support",
        L"url", L"gizli",
    };
    for (auto* b : blocked) {
        if (lower.find(b) != std::wstring::npos) return true;
    }
    return false;
}

bool IsLaunchableTarget(const std::wstring& target) {
    if (target.empty()) return false;
    auto lower = ToLower(target);
    if (lower.ends_with(L".exe") || lower.ends_with(L".bat") || lower.ends_with(L".cmd") ||
        lower.ends_with(L".msc") || lower.ends_with(L".com")) {
        return PathFileExistsW(target.c_str()) == TRUE;
    }
    // Allow .lnk that point to apps / UWP / protocol via ShellExecute later —
    // if GetPath failed we still keep the .lnk itself.
    return false;
}

void CollectLnks(const std::wstring& root, const std::wstring& relative, std::vector<FlatEntry>& out) {
    std::wstring pattern = root + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = root + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            std::wstring rel = relative.empty() ? fd.cFileName : (relative + L"\\" + fd.cFileName);
            CollectLnks(full, rel, out);
            continue;
        }
        auto lower = ToLower(fd.cFileName);
        if (!lower.ends_with(L".lnk")) continue;

        FlatEntry e;
        e.lnkPath = full;
        e.name = DisplayNameFromLnk(full);
        e.relativeFolder = relative;

        std::wstring target, work, desc;
        if (ResolveShortcut(full, target, work, desc)) {
            e.target = target;
            e.workDir = work;
            if (!desc.empty()) e.name = desc;
        } else {
            e.target = full;  // ShellExecute the shortcut itself
        }

        if (IsUnwantedName(e.name)) continue;
        if (!e.target.empty() && IsLaunchableTarget(e.target)) {
            out.push_back(std::move(e));
        } else if (e.target == full || e.target.ends_with(L".lnk") || PathFileExistsW(full.c_str())) {
            // Keep shortcut even if target resolution is awkward (UWP etc.)
            if (e.target.empty()) e.target = full;
            out.push_back(std::move(e));
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void CollectExes(const std::wstring& dir, int depth, std::vector<FlatEntry>& out, std::set<std::wstring>& seenTargets) {
    if (depth > 2) return;
    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            auto lower = ToLower(fd.cFileName);
            if (lower == L"windows" || lower == L"windowsapps" || lower == L"installer" ||
                lower == L"installshield installation information" || lower == L"common files") {
                continue;
            }
            CollectExes(full, depth + 1, out, seenTargets);
            continue;
        }
        auto lower = ToLower(fd.cFileName);
        if (!lower.ends_with(L".exe")) continue;
        if (IsUnwantedName(fd.cFileName)) continue;

        auto key = ToLower(full);
        if (seenTargets.count(key)) continue;
        seenTargets.insert(key);

        FlatEntry e;
        e.name = fd.cFileName;
        if (e.name.size() > 4) e.name.resize(e.name.size() - 4);
        e.target = full;
        e.lnkPath = full;
        e.workDir = dir;
        out.push_back(std::move(e));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::vector<AppItem> BuildHierarchy(std::vector<FlatEntry> entries) {
    // Deduplicate by lowercase target / name
    std::set<std::wstring> seen;
    std::vector<FlatEntry> unique;
    for (auto& e : entries) {
        auto key = ToLower(e.target.empty() ? e.lnkPath : e.target);
        if (key.empty()) key = ToLower(e.name);
        if (seen.count(key)) continue;
        seen.insert(key);
        unique.push_back(std::move(e));
    }

    // Group by top-level Start Menu folder when folder has 2+ apps
    std::map<std::wstring, std::vector<FlatEntry>> groups;
    std::vector<FlatEntry> roots;
    for (auto& e : unique) {
        if (!e.relativeFolder.empty()) {
            auto slash = e.relativeFolder.find(L'\\');
            std::wstring top = (slash == std::wstring::npos) ? e.relativeFolder : e.relativeFolder.substr(0, slash);
            groups[top].push_back(std::move(e));
        } else {
            roots.push_back(std::move(e));
        }
    }

    std::vector<AppItem> items;
    for (auto& [folder, list] : groups) {
        if (list.size() >= 2) {
            AppItem folderItem;
            folderItem.name = folder;
            folderItem.isFolder = true;
            folderItem.iconPath = list.front().lnkPath;
            for (auto& e : list) {
                AppItem child;
                child.name = e.name;
                child.targetPath = e.target.empty() ? e.lnkPath : e.target;
                child.iconPath = e.lnkPath;
                child.workingDir = e.workDir;
                folderItem.children.push_back(std::move(child));
            }
            // Folder icon path: first child
            items.push_back(std::move(folderItem));
        } else {
            for (auto& e : list) {
                AppItem app;
                app.name = e.name;
                app.targetPath = e.target.empty() ? e.lnkPath : e.target;
                app.iconPath = e.lnkPath;
                app.workingDir = e.workDir;
                items.push_back(std::move(app));
            }
        }
    }

    for (auto& e : roots) {
        AppItem app;
        app.name = e.name;
        app.targetPath = e.target.empty() ? e.lnkPath : e.target;
        app.iconPath = e.lnkPath;
        app.workingDir = e.workDir;
        items.push_back(std::move(app));
    }

    std::sort(items.begin(), items.end(), [](const AppItem& a, const AppItem& b) {
        return ToLower(a.name) < ToLower(b.name);
    });
    return items;
}

}  // namespace

std::vector<AppItem> AppScanner::Scan() {
    std::vector<FlatEntry> entries;

    const wchar_t* startMenuRoots[] = {
        L"%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs",
        L"%PROGRAMDATA%\\Microsoft\\Windows\\Start Menu\\Programs",
        L"%USERPROFILE%\\Desktop",
        L"%PUBLIC%\\Desktop",
    };
    for (auto* rootEnv : startMenuRoots) {
        CollectLnks(ExpandEnv(rootEnv), L"", entries);
    }

    std::set<std::wstring> seenTargets;
    for (auto& e : entries) {
        if (!e.target.empty()) seenTargets.insert(ToLower(e.target));
    }

    // Light pass over common install roots (depth-limited)
    const wchar_t* exeRoots[] = {
        L"%ProgramFiles%",
        L"%ProgramFiles(x86)%",
        L"%LOCALAPPDATA%\\Programs",
    };
    for (auto* rootEnv : exeRoots) {
        CollectExes(ExpandEnv(rootEnv), 0, entries, seenTargets);
    }

    return BuildHierarchy(std::move(entries));
}

}  // namespace orbit
