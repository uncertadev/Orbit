#include "SearchEngine.h"

#include "WindowsSearch.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <set>
#include <algorithm>

namespace orbit {
namespace {

ULONGLONG FileTimeToU64(FILETIME ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
}

ULONGLONG RankFromFileTimes(FILETIME created, FILETIME accessed, FILETIME written) {
    return (std::max)({FileTimeToU64(created), FileTimeToU64(accessed), FileTimeToU64(written)});
}

ULONGLONG RankPath(const std::wstring& path) {
    if (path.empty()) return 0;
    // URI / özel protokoller
    if (path.find(L':') != std::wstring::npos && path.find(L'\\') == std::wstring::npos &&
        path.find(L'/') == std::wstring::npos) {
        if (path.rfind(L"ms-settings:", 0) == 0 || path.rfind(L"shell:", 0) == 0) return 0;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return RankFromFileTimes(fad.ftCreationTime, fad.ftLastAccessTime, fad.ftLastWriteTime);
}

struct IndexedApp {
    std::wstring name;
    std::wstring target;
    std::wstring icon;
    std::wstring lnkPath;
};

struct SettingEntry {
    const wchar_t* name;
    const wchar_t* path;  // ms-settings: / exe / shell:
    const wchar_t* icon;  // optional
};

std::wstring KindLabel(SearchKind k) {
    switch (k) {
    case SearchKind::App: return L"Uygulama";
    case SearchKind::Folder: return L"Klasör";
    case SearchKind::Setting: return L"Ayar";
    default: return L"Dosya";
    }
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

std::wstring DisplayNameFromLnk(const std::wstring& lnk) {
    auto slash = lnk.find_last_of(L"\\/");
    std::wstring file = (slash == std::wstring::npos) ? lnk : lnk.substr(slash + 1);
    auto lower = ToLower(file);
    if (lower.ends_with(L".lnk")) file.resize(file.size() - 4);
    return file;
}

void CollectLnks(const std::wstring& dir, int depth, int maxDepth, std::vector<IndexedApp>& out,
                 std::set<std::wstring>& seenNames) {
    if (depth > maxDepth || dir.empty()) return;
    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            CollectLnks(full, depth + 1, maxDepth, out, seenNames);
            continue;
        }
        auto lower = ToLower(fd.cFileName);
        if (!lower.ends_with(L".lnk")) continue;

        IndexedApp app;
        app.name = DisplayNameFromLnk(full);
        app.lnkPath = full;
        app.icon = full;
        std::wstring target, work;
        if (ResolveShortcut(full, target, work)) {
            app.target = target;
        } else {
            app.target = full;  // .lnk'yi aç
        }

        auto key = ToLower(app.name);
        if (seenNames.count(key)) continue;
        // uninstall / help gürültüsünü azalt
        if (key.find(L"uninstall") != std::wstring::npos || key.find(L"kaldır") != std::wstring::npos ||
            key.find(L"kaldir") != std::wstring::npos || key.find(L"help") == 0 ||
            key.find(L"yardım") != std::wstring::npos) {
            continue;
        }
        seenNames.insert(key);
        out.push_back(std::move(app));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::mutex g_indexMutex;
std::vector<IndexedApp> g_startApps;
bool g_indexReady = false;

void EnsureAppIndex() {
    std::lock_guard lock(g_indexMutex);
    if (g_indexReady) return;
    g_startApps.clear();
    std::set<std::wstring> seen;

    auto userPrograms = KnownPath(FOLDERID_Programs);
    auto commonPrograms = KnownPath(FOLDERID_CommonPrograms);
    // Start Menu kökü de (bazı kısayollar Programs dışında)
    auto userStart = KnownPath(FOLDERID_StartMenu);
    auto commonStart = KnownPath(FOLDERID_CommonStartMenu);

    if (!userPrograms.empty()) CollectLnks(userPrograms, 0, 6, g_startApps, seen);
    if (!commonPrograms.empty()) CollectLnks(commonPrograms, 0, 6, g_startApps, seen);
    if (!userStart.empty()) CollectLnks(userStart, 0, 4, g_startApps, seen);
    if (!commonStart.empty()) CollectLnks(commonStart, 0, 4, g_startApps, seen);

    g_indexReady = true;
}

// Türkçe / yaygın Windows ayarları ve araçları
const SettingEntry kSettings[] = {
    {L"Ayarlar", L"ms-settings:", L"ms-settings:"},
    {L"Windows Ayarları", L"ms-settings:", L"ms-settings:"},
    {L"Ekran", L"ms-settings:display", L"ms-settings:display"},
    {L"Ses", L"ms-settings:sound", L"ms-settings:sound"},
    {L"Bildirimler", L"ms-settings:notifications", L"ms-settings:notifications"},
    {L"Odaklanma", L"ms-settings:quiethours", L"ms-settings:quiethours"},
    {L"Güç ve uyku", L"ms-settings:powersleep", L"ms-settings:powersleep"},
    {L"Depolama", L"ms-settings:storagesense", L"ms-settings:storagesense"},
    {L"Disk Temizleme", L"cleanmgr.exe", L"cleanmgr.exe"},
    {L"Disk Cleanup", L"cleanmgr.exe", L"cleanmgr.exe"},
    {L"Depolama Sense", L"ms-settings:storagepolicies", L"ms-settings:storagepolicies"},
    {L"Uygulamalar", L"ms-settings:appsfeatures", L"ms-settings:appsfeatures"},
    {L"Yüklü uygulamalar", L"ms-settings:appsfeatures", L"ms-settings:appsfeatures"},
    {L"Varsayılan uygulamalar", L"ms-settings:defaultapps", L"ms-settings:defaultapps"},
    {L"Başlangıç uygulamaları", L"ms-settings:startupapps", L"ms-settings:startupapps"},
    {L"Bluetooth", L"ms-settings:bluetooth", L"ms-settings:bluetooth"},
    {L"Wi-Fi", L"ms-settings:network-wifi", L"ms-settings:network-wifi"},
    {L"Ağ ve İnternet", L"ms-settings:network", L"ms-settings:network"},
    {L"Ethernet", L"ms-settings:network-ethernet", L"ms-settings:network-ethernet"},
    {L"VPN", L"ms-settings:network-vpn", L"ms-settings:network-vpn"},
    {L"Proxy", L"ms-settings:network-proxy", L"ms-settings:network-proxy"},
    {L"Kişiselleştirme", L"ms-settings:personalization", L"ms-settings:personalization"},
    {L"Arka plan", L"ms-settings:personalization-background", L"ms-settings:personalization-background"},
    {L"Renkler", L"ms-settings:colors", L"ms-settings:colors"},
    {L"Temalar", L"ms-settings:themes", L"ms-settings:themes"},
    {L"Kilit ekranı", L"ms-settings:lockscreen", L"ms-settings:lockscreen"},
    {L"Görev çubuğu", L"ms-settings:taskbar", L"ms-settings:taskbar"},
    {L"Başlat", L"ms-settings:personalization-start", L"ms-settings:personalization-start"},
    {L"Saat ve dil", L"ms-settings:dateandtime", L"ms-settings:dateandtime"},
    {L"Bölge", L"ms-settings:regionformatting", L"ms-settings:regionformatting"},
    {L"Dil", L"ms-settings:regionlanguage", L"ms-settings:regionlanguage"},
    {L"Hesaplar", L"ms-settings:yourinfo", L"ms-settings:yourinfo"},
    {L"Oturum açma seçenekleri", L"ms-settings:signinoptions", L"ms-settings:signinoptions"},
    {L"Windows Update", L"ms-settings:windowsupdate", L"ms-settings:windowsupdate"},
    {L"Güncelleme", L"ms-settings:windowsupdate", L"ms-settings:windowsupdate"},
    {L"Sistem bilgisi", L"ms-settings:about", L"ms-settings:about"},
    {L"Hakkında", L"ms-settings:about", L"ms-settings:about"},
    {L"Ekran kartı", L"ms-settings:display-advancedgraphics", L"ms-settings:display-advancedgraphics"},
    {L"Grafik ayarları", L"ms-settings:display-advancedgraphics", L"ms-settings:display-advancedgraphics"},
    {L"Gizlilik", L"ms-settings:privacy", L"ms-settings:privacy"},
    {L"Kamera", L"ms-settings:privacy-webcam", L"ms-settings:privacy-webcam"},
    {L"Mikrofon", L"ms-settings:privacy-microphone", L"ms-settings:privacy-microphone"},
    {L"Konum", L"ms-settings:privacy-location", L"ms-settings:privacy-location"},
    {L"Zaman ve dil", L"ms-settings:dateandtime", L"ms-settings:dateandtime"},
    {L"Erişim kolaylığı", L"ms-settings:easeofaccess-display", L"ms-settings:easeofaccess-display"},
    {L"Gece ışığı", L"ms-settings:nightlight", L"ms-settings:nightlight"},
    {L"Projektör", L"ms-settings:project", L"ms-settings:project"},
    {L"Troubleshoot", L"ms-settings:troubleshoot", L"ms-settings:troubleshoot"},
    {L"Sorun giderme", L"ms-settings:troubleshoot", L"ms-settings:troubleshoot"},
    {L"Geri yükleme", L"ms-settings:recovery", L"ms-settings:recovery"},
    {L"Etkinleştirme", L"ms-settings:activation", L"ms-settings:activation"},
    {L"Geliştirici", L"ms-settings:developers", L"ms-settings:developers"},
    {L"For developers", L"ms-settings:developers", L"ms-settings:developers"},
    {L"Denetim Masası", L"control.exe", L"control.exe"},
    {L"Control Panel", L"control.exe", L"control.exe"},
    {L"Aygıt Yöneticisi", L"devmgmt.msc", L"devmgmt.msc"},
    {L"Device Manager", L"devmgmt.msc", L"devmgmt.msc"},
    {L"Görev Yöneticisi", L"taskmgr.exe", L"taskmgr.exe"},
    {L"Task Manager", L"taskmgr.exe", L"taskmgr.exe"},
    {L"Kayıt Defteri", L"regedit.exe", L"regedit.exe"},
    {L"Registry Editor", L"regedit.exe", L"regedit.exe"},
    {L"Hizmetler", L"services.msc", L"services.msc"},
    {L"Services", L"services.msc", L"services.msc"},
    {L"Sistem Yapılandırması", L"msconfig.exe", L"msconfig.exe"},
    {L"Disk Yönetimi", L"diskmgmt.msc", L"diskmgmt.msc"},
    {L"Disk Management", L"diskmgmt.msc", L"diskmgmt.msc"},
    {L"Olay Görüntüleyicisi", L"eventvwr.msc", L"eventvwr.msc"},
    {L"Kaynak İzleyicisi", L"resmon.exe", L"resmon.exe"},
    {L"Performans İzleyicisi", L"perfmon.exe", L"perfmon.exe"},
    {L"Karakter Eşlem", L"charmap.exe", L"charmap.exe"},
    {L"Yapıştırma", L"ms-settings:clipboard", L"ms-settings:clipboard"},
    {L"Pano", L"ms-settings:clipboard", L"ms-settings:clipboard"},
    {L"Fare", L"ms-settings:mousetouchpad", L"ms-settings:mousetouchpad"},
    {L"Klavye", L"ms-settings:typing", L"ms-settings:typing"},
    {L"Dokunmatik yüzey", L"ms-settings:devices-touchpad", L"ms-settings:devices-touchpad"},
    {L"Yazıcılar", L"ms-settings:printers", L"ms-settings:printers"},
    {L"Piller", L"ms-settings:batterysaver", L"ms-settings:batterysaver"},
    {L"Pil", L"ms-settings:batterysaver", L"ms-settings:batterysaver"},
};

void AddUnique(std::vector<SearchHit>& out, std::set<std::wstring>& seen, SearchHit hit, int cap) {
    if (static_cast<int>(out.size()) >= cap) return;
    auto key = ToLower(hit.path + L"|" + hit.title);
    if (seen.count(key)) return;
    seen.insert(key);
    if (hit.rankTime == 0 && !hit.path.empty()) hit.rankTime = RankPath(hit.path);
    out.push_back(std::move(hit));
}

void AddOrbitPins(const std::wstring& query, const std::vector<AppItem>& apps, std::vector<SearchHit>& out,
                  std::set<std::wstring>& seen, int cap) {
    for (const auto& app : apps) {
        if (static_cast<int>(out.size()) >= cap) return;
        if (app.isAddButton) continue;

        auto push = [&](const AppItem& a, const std::wstring& group) {
            SearchHit h;
            h.kind = a.isFolder ? SearchKind::Folder : SearchKind::App;
            h.title = a.name;
            h.subtitle = group.empty() ? KindLabel(h.kind) : (KindLabel(SearchKind::App) + L" · " + group);
            if (a.isFolder) h.subtitle = L"Grup";
            h.path = a.targetPath;
            h.iconPath = a.iconPath.empty() ? a.targetPath : a.iconPath;
            AddUnique(out, seen, std::move(h), cap);
        };

        if (query.empty() || ContainsInsensitive(app.name, query)) {
            push(app, L"");
        }
        if (app.isFolder) {
            for (const auto& c : app.children) {
                if (query.empty() || ContainsInsensitive(c.name, query)) push(c, app.name);
            }
        }
    }
}

void AddStartMenuApps(const std::wstring& query, std::vector<SearchHit>& out, std::set<std::wstring>& seen,
                      int cap) {
    EnsureAppIndex();
    std::lock_guard lock(g_indexMutex);
    for (const auto& app : g_startApps) {
        if (static_cast<int>(out.size()) >= cap) return;
        if (!query.empty() && !ContainsInsensitive(app.name, query) &&
            !ContainsInsensitive(app.target, query)) {
            continue;
        }
        SearchHit h;
        h.kind = SearchKind::App;
        h.title = app.name;
        h.subtitle = KindLabel(SearchKind::App);
        h.path = app.target.empty() ? app.lnkPath : app.target;
        h.iconPath = app.icon;
        // .lnk son kullanım/değişim tercih
        h.rankTime = (std::max)(RankPath(app.lnkPath), RankPath(app.target));
        AddUnique(out, seen, std::move(h), cap);
    }
}

void AddSettings(const std::wstring& query, std::vector<SearchHit>& out, std::set<std::wstring>& seen, int cap) {
    for (const auto& s : kSettings) {
        if (static_cast<int>(out.size()) >= cap) return;
        if (!query.empty() && !ContainsInsensitive(s.name, query)) continue;
        SearchHit h;
        h.kind = SearchKind::Setting;
        h.title = s.name;
        h.subtitle = KindLabel(SearchKind::Setting);
        h.path = s.path;
        h.iconPath = s.icon ? s.icon : s.path;
        AddUnique(out, seen, std::move(h), cap);
    }
}

bool IsExtensionToken(const std::wstring& token) {
    if (token.empty()) return false;
    for (wchar_t c : token) {
        if (!iswalnum(c)) return false;
    }
    return token.size() <= 8;
}

// "pdf" / ".pdf" / "*.pdf" → ".pdf"  (boş = uzantı değil)
std::wstring ExtensionFromQuery(std::wstring q) {
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    q = ToLower(q);
    if (q.empty()) return {};

    if (q.size() >= 3 && q[0] == L'*' && q[1] == L'.') {
        std::wstring ext = q.substr(2);
        return IsExtensionToken(ext) ? (L"." + ext) : std::wstring{};
    }
    if (q[0] == L'.') {
        std::wstring ext = q.substr(1);
        return IsExtensionToken(ext) ? q : std::wstring{};
    }
    if (q.size() >= 2 && q.size() <= 5 && IsExtensionToken(q)) return L"." + q;
    return {};
}

bool NameMatchesQuery(const std::wstring& fileName, const std::wstring& query) {
    if (query.empty()) return true;

    std::wstring q = query;
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    if (q.empty()) return false;

    // Glob: *.xlsx, report*.pdf, ??draft.*  (TR/EN fold ile)
    if (q.find(L'*') != std::wstring::npos || q.find(L'?') != std::wstring::npos) {
        const auto foldedName = FoldForSearch(fileName);
        const auto foldedQ = FoldForSearch(q);
        if (PathMatchSpecW(foldedName.c_str(), foldedQ.c_str())) return true;
        // "*.xlsx" PathMatchSpec ile de uzantıya düş
        if (auto ext = ExtensionFromQuery(q); !ext.empty()) {
            return foldedName.ends_with(ext);
        }
        return false;
    }

    if (ContainsInsensitive(fileName, q)) return true;

    if (auto ext = ExtensionFromQuery(q); !ext.empty()) {
        return ToLower(fileName).ends_with(ext);
    }
    return false;
}

bool IsSkippedDirName(const std::wstring& nameLower) {
    return nameLower == L"node_modules" || nameLower == L".git" || nameLower == L"appdata" ||
           nameLower == L"windows" || nameLower == L"windows.old" || nameLower == L"$recycle.bin" ||
           nameLower == L"system volume information" || nameLower == L"recovery" ||
           nameLower == L"program files" || nameLower == L"program files (x86)" || nameLower == L"programdata" ||
           nameLower == L"msocache" || nameLower == L"perflogs" || nameLower == L"$windows.~bt" ||
           nameLower == L"$windows.~ws";
}

bool Cancelled(const std::atomic<bool>* cancel) {
    return cancel && cancel->load(std::memory_order_relaxed);
}

void WalkDir(const std::wstring& dir, const std::wstring& query, int depth, int maxDepth,
             std::vector<SearchHit>& out, std::set<std::wstring>& seen, int cap,
             const std::atomic<bool>* cancel = nullptr,
             const std::function<void(SearchHit&&)>* onHit = nullptr) {
    if (depth > maxDepth || static_cast<int>(out.size()) >= cap || Cancelled(cancel)) return;

    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (Cancelled(cancel)) break;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;

        const bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (isDir) {
            auto lower = ToLower(fd.cFileName);
            if (IsSkippedDirName(lower)) continue;
            // Derin taramada gizli sistem klasörlerini atla (kullanıcı klasörü kökünde değilse)
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) != 0 &&
                (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0) {
                continue;
            }
        }

        std::wstring full = dir + L"\\" + fd.cFileName;

        if (NameMatchesQuery(fd.cFileName, query)) {
            SearchHit hit;
            hit.kind = isDir ? SearchKind::Folder : SearchKind::File;
            hit.title = fd.cFileName;
            hit.subtitle = KindLabel(hit.kind) + L" · " + dir;
            hit.path = full;
            hit.iconPath = full;
            hit.rankTime = RankFromFileTimes(fd.ftCreationTime, fd.ftLastAccessTime, fd.ftLastWriteTime);
            if (onHit) {
                // Deep: yol bazlı teklik (excludePaths ile uyumlu)
                auto key = ToLower(full);
                if (!seen.count(key) && static_cast<int>(out.size()) < cap) {
                    seen.insert(key);
                    out.push_back(hit);
                    (*onHit)(std::move(hit));
                }
            } else {
                AddUnique(out, seen, std::move(hit), cap);
            }
            if (static_cast<int>(out.size()) >= cap) {
                FindClose(h);
                return;
            }
        }

        if (isDir) {
            WalkDir(full, query, depth + 1, maxDepth, out, seen, cap, cancel, onHit);
            if (static_cast<int>(out.size()) >= cap || Cancelled(cancel)) {
                FindClose(h);
                return;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

bool IsExtOrShortQuery(const std::wstring& query) {
    return !ExtensionFromQuery(query).empty();
}

bool PathExistsDir(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::vector<std::wstring> CollectDeepRoots() {
    std::vector<std::wstring> roots;
    std::set<std::wstring> seen;

    auto addRoot = [&](std::wstring path) {
        if (path.empty()) return;
        while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
        const bool driveRoot = path.size() == 2 && path[1] == L':';
        if (!driveRoot && !PathExistsDir(path)) return;
        auto key = ToLower(path);
        if (seen.count(key)) return;
        seen.insert(key);
        roots.push_back(std::move(path));
    };

    const KNOWNFOLDERID* folders[] = {
        &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads,
        &FOLDERID_Pictures, &FOLDERID_Music,    &FOLDERID_Videos,
        &FOLDERID_Profile,
    };
    for (auto* id : folders) addRoot(KnownPath(*id));
    addRoot(ExpandEnv(L"%APPDATA%\\Microsoft\\Windows\\Recent"));

    // Google Drive / bulut ayna klasörleri (sürücü harfi olmasa bile)
    addRoot(ExpandEnv(L"%USERPROFILE%\\Google Drive"));
    addRoot(ExpandEnv(L"%USERPROFILE%\\My Drive"));
    addRoot(ExpandEnv(L"%USERPROFILE%\\GoogleDrive"));
    addRoot(ExpandEnv(L"%LOCALAPPDATA%\\Google\\DriveFS"));

    wchar_t drives[512]{};
    if (GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)), drives)) {
        for (wchar_t* p = drives; *p; p += wcslen(p) + 1) {
            const UINT type = GetDriveTypeW(p);
            // Sabit disk + bulut/ağ ayna (Google Drive File Stream çoğu zaman FIXED veya REMOTE)
            if (type != DRIVE_FIXED && type != DRIVE_REMOTE) continue;
            addRoot(p);
        }
    }
    return roots;
}

void SortHits(std::vector<SearchHit>& out) {
    std::stable_sort(out.begin(), out.end(), [](const SearchHit& a, const SearchHit& b) {
        if (a.rankTime != b.rankTime) return a.rankTime > b.rankTime;
        return a.title < b.title;
    });
}

}  // namespace

void SearchEngine::RefreshAppIndex() {
    {
        std::lock_guard lock(g_indexMutex);
        g_indexReady = false;
        g_startApps.clear();
    }
    EnsureAppIndex();
}

bool SearchEngine::IsExtensionQuery(const std::wstring& query) {
    return IsExtOrShortQuery(query);
}

bool SearchEngine::QueryEligibleForDeep(const std::wstring& query) {
    if (query.size() >= 2) return true;
    return IsExtOrShortQuery(query);
}

int SearchEngine::CountFileFolderHits(const std::vector<SearchHit>& hits) {
    int n = 0;
    for (const auto& h : hits) {
        if (h.kind == SearchKind::File || h.kind == SearchKind::Folder) ++n;
    }
    return n;
}

std::vector<SearchHit> SearchEngine::Query(const std::wstring& query, const std::vector<AppItem>& apps,
                                           int maxResults) {
    std::vector<SearchHit> out;
    out.reserve(maxResults);
    std::set<std::wstring> seen;

    const bool extOnly = IsExtensionQuery(query);

    // Uzantı sorgusunda (*.xlsx) uygulama/ayar gürültüsü olmasın — yalnız dosya
    if (!extOnly) {
        AddOrbitPins(query, apps, out, seen, maxResults);
        AddStartMenuApps(query, out, seen, maxResults);
        AddSettings(query, out, seen, maxResults);
    }

    if (!QueryEligibleForDeep(query)) {
        SortHits(out);
        return out;
    }

    // Windows Search indeksi (sonuçlar FileNameMatchesQuery ile süzülür)
    const bool indexed = QueryWindowsSearchIndex(query, maxResults, out, seen);

    // İndeks zayıfsa veya uzantı sorgusu: bilinen klasörlerde sığ tarama
    if (extOnly || !indexed || static_cast<int>(out.size()) < (std::min)(maxResults, kDeepThinThreshold)) {
        const KNOWNFOLDERID* folders[] = {
            &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads,
            &FOLDERID_Pictures, &FOLDERID_Music,    &FOLDERID_Videos,
        };
        for (auto* id : folders) {
            auto root = KnownPath(*id);
            if (root.empty()) continue;
            WalkDir(root, query, 0, 3, out, seen, maxResults);
            if (static_cast<int>(out.size()) >= maxResults) break;
        }
        auto recent = ExpandEnv(L"%APPDATA%\\Microsoft\\Windows\\Recent");
        WalkDir(recent, query, 0, 1, out, seen, maxResults);
    }

    // Emniyet: uzantı sorgusunda dosya adına uymayanları at
    if (extOnly) {
        out.erase(std::remove_if(out.begin(), out.end(),
                                 [&](const SearchHit& h) { return !NameMatchesQuery(h.title, query); }),
                  out.end());
    }

    SortHits(out);
    return out;
}

void SearchEngine::DeepQuery(const std::wstring& query, const std::set<std::wstring>& excludePaths,
                             int maxResults, const std::atomic<bool>* cancel,
                             const std::function<void(std::vector<SearchHit>&& batch, bool finished)>& onBatch) {
    if (!onBatch) return;
    if (!QueryEligibleForDeep(query) || maxResults <= 0) {
        onBatch({}, true);
        return;
    }

    std::vector<SearchHit> collected;
    collected.reserve(maxResults);
    std::set<std::wstring> seen = excludePaths;
    std::vector<SearchHit> batch;
    batch.reserve(kDeepBatchSize);
    ULONGLONG lastFlush = GetTickCount64();

    auto flush = [&](bool finished) {
        if (!batch.empty() || finished) {
            onBatch(std::move(batch), finished);
            batch.clear();
            batch.reserve(kDeepBatchSize);
            lastFlush = GetTickCount64();
        }
    };

    std::function<void(SearchHit&&)> onHit = [&](SearchHit&& hit) {
        batch.push_back(std::move(hit));
        const ULONGLONG now = GetTickCount64();
        if (static_cast<int>(batch.size()) >= kDeepBatchSize || (now - lastFlush) >= kDeepFlushMs) {
            flush(false);
        }
    };

    const auto roots = CollectDeepRoots();
    for (const auto& root : roots) {
        if (Cancelled(cancel) || static_cast<int>(collected.size()) >= maxResults) break;
        WalkDir(root, query, 0, kDeepMaxDepth, collected, seen, maxResults, cancel, &onHit);
    }

    if (Cancelled(cancel)) {
        flush(true);
        return;
    }
    flush(true);
}

}  // namespace orbit
