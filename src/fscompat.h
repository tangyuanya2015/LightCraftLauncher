#pragma once
// ============================================================================
// fscompat.h —— std::filesystem 兼容层
//
// 用途：Dev-C++ 自带的 TDM-GCC 4.9.2（以及其它 GCC < 8）没有 <filesystem>，
//       这里用纯 Win32 API 实现本项目用到的那一小部分接口，行为与
//       Windows 上的 std::filesystem 保持一致。
//
// 若编译器原生支持 <filesystem>，common.h 会直接使用标准库，本文件不参与编译。
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
#include <vector>
#include <system_error>
#include <cstdint>

namespace fscompat_detail {

inline std::wstring U8ToW(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring r((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &r[0], n);
    return r;
}

inline std::string WToU8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string r((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &r[0], n, nullptr, nullptr);
    return r;
}

inline bool IsSep(wchar_t c) { return c == L'\\' || c == L'/'; }

// 比较用的规范化：分隔符统一为 '\\'，字母转小写（Windows 文件系统大小写不敏感）
inline std::wstring Norm(const std::wstring& s) {
    std::wstring r(s);
    for (size_t i = 0; i < r.size(); i++) {
        if (r[i] == L'/') r[i] = L'\\';
        else if (r[i] >= L'A' && r[i] <= L'Z') r[i] = (wchar_t)(r[i] - L'A' + L'a');
    }
    return r;
}

inline std::error_code LastErr() {
    return std::error_code((int)GetLastError(), std::system_category());
}

inline bool IsAbsStr(const std::wstring& s) {
    if (s.size() >= 3) {
        wchar_t c = s[0];
        if (((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) && s[1] == L':') return true;
    }
    return s.size() >= 2 && IsSep(s[0]) && IsSep(s[1]);
}

} // namespace fscompat_detail

namespace fs {

// ---------------------------------------------------------------- path
class path {
public:
    path() {}
    path(const path& o) : s_(o.s_) {}
    path(const std::wstring& s) : s_(s) {}
    path(const wchar_t* s) : s_(s ? s : L"") {}
    path(const std::string& s) : s_(fscompat_detail::U8ToW(s)) {}
    path(const char* s) : s_(fscompat_detail::U8ToW(s ? std::string(s) : std::string())) {}

    path& operator=(const path& o) { s_ = o.s_; return *this; }
    path& operator=(const std::wstring& s) { s_ = s; return *this; }

    std::wstring wstring() const { return s_; }
    std::string  u8string() const { return fscompat_detail::WToU8(s_); }
    std::string  string() const { return fscompat_detail::WToU8(s_); }
    const std::wstring& native() const { return s_; }
    const wchar_t* c_str() const { return s_.c_str(); }

    bool empty() const { return s_.empty(); }
    void clear() { s_.clear(); }
    size_t size() const { return s_.size(); }

    path filename() const {
        std::wstring t(s_);
        while (!t.empty() && fscompat_detail::IsSep(t[t.size() - 1])) t.erase(t.size() - 1);
        size_t pos = t.find_last_of(L"\\/");
        if (pos == std::wstring::npos) return path(t);
        return path(t.substr(pos + 1));
    }

    path parent_path() const {
        std::wstring t(s_);
        while (!t.empty() && fscompat_detail::IsSep(t[t.size() - 1])) t.erase(t.size() - 1);
        size_t pos = t.find_last_of(L"\\/");
        if (pos == std::wstring::npos) return path();
        return path(t.substr(0, pos));
    }

    path extension() const {
        std::wstring f = filename().wstring();
        size_t pos = f.rfind(L'.');
        if (pos == std::wstring::npos || pos == 0) return path();
        return path(f.substr(pos));
    }

    path stem() const {
        std::wstring f = filename().wstring();
        size_t pos = f.rfind(L'.');
        if (pos == std::wstring::npos || pos == 0) return path(f);
        return path(f.substr(0, pos));
    }

    bool is_absolute() const { return fscompat_detail::IsAbsStr(s_); }

    path operator/(const path& r) const { return join(r.s_); }
    path operator/(const std::wstring& r) const { return join(r); }
    path operator/(const wchar_t* r) const { return join(r ? std::wstring(r) : std::wstring()); }
    path operator/(const std::string& r) const { return join(fscompat_detail::U8ToW(r)); }

    path& operator+=(const path& r) { s_ += r.s_; return *this; }
    path& operator+=(const std::wstring& r) { s_ += r; return *this; }
    path& operator+=(const wchar_t* r) { if (r) s_ += r; return *this; }
    path& operator+=(const std::string& r) { s_ += fscompat_detail::U8ToW(r); return *this; }

    path& operator/=(const path& r) { *this = join(r.s_); return *this; }
    path& operator/=(const std::wstring& r) { *this = join(r); return *this; }
    path& operator/=(const wchar_t* r) { *this = join(r ? std::wstring(r) : std::wstring()); return *this; }
    path& operator/=(const std::string& r) { *this = join(fscompat_detail::U8ToW(r)); return *this; }

    bool operator==(const path& o) const { return fscompat_detail::Norm(s_) == fscompat_detail::Norm(o.s_); }
    bool operator!=(const path& o) const { return !(*this == o); }
    bool operator==(const std::wstring& o) const { return fscompat_detail::Norm(s_) == fscompat_detail::Norm(o); }
    bool operator!=(const std::wstring& o) const { return !(*this == o); }
    bool operator==(const wchar_t* o) const { return *this == (o ? std::wstring(o) : std::wstring()); }
    bool operator!=(const wchar_t* o) const { return !(*this == o); }
    bool operator==(const std::string& o) const { return fscompat_detail::Norm(s_) == fscompat_detail::Norm(fscompat_detail::U8ToW(o)); }
    bool operator<(const path& o) const { return fscompat_detail::Norm(s_) < fscompat_detail::Norm(o.s_); }

private:
    path join(const std::wstring& r) const {
        if (r.empty()) return *this;
        if (fscompat_detail::IsAbsStr(r)) return path(r);
        if (s_.empty()) return path(r);
        if (fscompat_detail::IsSep(s_[s_.size() - 1])) return path(s_ + r);
        return path(s_ + L'\\' + r);
    }
    std::wstring s_;
};

inline path operator/(const std::wstring& a, const path& b) { return path(a) / b; }
inline path operator/(const wchar_t* a, const path& b) { return path(a) / b; }

// ---------------------------------------------------------------- 查询
inline bool attr_of(const path& p, DWORD& a, std::error_code& ec) {
    a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) { ec = fscompat_detail::LastErr(); return false; }
    ec.clear();
    return true;
}

inline bool exists(const path& p, std::error_code& ec) {
    DWORD a;
    return attr_of(p, a, ec);
}
inline bool exists(const path& p) { std::error_code ec; return exists(p, ec); }

inline bool is_directory(const path& p, std::error_code& ec) {
    DWORD a;
    if (!attr_of(p, a, ec)) return false;
    return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}
inline bool is_directory(const path& p) { std::error_code ec; return is_directory(p, ec); }

inline bool is_regular_file(const path& p, std::error_code& ec) {
    DWORD a;
    if (!attr_of(p, a, ec)) return false;
    return (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}
inline bool is_regular_file(const path& p) { std::error_code ec; return is_regular_file(p, ec); }

inline uint64_t file_size(const path& p, std::error_code& ec) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) { ec = fscompat_detail::LastErr(); return 0; }
    if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        ec = std::error_code((int)ERROR_INVALID_FUNCTION, std::system_category());
        return 0;
    }
    ec.clear();
    return ((uint64_t)d.nFileSizeHigh << 32) | (uint64_t)d.nFileSizeLow;
}
inline uint64_t file_size(const path& p) { std::error_code ec; return file_size(p, ec); }

