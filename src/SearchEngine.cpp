#include "SearchEngine.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <set>

namespace orbit {
namespace {

std::wstring KindLabel(SearchKind k) {
    switch (k) {
    case SearchKind::App: return L"Uygulama";
    case SearchKind::Folder: return L"Klasör";
    default: return L"Dosya";
    }
}

void AddAppHits(const std::wstring& query, const std::vector<AppItem>& apps, std::vector<SearchHit>& out, int cap) {
    for (const auto& app : apps) {
        if (static_cast<int>(out.size()) >= cap) return;
        if (app.isAddButton) continue;
        if (!query.empty() && !ContainsInsensitive(app.name, query)) {
            bool childHit = false;
            if (app.isFolder) {
                for (const auto& c : app.children) {
                    if (ContainsInsensitive(c.name, query)) {
                        SearchHit h;
                        h.kind = SearchKind::App;
                        h.title = c.name;
                        h.subtitle = KindLabel(SearchKind::App) + L" · " + app.name;
                        h.path = c.targetPath;
                        h.iconPath = c.iconPath.empty() ? c.targetPath : c.iconPath;
                        out.push_back(std::move(h));
                        childHit = true;
                        if (static_cast<int>(out.size()) >= cap) return;
                    }
                }
            }
            if (!childHit) continue;
            continue;
        }
        SearchHit h;
        h.kind = SearchKind::App;
        h.title = app.name;
        h.subtitle = KindLabel(SearchKind::App);
        h.path = app.targetPath;
        h.iconPath = app.iconPath.empty() ? app.targetPath : app.iconPath;
        out.push_back(std::move(h));
    }
}

void WalkDir(const std::wstring& dir, const std::wstring& query, int depth, int maxDepth,
             std::vector<SearchHit>& out, std::set<std::wstring>& seen, int cap) {
    if (depth > maxDepth || static_cast<int>(out.size()) >= cap) return;

    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        // Skip heavy / system-ish folders
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            auto lower = ToLower(fd.cFileName);
            if (lower == L"node_modules" || lower == L".git" || lower == L"appdata" ||
                lower == L"windows" || lower == L"$recycle.bin") {
                continue;
            }
        }

        std::wstring full = dir + L"\\" + fd.cFileName;
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;

        if (ContainsInsensitive(fd.cFileName, query)) {
            auto key = ToLower(full);
            if (!seen.count(key)) {
                seen.insert(key);
                SearchHit hit;
                hit.kind = isDir ? SearchKind::Folder : SearchKind::File;
                hit.title = fd.cFileName;
                hit.subtitle = KindLabel(hit.kind) + L" · " + dir;
                hit.path = full;
                hit.iconPath = full;
                out.push_back(std::move(hit));
                if (static_cast<int>(out.size()) >= cap) {
                    FindClose(h);
                    return;
                }
            }
        }

        if (isDir) {
            WalkDir(full, query, depth + 1, maxDepth, out, seen, cap);
            if (static_cast<int>(out.size()) >= cap) {
                FindClose(h);
                return;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::wstring KnownPath(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
}

}  // namespace

std::vector<SearchHit> SearchEngine::Query(const std::wstring& query,
                                           const std::vector<AppItem>& apps,
                                           int maxResults) {
    std::vector<SearchHit> out;
    out.reserve(maxResults);

    AddAppHits(query, apps, out, maxResults);

    if (query.size() < 2) return out;  // dosya araması için en az 2 karakter

    std::set<std::wstring> seen;
    for (const auto& h : out) seen.insert(ToLower(h.path));

    const KNOWNFOLDERID* folders[] = {
        &FOLDERID_Desktop,
        &FOLDERID_Documents,
        &FOLDERID_Downloads,
        &FOLDERID_Pictures,
        &FOLDERID_Music,
        &FOLDERID_Videos,
    };
    for (auto* id : folders) {
        auto root = KnownPath(*id);
        if (root.empty()) continue;
        WalkDir(root, query, 0, 3, out, seen, maxResults);
        if (static_cast<int>(out.size()) >= maxResults) break;
    }

    // Recent items (shortcuts)
    auto recent = ExpandEnv(L"%APPDATA%\\Microsoft\\Windows\\Recent");
    WalkDir(recent, query, 0, 1, out, seen, maxResults);

    return out;
}

}  // namespace orbit
