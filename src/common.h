#pragma once
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <cstdlib>
#include <cwchar>
#include <shlwapi.h>
#include <commdlg.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <functional>
#include <memory>
#include <mutex>
#include <atomic>
#include <thread>
#include <condition_variable>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>
#include <cstdint>
#include <cstdio>
#include <cstdarg>

// ---- 文件系统层：优先用标准库 <filesystem>；老编译器（如 Dev-C++ 自带的
//      TDM-GCC 4.9）没有该头文件，退回到自带兼容实现 fscompat.h。
#if defined(_MSC_VER) && !defined(__clang__)
#  if (defined(_MSVC_LANG) && _MSVC_LANG >= 201703L) || _MSC_VER >= 1914
#    define LC_HAVE_STD_FILESYSTEM 1
#  endif
#elif defined(__cplusplus) && __cplusplus >= 201703L && defined(__has_include)
#  if __has_include(<filesystem>)
#    define LC_HAVE_STD_FILESYSTEM 1
#  endif
#endif

#ifdef LC_HAVE_STD_FILESYSTEM
#  include <filesystem>
namespace fs = std::filesystem;
#else
#  include "fscompat.h"
#endif

// ---------------- 编码与文本 ----------------
std::wstring U8ToW(const std::string& s);
std::string WToU8(const std::wstring& s);

std::string Format(const char* fmt, ...);
std::wstring FormatW(const wchar_t* fmt, ...);

std::vector<std::string> Split(const std::string& s, char sep);
std::string Join(const std::vector<std::string>& v, const std::string& sep);
std::string Trim(const std::string& s);
std::string ToLower(std::string s);
bool StartsWith(const std::string& s, const std::string& p);
bool EndsWith(const std::string& s, const std::string& p);
void ReplaceAll(std::string& s, const std::string& from, const std::string& to);
std::string UrlEncode(const std::string& s);
std::string UrlDecode(const std::string& s);
std::string NumSep(long long n);
std::string SizeStr(uint64_t bytes);
std::string Utf8Trunc(const std::string& s, size_t maxChars);
int Utf8Len(const std::string& s);

// ---------------- 文件 ----------------
bool FileExists(const fs::path& p);
bool DirExists(const fs::path& p);
bool MakeDirs(const fs::path& p);
bool WriteBytes(const fs::path& p, const void* data, size_t len);
bool WriteBytes(const fs::path& p, const std::string& d);
bool ReadBytes(const fs::path& p, std::vector<uint8_t>& out);
bool WriteText(const fs::path& p, const std::string& txt);
bool ReadText(const fs::path& p, std::string& out);
bool RemovePath(const fs::path& p);
uint64_t FileSize(const fs::path& p);

fs::path ExeDir();
fs::path RoamingDir();
// 从 javaw.exe 路径推断 Java 版本：读 <java_home>/release 里的 JAVA_VERSION，
// 返回形如 "Java 25.0.1" 的短标签（读不到则给个中性提示）。5 秒缓存。
std::wstring JavaRuntimeLabel(const std::string& javawPath);
fs::path GameDirDefault();

void OpenInExplorer(const fs::path& p);
std::string BrowseFolder(HWND hwnd, const std::wstring& title, const fs::path& init);
std::string BrowseFile(HWND hwnd, const wchar_t* filter, const fs::path& init);

uint64_t TotalPhysicalMemoryMB();
uint32_t Crc32(const uint8_t* data, size_t len);
void SleepMs(int ms);

// 后台线程：提交即忘
void RunAsync(std::function<void()> fn);

// 进程正在退出：后台线程据此尽早收手，不要再碰 GDI+ / 窗口等已释放的资源
void SetAppQuitting();
bool AppQuitting();

// ---------------- 并行 for ----------------
void ParallelFor(size_t n, size_t maxThreads, const std::function<void(size_t)>& fn);
