#include "WindowsSearch.h"

#include <searchapi.h>
#include <propkey.h>
#include <shlwapi.h>

#include <comdef.h>

// ADODB 6.0 (msado15) — Windows Search OLE DB sonuçları için
#import "libid:B691E011-1797-432E-907A-4D8C69339129" version("6.0") rename_namespace("ADO") \
    rename("EOF", "EndOfFile")

namespace orbit {
namespace {

std::wstring VariantToString(const _variant_t& v) {
    if (v.vt == VT_NULL || v.vt == VT_EMPTY) return {};
    try {
        _bstr_t b(v);
        const wchar_t* p = b;
        return p ? std::wstring(p) : std::wstring{};
    } catch (...) {
        return {};
    }
}

ULONGLONG VariantToFileTimeRank(const _variant_t& v) {
    if (v.vt == VT_NULL || v.vt == VT_EMPTY) return 0;
    try {
        if (v.vt == VT_DATE) {
            SYSTEMTIME st{};
            if (!VariantTimeToSystemTime(v.date, &st)) return 0;
            FILETIME ft{};
            if (!SystemTimeToFileTime(&st, &ft)) return 0;
            ULARGE_INTEGER u;
            u.LowPart = ft.dwLowDateTime;
            u.HighPart = ft.dwHighDateTime;
            return u.QuadPart;
        }
        _variant_t copy(v);
        copy.ChangeType(VT_DATE);
        return VariantToFileTimeRank(copy);
    } catch (...) {
        return 0;
    }
}

std::wstring NormalizePath(std::wstring path) {
    if (path.empty()) return path;
    // file:///C:/... veya file:C:/...
    if (path.rfind(L"file:", 0) == 0) {
        wchar_t buf[MAX_PATH * 4]{};
        DWORD len = static_cast<DWORD>(std::size(buf));
        if (SUCCEEDED(PathCreateFromUrlW(path.c_str(), buf, &len, 0))) {
            path = buf;
        } else {
            path.erase(0, 5);
            while (!path.empty() && path.front() == L'/') path.erase(path.begin());
            if (path.size() >= 2 && path[1] == L'|') path[1] = L':';
            for (auto& ch : path) {
                if (ch == L'/') ch = L'\\';
            }
        }
    }
    return path;
}

bool IsExtToken(const std::wstring& token) {
    if (token.empty() || token.size() > 8) return false;
    for (wchar_t c : token) {
        if (!iswalnum(c)) return false;
    }
    return true;
}

// "pdf" / ".pdf" / "*.pdf" → "pdf"
std::wstring ExtFromQuery(std::wstring q) {
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    q = ToLower(q);
    if (q.size() >= 3 && q[0] == L'*' && q[1] == L'.') {
        std::wstring e = q.substr(2);
        return IsExtToken(e) ? e : std::wstring{};
    }
    if (!q.empty() && q[0] == L'.') {
        std::wstring e = q.substr(1);
        return IsExtToken(e) ? e : std::wstring{};
    }
    if (q.size() >= 2 && q.size() <= 5 && IsExtToken(q)) return q;
    return {};
}

bool FileNameMatchesQuery(const std::wstring& fileName, const std::wstring& query) {
    if (fileName.empty()) return false;
    std::wstring q = query;
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    if (q.empty()) return true;

    if (auto ext = ExtFromQuery(q); !ext.empty()) {
        return ToLower(fileName).ends_with(L"." + ext);
    }
    if (q.find(L'*') != std::wstring::npos || q.find(L'?') != std::wstring::npos) {
        return PathMatchSpecW(FoldForSearch(fileName).c_str(), FoldForSearch(q).c_str()) != FALSE;
    }
    return ContainsInsensitive(fileName, q);
}

std::wstring BuildAqs(const std::wstring& query) {
    std::wstring q = query;
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    if (q.empty()) return {};

    // Uzantı: pdf / .pdf / *.pdf → yalnızca FileExtension (içerik araması yok)
    if (std::wstring ext = ExtFromQuery(q); !ext.empty()) {
        return L"System.FileExtension:" + ext;
    }

    // AQS özel karakterleri sadeleştir (glob * sonda bırakılabilir)
    std::wstring cleaned;
    cleaned.reserve(q.size());
    for (wchar_t c : q) {
        if (c == L'"' || c == L'(' || c == L')' || c == L'<' || c == L'>') continue;
        cleaned.push_back(c);
    }
    if (cleaned.empty()) return {};
    if (cleaned.back() != L'*') cleaned.push_back(L'*');
    return cleaned;
}

_variant_t FieldValue(ADO::_RecordsetPtr& rs, const wchar_t* name) {
    try {
        return rs->Fields->GetItem(name)->Value;
    } catch (...) {
        return _variant_t();
    }
}

}  // namespace

bool QueryWindowsSearchIndex(const std::wstring& query, int maxResults, std::vector<SearchHit>& out,
                             std::set<std::wstring>& seen) {
    if (query.empty() || maxResults <= 0) return false;
    if (static_cast<int>(out.size()) >= maxResults) return true;

    const std::wstring aqs = BuildAqs(query);
    if (aqs.empty()) return false;

    ComPtr<ISearchManager> manager;
    if (FAILED(CoCreateInstance(__uuidof(CSearchManager), nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&manager))) ||
        !manager) {
        return false;
    }

