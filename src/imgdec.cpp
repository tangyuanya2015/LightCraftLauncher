#include "imgdec.h"
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <gdiplus.h>
#include <vector>
#include <algorithm>

// ---------------------------------------------------------------- 小工具
template<class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ---------------------------------------------------------------- WIC 路径
// 每个工作线程独立初始化 COM 与 WIC 工厂：COM 的初始化是线程级的，
// 不能在加载线程里用主线程那个（那才是真正的“解析错误/崩溃”高发区）。
struct WicCtx {
    bool inited = false;
    IWICImagingFactory* fac = nullptr;
    ~WicCtx() {
        SafeRelease(fac);
        if (inited) CoUninitialize();
    }
};

static WicCtx& Ctx() {
    static thread_local WicCtx c;   // 线程级，退出时自动释放
    return c;
}

static bool WicReady() {
    WicCtx& c = Ctx();
    if (c.fac) return true;
    if (c.inited) return false;                    // 已试过且失败，不再反复重试
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (hr == RPC_E_CHANGED_MODE) hr = S_OK;       // 本线程已被初始化成别的模式，直接用
    c.inited = SUCCEEDED(hr);
    if (!c.inited) return false;
    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&c.fac));
    if (FAILED(hr) || !c.fac) { SafeRelease(c.fac); return false; }
    return true;
}

// 把一段内存包装成 IStream（WIC 只吃 IStream，不吃裸指针）
static IStream* MemStream(const uint8_t* d, size_t n) {
    if (!d || !n) return nullptr;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!h) return nullptr;
    void* p = GlobalLock(h);
    if (!p) { GlobalFree(h); return nullptr; }
    memcpy(p, d, n);
    GlobalUnlock(h);
    IStream* st = nullptr;
    if (CreateStreamOnHGlobal(h, TRUE, &st) != S_OK || !st) {   // TRUE: Release 时自动释放 h
        if (st) st->Release();
        GlobalFree(h);
        return nullptr;
    }
    return st;
}

// 解码到 32bppBGRA（与 GDI+ 的 PixelFormat32bppARGB 内存布局一致，可直接 memcpy）
static bool WicToBgra(const uint8_t* d, size_t n, int maxSide,
    std::vector<uint8_t>& out, UINT& ow, UINT& oh) {
    if (!WicReady()) return false;
    WicCtx& c = Ctx();

    IStream* st = MemStream(d, n);
    if (!st) return false;

    IWICBitmapDecoder* dec = nullptr;
    HRESULT hr = c.fac->CreateDecoderFromStream(st, nullptr,
        WICDecodeMetadataCacheOnLoad, &dec);
    st->Release();
    if (FAILED(hr) || !dec) { SafeRelease(dec); return false; }

    IWICBitmapFrameDecode* fr = nullptr;
    hr = dec->GetFrame(0, &fr);
    SafeRelease(dec);
    if (FAILED(hr) || !fr) return false;

    UINT w = 0, h = 0;
    fr->GetSize(&w, &h);
    if (w == 0 || h == 0 || w > 16384 || h > 16384) { fr->Release(); return false; }

    IWICBitmapSource* src = fr;      // 待转换的源（可能等于 frame，也可能是缩放后的）

    // 缩放到上限，避免缓存原始大图（封面区只有 48~64px）
    IWICBitmapScaler* sc = nullptr;
    if (maxSide > 0 && (int)(std::max)(w, h) > maxSide) {
        double k = (double)maxSide / (double)(std::max)(w, h);
        UINT nw = (std::max)((UINT)1, (UINT)(w * k + 0.5));
        UINT nh = (std::max)((UINT)1, (UINT)(h * k + 0.5));
        // 注意：Win8 才引入 HighQualityCubic，老 MinGW 头文件里没有这个枚举，
        // 用 Fant（等价的高质量重采样）保证 Win7 也能编译和运行。
        if (SUCCEEDED(c.fac->CreateBitmapScaler(&sc)) && sc &&
            SUCCEEDED(sc->Initialize(fr, nw, nh, WICBitmapInterpolationModeFant))) {
            src = sc; w = nw; h = nh;
        }
        else { SafeRelease(sc); }
    }

    // 统一转成 32bppBGRA
    IWICFormatConverter* cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(c.fac->CreateFormatConverter(&cv)) && cv &&
        SUCCEEDED(cv->Initialize(src, GUID_WICPixelFormat32bppBGRA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        UINT stride = w * 4;
        out.assign((size_t)stride * h, 0);
        hr = cv->CopyPixels(nullptr, stride, (UINT)out.size(), out.data());
        ok = SUCCEEDED(hr);
        if (ok) { ow = w; oh = h; }
    }
    SafeRelease(cv);
    SafeRelease(sc);
    fr->Release();
    return ok;
}

// ---------------------------------------------------------------- GDI+ 回退
static std::shared_ptr<Gdiplus::Bitmap> FromBytesGdiplus(const uint8_t* d, size_t n) {
    if (!d || !n) return nullptr;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!h) return nullptr;
    void* p = GlobalLock(h);
    if (!p) { GlobalFree(h); return nullptr; }
    memcpy(p, d, n);
    GlobalUnlock(h);
    IStream* st = nullptr;
    if (CreateStreamOnHGlobal(h, TRUE, &st) != S_OK) { GlobalFree(h); return nullptr; }
    Gdiplus::Bitmap* b = Gdiplus::Bitmap::FromStream(st, FALSE);
    st->Release();
    if (!b || b->GetLastStatus() != Gdiplus::Ok) { delete b; return nullptr; }
    return std::shared_ptr<Gdiplus::Bitmap>(b);
}