inline path temp_directory_path() {
    wchar_t buf[MAX_PATH + 2];
    DWORD n = GetTempPathW(MAX_PATH + 2, buf);
    if (n == 0 || n > MAX_PATH + 2) return path(std::wstring(L"."));
    return path(std::wstring(buf, (size_t)n));
}

// ---------------------------------------------------------------- 目录创建
inline bool create_directories(const path& p, std::error_code& ec) {
    if (p.empty()) { ec = std::error_code((int)ERROR_INVALID_PARAMETER, std::system_category()); return false; }
    DWORD a = GetFileAttributesW(p.c_str());
    if (a != INVALID_FILE_ATTRIBUTES) {
        // 已存在：目录算成功（但不创建），文件算失败
        if (a & FILE_ATTRIBUTE_DIRECTORY) { ec.clear(); return false; }
        ec = std::error_code((int)ERROR_ALREADY_EXISTS, std::system_category());
        return false;
    }
    path parent = p.parent_path();
    if (!parent.empty() && !is_directory(parent)) {
        if (!create_directories(parent, ec)) return false;
    }
    if (CreateDirectoryW(p.c_str(), nullptr)) { ec.clear(); return true; }
    DWORD e = GetLastError();
    if (e == ERROR_ALREADY_EXISTS) { ec.clear(); return false; }
    ec = std::error_code((int)e, std::system_category());
    return false;
}
inline bool create_directories(const path& p) { std::error_code ec; return create_directories(p, ec); }

