#pragma once
#include <cstdint>
#include <cstddef>
#include <memory>

namespace Gdiplus { class Bitmap; }

// 统一的图片解码入口。
// 优先走 WIC（系统成像组件），支持的格式比 GDI+ 多得多，尤其是 **WebP** ——
// Modrinth 的封面大量是 .webp（例如 .../data/XXX/<hash>_96.webp），
// 而 GDI+ 完全不认识 WebP，以前这些封面会全部解码失败只剩灰块。
// 若系统没装对应解码器（例如 Win7 缺 WebP 扩展），自动回退到 GDI+。
//
// data/size  : 内存中的完整图片字节
// maxSide    : >0 时把长边限制到该尺寸（省内存，封面本来就画得很小）
// 返回       : 成功返回 Bitmap，失败返回 nullptr
std::shared_ptr<Gdiplus::Bitmap> DecodeImageBytes(const uint8_t* data, size_t size, int maxSide = 0);

// 进程退出前调用：释放 WIC 的线程局部资源（必须在 GdiplusShutdown 之前）
void ImageDecodeShutdown();