    ComPtr<ISearchCatalogManager> catalog;
    if (FAILED(manager->GetCatalog(L"SystemIndex", &catalog)) || !catalog) return false;

    ComPtr<ISearchQueryHelper> helper;
    if (FAILED(catalog->GetQueryHelper(&helper)) || !helper) return false;

    const int remain = maxResults - static_cast<int>(out.size());
    helper->put_QueryMaxResults(remain);
    helper->put_QuerySelectColumns(
        L"System.ItemNameDisplay, System.ItemPathDisplay, System.ItemUrl, System.DateModified, System.Kind");
    helper->put_QuerySorting(L"System.DateModified DESC");

    LPWSTR sql = nullptr;
    if (FAILED(helper->GenerateSQLFromUserQuery(aqs.c_str(), &sql)) || !sql) return false;

    LPWSTR connStr = nullptr;
    if (FAILED(helper->get_ConnectionString(&connStr)) || !connStr) {
        CoTaskMemFree(sql);
        return false;
    }

    bool ok = false;
    try {
        ADO::_ConnectionPtr conn(__uuidof(ADO::Connection));
        conn->Open(connStr, L"", L"", ADO::adConnectUnspecified);

        ADO::_RecordsetPtr rs(__uuidof(ADO::Recordset));
        rs->Open(sql, conn.GetInterfacePtr(), ADO::adOpenForwardOnly, ADO::adLockReadOnly, ADO::adCmdText);

        while (rs && rs->EndOfFile == VARIANT_FALSE && static_cast<int>(out.size()) < maxResults) {
            std::wstring title = VariantToString(FieldValue(rs, L"System.ItemNameDisplay"));
            std::wstring path = VariantToString(FieldValue(rs, L"System.ItemPathDisplay"));
            if (path.empty()) path = NormalizePath(VariantToString(FieldValue(rs, L"System.ItemUrl")));
            else path = NormalizePath(path);

            if (title.empty() && !path.empty()) {
                auto slash = path.find_last_of(L"\\/");
                title = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
            }

            if (!title.empty() || !path.empty()) {
                // İndeks içerik/kelime eşleştirmesi yapabilir (xlsx → excel, js içinde "xlsx").
                // Uzantı / glob sorgularında dosya adına sıkı filtre uygula.
                if (!FileNameMatchesQuery(title, query)) {
                    rs->MoveNext();
                    continue;
                }

                std::wstring kind = ToLower(VariantToString(FieldValue(rs, L"System.Kind")));
                SearchHit hit;
                hit.kind = (kind.find(L"folder") != std::wstring::npos) ? SearchKind::Folder : SearchKind::File;
                hit.title = title;
                hit.path = path;
                hit.iconPath = path;
                hit.subtitle = (hit.kind == SearchKind::Folder ? L"Klasör" : L"Dosya");
                if (!path.empty()) {
                    auto slash = path.find_last_of(L"\\/");
                    if (slash != std::wstring::npos)
                        hit.subtitle += L" · " + path.substr(0, slash);
                }
                hit.rankTime = VariantToFileTimeRank(FieldValue(rs, L"System.DateModified"));

                auto key = ToLower(hit.path + L"|" + hit.title);
                if (!seen.count(key)) {
                    seen.insert(key);
                    out.push_back(std::move(hit));
                }
            }
            rs->MoveNext();
        }

        if (rs && rs->State != ADO::adStateClosed) rs->Close();
        if (conn && conn->State != ADO::adStateClosed) conn->Close();
        ok = true;
    } catch (...) {
        ok = false;
    }

    CoTaskMemFree(sql);
    CoTaskMemFree(connStr);
    return ok;
}

}  // namespace orbit