// ---------------------------------------------------------------- 删除
inline bool remove_one(const path& p, std::error_code& ec) {
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) { ec = fscompat_detail::LastErr(); return false; }
    if (a & FILE_ATTRIBUTE_DIRECTORY) {
        if (RemoveDirectoryW(p.c_str())) { ec.clear(); return true; }
        ec = fscompat_detail::LastErr();
        return false;
    }
    if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    if (DeleteFileW(p.c_str())) { ec.clear(); return true; }
    ec = fscompat_detail::LastErr();
    return false;
}

inline bool remove(const path& p, std::error_code& ec) { return remove_one(p, ec); }
inline bool remove(const path& p) { std::error_code ec; return remove_one(p, ec); }

inline bool remove_all_impl(const path& p, std::error_code& ec, uint64_t& n);

inline uint64_t remove_all(const path& p, std::error_code& ec) {
    uint64_t n = 0;
    std::error_code e2;
    if (!exists(p, e2)) { ec.clear(); return 0; }   // 不存在：不算错误
    remove_all_impl(p, ec, n);
    return n;
}
inline uint64_t remove_all(const path& p) { std::error_code ec; return remove_all(p, ec); }

inline bool remove_all_impl(const path& p, std::error_code& ec, uint64_t& n) {
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) { ec.clear(); return true; }
    if (a & FILE_ATTRIBUTE_DIRECTORY) {
        WIN32_FIND_DATAW fd;
        std::wstring pat = p.wstring();
        if (pat.empty()) { ec.clear(); return true; }
        if (!fscompat_detail::IsSep(pat[pat.size() - 1])) pat += L'\\';
        pat += L'*';
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.cFileName[0] == L'.' &&
                    (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) continue;
                std::error_code e2;
                remove_all_impl(p / fd.cFileName, e2, n);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
        if (RemoveDirectoryW(p.c_str())) { ec.clear(); n++; return true; }
        ec = fscompat_detail::LastErr();
        return false;
    }
    if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    if (DeleteFileW(p.c_str())) { ec.clear(); n++; return true; }
    ec = fscompat_detail::LastErr();
    return false;
}

// ---------------------------------------------------------------- 重命名 / 复制
inline void rename(const path& from, const path& to, std::error_code& ec) {
    // 与 std::filesystem::rename 一致：跨卷会失败（交给调用方降级为复制+删除）
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) { ec.clear(); return; }
    ec = fscompat_detail::LastErr();
}
inline void rename(const path& from, const path& to) { std::error_code ec; rename(from, to, ec); }