static std::shared_ptr<Gdiplus::Bitmap> ShrinkTo(Gdiplus::Bitmap* b, int maxSide) {
    if (!b || maxSide <= 0) return std::shared_ptr<Gdiplus::Bitmap>(b,
        [](Gdiplus::Bitmap*) {});   // 空删除器：调用方自己持有
    UINT w = b->GetWidth(), h = b->GetHeight();
    if (w == 0 || h == 0) return nullptr;
    UINT m = (std::max)(w, h);
    if ((int)m <= maxSide) return std::shared_ptr<Gdiplus::Bitmap>(b, [](Gdiplus::Bitmap*) {});
    UINT nw = (std::max)((UINT)1, (UINT)((double)w * maxSide / m));
    UINT nh = (std::max)((UINT)1, (UINT)((double)h * maxSide / m));
    Gdiplus::Bitmap* small = new Gdiplus::Bitmap(nw, nh, PixelFormat32bppARGB);
    Gdiplus::Graphics gg(small);
    gg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    gg.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    gg.DrawImage(b, 0, 0, nw, nh);
    if (small->GetLastStatus() != Gdiplus::Ok) { delete small; return nullptr; }
    return std::shared_ptr<Gdiplus::Bitmap>(small);
}

// ---------------------------------------------------------------- 对外接口
std::shared_ptr<Gdiplus::Bitmap> DecodeImageBytes(const uint8_t* data, size_t size, int maxSide) {
    if (!data || size < 8) return nullptr;

    // 1) WIC（WebP / PNG / JPEG / GIF / BMP / ICO / TIFF / HEIF…）
    {
        std::vector<uint8_t> bgra;
        UINT w = 0, h = 0;
        if (WicToBgra(data, size, maxSide, bgra, w, h) && w && h) {
            Gdiplus::Bitmap* bm = new Gdiplus::Bitmap((INT)w, (INT)h, PixelFormat32bppARGB);
            if (bm->GetLastStatus() != Gdiplus::Ok) { delete bm; return nullptr; }
            Gdiplus::BitmapData bd;
            Gdiplus::Rect rc(0, 0, (INT)w, (INT)h);
            bool copied = false;
            if (bm->LockBits(&rc, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
                // 逐行拷贝：源是紧凑的 w*4，目标 stride 可能带填充
                for (UINT y = 0; y < h; y++)
                    memcpy((uint8_t*)bd.Scan0 + (size_t)y * bd.Stride,
                        bgra.data() + (size_t)y * w * 4, (size_t)w * 4);
                bm->UnlockBits(&bd);
                copied = true;
            }
            if (!copied) { delete bm; return nullptr; }
            return std::shared_ptr<Gdiplus::Bitmap>(bm);
        }
    }

    // 2) 回退 GDI+（老系统没有对应 WIC 解码器时）
    std::shared_ptr<Gdiplus::Bitmap> raw = FromBytesGdiplus(data, size);
    if (!raw) return nullptr;
    if (maxSide > 0) return ShrinkTo(raw.get(), maxSide);
    return raw;
}

void ImageDecodeShutdown() {
    WicCtx& c = Ctx();
    SafeRelease(c.fac);
    if (c.inited) { CoUninitialize(); c.inited = false; }
}
