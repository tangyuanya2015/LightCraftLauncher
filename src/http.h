#pragma once
#include "common.h"

struct HttpResponse {
    int status = 0;
    std::string body;
    bool Ok() const { return status >= 200 && status < 300; }
};

// 同步 GET（文本）。失败返回 status=0。已内置 3 次重试。
HttpResponse HttpGet(const std::string& url, int timeoutMs = 25000);

// 下载到内存
bool HttpGetBytes(const std::string& url, std::vector<uint8_t>& out, int timeoutMs = 60000);

// 下载到文件；prog(downloaded, total)；cancel 非空时可中断
bool HttpDownload(const std::string& url, const fs::path& out,
    const std::function<void(uint64_t, uint64_t)>& prog = nullptr,
    const std::atomic<bool>* cancel = nullptr,
    int timeoutMs = 120000);

// 并发下载一组文件（返回失败数量）
int HttpDownloadBatch(const std::vector<std::pair<std::string, fs::path>>& items,
    size_t threads,
    const std::function<void(size_t done, size_t total, const std::string& name)>& prog = nullptr,
    const std::atomic<bool>* cancel = nullptr);

void HttpSetUserAgent(const std::string& ua);

// 程序退出前调用：中断所有进行中的网络读取（后台线程随即退出，不再阻塞收尾流程）
void NetAbort();