struct copy_options {
    enum kind {
        none                = 0,
        skip_existing       = 1,
        overwrite_existing  = 2,
        update_existing     = 4,
        recursive           = 8,
        directories_only    = 16,
        create_symlinks     = 32
    };
    unsigned v;
    copy_options(kind k = none) : v((unsigned)k) {}
    explicit copy_options(unsigned u) : v(u) {}
    bool has(kind k) const { return (v & (unsigned)k) != 0; }
};
inline copy_options operator|(copy_options::kind a, copy_options::kind b) { return copy_options((unsigned)a | (unsigned)b); }
inline copy_options operator|(copy_options a, copy_options b) { return copy_options(a.v | b.v); }
inline copy_options operator&(copy_options a, copy_options b) { return copy_options(a.v & b.v); }

inline void copy(const path& from, const path& to, copy_options opt, std::error_code& ec);

inline bool copy_file_impl(const path& from, const path& to, copy_options opt, std::error_code& ec) {
    path parent = to.parent_path();
    if (!parent.empty() && !is_directory(parent)) {
        std::error_code e2;
        create_directories(parent, e2);
    }
    BOOL failIfExists = opt.has(copy_options::overwrite_existing) || opt.has(copy_options::update_existing)
                            ? FALSE : TRUE;
    if (CopyFileW(from.c_str(), to.c_str(), failIfExists)) { ec.clear(); return true; }
    DWORD e = GetLastError();
    if (e == ERROR_FILE_EXISTS && opt.has(copy_options::skip_existing)) { ec.clear(); return true; }
    ec = std::error_code((int)e, std::system_category());
    return false;
}

inline bool copy_dir_impl(const path& from, const path& to, copy_options opt, std::error_code& ec) {
    std::error_code e2;
    if (!is_directory(to)) create_directories(to, e2);
    if (!is_directory(to)) { ec = fscompat_detail::LastErr(); return false; }
    WIN32_FIND_DATAW fd;
    std::wstring pat = from.wstring();
    if (!fscompat_detail::IsSep(pat[pat.size() - 1])) pat += L'\\';
    pat += L'*';
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_NO_MORE_FILES) { ec.clear(); return true; }
        ec = std::error_code((int)e, std::system_category());
        return false;
    }
    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) continue;
        std::error_code e3;
        copy(from / fd.cFileName, to / fd.cFileName, opt, e3);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    ec.clear();
    return true;
}

inline void copy(const path& from, const path& to, copy_options opt, std::error_code& ec) {
    std::error_code e2;
    bool isDir = is_directory(from, e2);
    if (!isDir && e2) { ec = e2; return; }
    if (isDir) {
        if (!opt.has(copy_options::recursive)) {
            ec = std::error_code((int)ERROR_INVALID_FUNCTION, std::system_category());
            return;
        }
        copy_dir_impl(from, to, opt, ec);
    } else {
        copy_file_impl(from, to, opt, ec);
    }
}
inline void copy(const path& from, const path& to, copy_options opt) { std::error_code ec; copy(from, to, opt, ec); }

// ---------------------------------------------------------------- 目录项 / 迭代器
class directory_entry {
public:
    directory_entry() : dir_(false) {}
    directory_entry(const fs::path& p, bool isDir) : p_(p), dir_(isDir) {}
    explicit directory_entry(const fs::path& p) : p_(p) { refresh(); }

    const fs::path& path() const { return p_; }
    bool is_directory() const { return dir_; }
    bool is_directory(std::error_code& ec) const { ec.clear(); return dir_; }
    bool is_regular_file() const { return !dir_; }
    bool is_regular_file(std::error_code& ec) const { ec.clear(); return !dir_; }
    bool exists() const { return fs::exists(p_); }

    void refresh() {
        DWORD a = GetFileAttributesW(p_.c_str());
        dir_ = (a != INVALID_FILE_ATTRIBUTES) && ((a & FILE_ATTRIBUTE_DIRECTORY) != 0);
    }

private:
    fs::path p_;
    bool dir_;
};

