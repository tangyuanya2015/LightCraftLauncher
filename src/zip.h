#pragma once
#include "common.h"

// 纯自研 DEFLATE 解码器（无需 zlib）
bool InflateRaw(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, std::string* err = nullptr);
bool InflateZlib(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, std::string* err = nullptr);

struct ZipEntry {
    std::string name;
    uint16_t method = 0;      // 0 = stored, 8 = deflate
    uint32_t crc = 0;
    uint64_t compSize = 0;
    uint64_t uncompSize = 0;
    uint64_t dataOffset = 0;
    bool isDir = false;
};

class ZipReader {
public:
    ~ZipReader();
    bool Open(const fs::path& p, std::string* err = nullptr);
    const std::vector<ZipEntry>& Entries() const { return entries_; }
    const ZipEntry* Find(const std::string& name) const;
    bool ReadEntry(const ZipEntry& e, std::vector<uint8_t>& out, std::string* err = nullptr) const;
    bool ReadEntryBytes(const ZipEntry& e, std::string& out, std::string* err = nullptr) const;
    void Close();
private:
    FILE* f_ = nullptr;
    std::vector<ZipEntry> entries_;
};

// 解压整个 zip 到目录（cb 传入 0~100 进度）
bool ExtractZipTo(const fs::path& zipPath, const fs::path& destDir,
    const std::function<void(int)>* prog = nullptr, std::string* err = nullptr);

// gzip 单成员解压（标准 gzip 头 + raw DEFLATE + 8 字节尾）
bool GunzipBytes(const std::vector<uint8_t>& src, std::vector<uint8_t>& out, std::string* err = nullptr);

// 从内存中的 tar 归档提取普通文件到 destDir（自动过滤 ../ 等非法路径）
bool ExtractTarTo(const std::vector<uint8_t>& tar, const fs::path& destDir, std::string* err = nullptr);

// 一步完成 .tar.gz → 目录
bool ExtractTarGzTo(const fs::path& gzPath, const fs::path& destDir, std::string* err = nullptr);