// 列出单层目录；失败时（除“空目录/不存在”外）写入 ec
inline bool list_dir(const path& p, std::vector<directory_entry>& out, std::error_code& ec) {
    std::wstring pat = p.wstring();
    if (pat.empty()) { ec.clear(); return true; }
    if (!fscompat_detail::IsSep(pat[pat.size() - 1])) pat += L'\\';
    pat += L'*';
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_NO_MORE_FILES || e == ERROR_PATH_NOT_FOUND) {
            ec.clear();
            return true;             // 空目录：无条目，不算错误
        }
        ec = std::error_code((int)e, std::system_category());
        return false;
    }
    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) continue;
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out.push_back(directory_entry(p / fd.cFileName, isDir));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    ec.clear();
    return true;
}

class directory_iterator {
public:
    directory_iterator() : i_(0) {}
    directory_iterator(const path& p, std::error_code& ec) : i_(0) { list_dir(p, v_, ec); }
    explicit directory_iterator(const path& p) : i_(0) { std::error_code e; list_dir(p, v_, e); }

    const directory_entry& operator*() const { static directory_entry empty; return (i_ < v_.size()) ? v_[i_] : empty; }
    const directory_entry* operator->() const { return &operator*(); }
    directory_iterator& operator++() { if (i_ < v_.size()) i_++; return *this; }
    directory_iterator operator++(int) { directory_iterator t = *this; ++(*this); return t; }
    void increment(std::error_code& ec) { ec.clear(); ++(*this); }

    bool at_end() const { return i_ >= v_.size(); }
    bool operator==(const directory_iterator& o) const {
        // 注意：不能简单比较 i_ 与 size —— 末尾迭代器 (i_==size) 与默认构造的
        // end (i_==0,size==0) 数值不同但语义相同，否则遍历会变成死循环。
        bool a = at_end(), b = o.at_end();
        if (a || b) return a && b;
        return i_ == o.i_;
    }
    bool operator!=(const directory_iterator& o) const { return !(*this == o); }

private:
    std::vector<directory_entry> v_;
    size_t i_;
};

class recursive_directory_iterator {
public:
    recursive_directory_iterator() : i_(0) {}
    recursive_directory_iterator(const path& p, std::error_code& ec) : i_(0) { collect(p, ec); }
    explicit recursive_directory_iterator(const path& p) : i_(0) { std::error_code e; collect(p, e); }

    const directory_entry& operator*() const { static directory_entry empty; return (i_ < v_.size()) ? v_[i_] : empty; }
    const directory_entry* operator->() const { return &operator*(); }
    recursive_directory_iterator& operator++() { if (i_ < v_.size()) i_++; return *this; }
    recursive_directory_iterator operator++(int) { recursive_directory_iterator t = *this; ++(*this); return t; }
    void increment(std::error_code& ec) { ec.clear(); ++(*this); }

    bool at_end() const { return i_ >= v_.size(); }
    bool operator==(const recursive_directory_iterator& o) const {
        bool a = at_end(), b = o.at_end();
        if (a || b) return a && b;
        return i_ == o.i_;
    }
    bool operator!=(const recursive_directory_iterator& o) const { return !(*this == o); }

private:
    void collect(const path& p, std::error_code& ec) {
        std::vector<directory_entry> cur;
        if (!list_dir(p, cur, ec)) return;
        for (size_t k = 0; k < cur.size(); k++) {
            v_.push_back(cur[k]);
            if (!cur[k].is_directory()) continue;
            DWORD a = GetFileAttributesW(cur[k].path().c_str());
            if (a == INVALID_FILE_ATTRIBUTES) continue;
            if (a & FILE_ATTRIBUTE_REPARSE_POINT) continue;   // 不跟随符号链接/挂载点
            std::error_code e2;
            collect(cur[k].path(), e2);
        }
    }
    std::vector<directory_entry> v_;
    size_t i_;
};

} // namespace fs
