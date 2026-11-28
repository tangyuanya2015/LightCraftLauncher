#include "zip.h"
#include <cstring>

// ------------------------------------------------------------------
// DEFLATE 解码（zlib "puff" 算法实现）
// ------------------------------------------------------------------
namespace {

    struct BitReader {
        const uint8_t* p = nullptr; size_t len = 0, pos = 0;
        uint32_t bitbuf = 0; int bitcnt = 0;
        int Bit() {
            if (bitcnt == 0) {
                bitbuf = (pos < len) ? p[pos++] : 0;
                bitcnt = 8;
            }
            int v = (int)(bitbuf & 1);
            bitbuf >>= 1; bitcnt--;
            return v;
        }
        uint32_t Bits(int n) {
            uint32_t v = 0;
            for (int i = 0; i < n; i++) v |= (uint32_t)Bit() << i;
            return v;
        }
        void Align() { bitbuf = 0; bitcnt = 0; }
    };

    const int MAXBITS = 15;
    const int MAXLCODES = 286, MAXDCODES = 30, MAXCODES = 316, FIXLCODES = 288;

    struct Huffman {
        int counts[MAXBITS + 1] = { 0 };
        int symbols[MAXCODES] = { 0 };
        int Decode(BitReader& br) {
            int code = 0, first = 0, index = 0;
            for (int len = 1; len <= MAXBITS; len++) {
                code |= br.Bit();
                int count = counts[len];
                if (code - first < count) return symbols[index + (code - first)];
                index += count;
                first = (first + count) << 1;
                code <<= 1;
            }
            return -1;
        }
    };

    // 按规范 Huffman 顺序填符号表并检查订阅情况。
    // 注意：长度 0 表示"未使用的符号"，不能参与订阅检查（旧实现从 len=0 起扣，
    // 遇到任何带未用符号的动态 Huffman 表都会误报 over-subscribed）。
    // 返回 <0 = 过度订阅（错误），>=0 = 可用（0 完整，>0 不完整）。
    int Construct(Huffman& h, const int* lengths, int n, std::string* err) {
        for (int i = 0; i <= MAXBITS; i++) h.counts[i] = 0;
        for (int i = 0; i < n; i++) {
            int l = lengths[i];
            if (l < 0 || l > MAXBITS) { if (err) *err = "bad code length"; return -1; }
            h.counts[l]++;
        }
        int symbol = 0;
        for (int len = 1; len <= MAXBITS; len++) {
            for (int i = 0; i < n; i++)
                if (lengths[i] == len) h.symbols[symbol++] = i;
        }
        if (h.counts[0] == n) return -2;   // 一个码都没有，无法解码
        int left = 1;
        for (int len = 1; len <= MAXBITS; len++) {
            left <<= 1;
            left -= h.counts[len];
            if (left < 0) { if (err) *err = "over-subscribed"; return left; }
        }
        return left; // 0 = 完整, >0 = 不完整（部分合法流允许）
    }

    const int lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
                            67,83,99,115,131,163,195,227,258 };
    const int lext[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    const int dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
                            1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    const int dext[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    const int order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };

    int Codes(BitReader& br, Huffman& lencode, Huffman& distcode, std::vector<uint8_t>& out, std::string* err) {
        for (;;) {
            int sym = lencode.Decode(br);
            if (sym < 0) { if (err) *err = "bad symbol"; return 1; }
            if (sym < 256) {
                out.push_back((uint8_t)sym);
            } else if (sym == 256) {
                return 0;
            } else {
                sym -= 257;
                if (sym >= 29) { if (err) *err = "bad length"; return 2; }
                int len = lbase[sym] + (int)br.Bits(lext[sym]);
                int dsym = distcode.Decode(br);
                if (dsym < 0) { if (err) *err = "bad dist"; return 3; }
                int dist = dbase[dsym] + (int)br.Bits(dext[dsym]);
                if ((size_t)dist > out.size()) { if (err) *err = "dist too far"; return 4; }
                size_t from = out.size() - dist;
                for (int i = 0; i < len; i++) out.push_back(out[from + i]);
            }
        }
    }

    int Stored(BitReader& br, std::vector<uint8_t>& out, std::string* err) {
        br.Align();
        unsigned len = br.Bits(16);
        unsigned nlen = br.Bits(16);
        if (len != (~nlen & 0xFFFF)) { if (err) *err = "stored len mismatch"; return 1; }
        if (br.pos + len > br.len) { if (err) *err = "stored truncated"; return 2; }
        out.insert(out.end(), br.p + br.pos, br.p + br.pos + len);
        br.pos += len;
        br.bitbuf = 0; br.bitcnt = 0;
        return 0;
    }

    int Fixed(BitReader& br, std::vector<uint8_t>& out, std::string* err) {
        int lengths[FIXLCODES] = { 0 };
        for (int i = 0; i < 144; i++) lengths[i] = 8;
        for (int i = 144; i < 256; i++) lengths[i] = 9;
        for (int i = 256; i < 280; i++) lengths[i] = 7;
        for (int i = 280; i < 288; i++) lengths[i] = 8;
        Huffman lencode, distcode;
        Construct(lencode, lengths, FIXLCODES, err);
        int dlen[MAXDCODES];
        for (int i = 0; i < MAXDCODES; i++) dlen[i] = 5;
        Construct(distcode, dlen, MAXDCODES, err);
        return Codes(br, lencode, distcode, out, err);
    }

    int Dynamic(BitReader& br, std::vector<uint8_t>& out, std::string* err) {
        int nlen, ndist, ncode;
        int lengths[MAXCODES];
        Huffman lencode, distcode;
        nlen = (int)br.Bits(5) + 257;
        ndist = (int)br.Bits(5) + 1;
        ncode = (int)br.Bits(4) + 4;
        if (nlen > MAXLCODES || ndist > MAXDCODES) { if (err) *err = "too many codes"; return 1; }
        for (int i = 0; i < ncode; i++) lengths[order[i]] = (int)br.Bits(3);
        for (int i = ncode; i < 19; i++) lengths[order[i]] = 0;
        Huffman clen;
        if (Construct(clen, lengths, 19, err) < 0) { if (err && err->empty()) *err = "clen invalid"; return 2; }
        int index = 0;
        while (index < nlen + ndist) {
            int sym = clen.Decode(br);
            if (sym < 0) { if (err) *err = "bad clen symbol"; return 3; }
            if (sym < 16) {
                lengths[index++] = sym;
            } else {
                int len = 0;
                if (sym == 16) {
                    if (index == 0) { if (err) *err = "no previous"; return 4; }
                    len = lengths[index - 1];
                    sym = (int)br.Bits(2) + 3;
                } else if (sym == 17) {
                    sym = (int)br.Bits(3) + 3;
                } else {
                    sym = (int)br.Bits(7) + 11;
                }
                if (index + sym > nlen + ndist) { if (err) *err = "too many lengths"; return 5; }
                for (int i = 0; i < sym; i++) lengths[index++] = len;
            }
        }
        if (lengths[256] == 0) { if (err) *err = "no EOB"; return 6; }
        if (Construct(lencode, lengths, nlen, err) < 0) { if (err && err->empty()) *err = "lencode invalid"; return 7; }
        if (Construct(distcode, lengths + nlen, ndist, err) < 0) { if (err && err->empty()) *err = "distcode invalid"; return 8; }
        return Codes(br, lencode, distcode, out, err);
    }
}

bool InflateRaw(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, std::string* err) {
    out.clear();
    if (!src || srcLen == 0) return true;
    out.reserve((std::min)((size_t)1 << 20, srcLen * 4));
    BitReader br;
    br.p = src; br.len = srcLen;
    int last = 0;
    while (!last) {
        last = br.Bit();
        int type = (int)br.Bits(2);
        int rc;
        switch (type) {
        case 0: rc = Stored(br, out, err); break;
        case 1: rc = Fixed(br, out, err); break;
        case 2: rc = Dynamic(br, out, err); break;
        default: if (err) *err = "bad block type"; return false;
        }
        if (rc) return false;
    }
    return true;
}

bool InflateZlib(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, std::string* err) {
    if (srcLen < 2) return false;
    return InflateRaw(src + 2, srcLen - 2, out, err);
}

// ------------------------------------------------------------------
// ZIP 读取
// ------------------------------------------------------------------
ZipReader::~ZipReader() { Close(); }

void ZipReader::Close() {
    if (f_) { fclose(f_); f_ = nullptr; }
    entries_.clear();
}

static uint16_t Rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t Rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t Rd64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

bool ZipReader::Open(const fs::path& p, std::string* err) {
    Close();
    f_ = _wfopen(p.c_str(), L"rb");
    if (!f_) { if (err) *err = "cannot open"; return false; }
    _fseeki64(f_, 0, SEEK_END);
    int64_t size = _ftelli64(f_);
    if (size < 22) { if (err) *err = "file too small"; return false; }

    size_t tailLen = (size_t)((std::min)((int64_t)66000, size));
    std::vector<uint8_t> tail(tailLen);
    _fseeki64(f_, size - (int64_t)tailLen, SEEK_SET);
    if (fread(tail.data(), 1, tailLen, f_) != tailLen) { if (err) *err = "read error"; return false; }

    int64_t eocd = -1;
    for (int64_t i = (int64_t)tailLen - 22; i >= 0; i--) {
        if (Rd32(tail.data() + i) == 0x06054b50) { eocd = size - (int64_t)tailLen + i; break; }
    }
    if (eocd < 0) { if (err) *err = "not a zip (no EOCD)"; return false; }

    const uint8_t* ec = tail.data() + (eocd - (size - (int64_t)tailLen));
    uint64_t count = Rd16(ec + 10);
    uint64_t cdSize = Rd32(ec + 12);
    uint64_t cdOff = Rd32(ec + 16);

    // ZIP64
    if (count == 0xFFFF || cdOff == 0xFFFFFFFF || cdSize == 0xFFFFFFFF) {
        if (eocd >= 20) {
            uint8_t loc[20];
            _fseeki64(f_, eocd - 20, SEEK_SET);
            if (fread(loc, 1, 20, f_) == 20 && Rd32(loc) == 0x07064b50) {
                uint64_t z64off = Rd64(loc + 8);
                uint8_t z64[56];
                _fseeki64(f_, (int64_t)z64off, SEEK_SET);
                if (fread(z64, 1, 56, f_) == 56 && Rd32(z64) == 0x06064b50) {
                    count = Rd64(z64 + 32);
                    cdSize = Rd64(z64 + 40);
                    cdOff = Rd64(z64 + 48);
                }
            }
        }
    }

    if (cdSize == 0 || count == 0 || cdSize > (uint64_t)size) {
        return true; // 空压缩包
    }
    std::vector<uint8_t> cd((size_t)cdSize);
    _fseeki64(f_, (int64_t)cdOff, SEEK_SET);
    if (fread(cd.data(), 1, (size_t)cdSize, f_) != cdSize) { if (err) *err = "cd read error"; return false; }

    size_t pos = 0;
    for (uint64_t i = 0; i < count && pos + 46 <= cd.size(); i++) {
        const uint8_t* e = cd.data() + pos;
        if (Rd32(e) != 0x02014b50) break;
        ZipEntry z;
        z.method = Rd16(e + 10);
        z.crc = Rd32(e + 16);
        z.compSize = Rd32(e + 20);
        z.uncompSize = Rd32(e + 24);
        uint16_t nameLen = Rd16(e + 28);
        uint16_t extraLen = Rd16(e + 30);
        uint16_t cmtLen = Rd16(e + 32);
        uint32_t localOff = Rd32(e + 42);
        if (pos + 46 + nameLen > cd.size()) break;
        z.name.assign((const char*)(e + 46), nameLen);

        // zip64 extra
        const uint8_t* ex = e + 46 + nameLen;
        uint16_t exLeft = extraLen;
        uint64_t lOff = localOff, cSize = z.compSize, uSize = z.uncompSize;
        while (exLeft >= 4) {
            uint16_t hid = Rd16(ex); uint16_t hsz = Rd16(ex + 2);
            if (4 + hsz > exLeft) break;
            if (hid == 0x0001) {
                size_t o = 0; const uint8_t* d = ex + 4;
                if (uSize == 0xFFFFFFFF && o + 8 <= hsz) { uSize = Rd64(d + o); o += 8; }
                if (cSize == 0xFFFFFFFF && o + 8 <= hsz) { cSize = Rd64(d + o); o += 8; }
                if (lOff == 0xFFFFFFFF && o + 8 <= hsz) { lOff = Rd64(d + o); o += 8; }
            }
            ex += 4 + hsz; exLeft = (uint16_t)(exLeft - (4 + hsz));
        }
        z.compSize = cSize; z.uncompSize = uSize;
        z.isDir = !z.name.empty() && (z.name.back() == '/' || z.name.back() == '\\');

        // 定位数据区
        uint8_t lh[30];
        if (lOff + 30 <= (uint64_t)size) {
            _fseeki64(f_, (int64_t)lOff, SEEK_SET);
            if (fread(lh, 1, 30, f_) == 30 && Rd32(lh) == 0x04034b50) {
                uint16_t ln = Rd16(lh + 26), le = Rd16(lh + 28);
                z.dataOffset = lOff + 30 + ln + le;
            }
        }
        if (z.name.size() >= 2 && !z.isDir) entries_.push_back(z);
        pos += 46 + nameLen + extraLen + cmtLen;
    }
    return true;
}

const ZipEntry* ZipReader::Find(const std::string& name) const {
    for (auto& e : entries_) if (e.name == name) return &e;
    return nullptr;
}

bool ZipReader::ReadEntry(const ZipEntry& e, std::vector<uint8_t>& out, std::string* err) const {
    out.clear();
    if (!f_) return false;
    if (e.compSize == 0) return true;
    _fseeki64((FILE*)f_, (int64_t)e.dataOffset, SEEK_SET);
    std::vector<uint8_t> comp((size_t)e.compSize);
    if (fread(comp.data(), 1, comp.size(), f_) != comp.size()) { if (err) *err = "read entry"; return false; }
    if (e.method == 0) {
        out.swap(comp);
    } else if (e.method == 8) {
        if (!InflateRaw(comp.data(), comp.size(), out, err)) return false;
    } else {
        if (err) *err = "unsupported method";
        return false;
    }
    if (out.size() != e.uncompSize && e.uncompSize != 0) {
        // 大小不符仍可用，但不校验 CRC
        return true;
    }
    if (Crc32(out.data(), out.size()) != e.crc && e.crc != 0) {
        if (err) *err = "crc mismatch";
        return false;
    }
    return true;
}

bool ZipReader::ReadEntryBytes(const ZipEntry& e, std::string& out, std::string* err) const {
    std::vector<uint8_t> v;
    if (!ReadEntry(e, v, err)) return false;
    out.assign(v.begin(), v.end());
    return true;
}

bool ExtractZipTo(const fs::path& zipPath, const fs::path& destDir,
    const std::function<void(int)>* prog, std::string* err) {
    ZipReader zr;
    if (!zr.Open(zipPath, err)) return false;
    const auto& es = zr.Entries();
    MakeDirs(destDir);
    size_t i = 0;
    for (auto& e : es) {
        std::string rel = e.name;
        ReplaceAll(rel, "\\", "/");
        if (rel.find("../") != std::string::npos) continue;
        std::vector<std::string> parts = Split(rel, '/');
        fs::path cur = destDir;
        for (size_t k = 0; k + 1 < parts.size(); k++) {
            if (parts[k].empty() || parts[k] == ".") continue;
            cur /= U8ToW(parts[k]);
        }
        if (e.isDir) {
            MakeDirs(cur);
        } else {
            std::vector<uint8_t> data;
            if (parts.back().empty()) continue;
            if (zr.ReadEntry(e, data)) {
                MakeDirs(cur);
                WriteBytes(cur / U8ToW(parts.back()), data.data(), data.size());
            }
        }
        i++;
        if (prog && *prog && (i % 8 == 0 || i == es.size())) (*prog)((int)(i * 100 / (std::max)((size_t)1, es.size())));
    }
    if (prog && *prog) (*prog)(100);
    return true;
}

// ------------------------------------------------------------------
// gzip / tar（陶瓦官方发布包为 .tar.gz）
// ------------------------------------------------------------------

bool GunzipBytes(const std::vector<uint8_t>& src, std::vector<uint8_t>& out, std::string* err) {
    out.clear();
    const size_t n = src.size();
    if (n < 18 || src[0] != 0x1f || src[1] != 0x8b || src[2] != 8) {
        if (err) *err = "不是有效的 gzip 数据";
        return false;
    }
    unsigned char flg = src[3];
    size_t p = 10;
    if (flg & 0x04) { // FEXTRA
        if (p + 2 > n) { if (err) *err = "gzip 头损坏"; return false; }
        size_t xlen = src[p] | ((size_t)src[p + 1] << 8);
        p += 2 + xlen;
        if (p > n) { if (err) *err = "gzip 头损坏"; return false; }
    }
    auto skipZ = [&]() {
        while (p < n && src[p] != 0) p++;
        if (p < n) p++;
    };
    if (flg & 0x08) skipZ(); // FNAME
    if (flg & 0x10) skipZ(); // FCOMMENT
    if (flg & 0x02) p += 2;  // FHCRC
    if (p >= n - 8) { if (err) *err = "gzip 数据不完整"; return false; }
    return InflateRaw(src.data() + p, n - 8 - p, out, err);
}

static uint64_t TarOctal(const char* s, size_t len) {
    // 八进制 ASCII，开头/结尾可能是空格或 NUL
    uint64_t v = 0;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c >= '0' && c <= '7') v = v * 8 + (uint64_t)(c - '0');
        else if (c == 0 || c == ' ') { if (v) break; }
        else break;
    }
    return v;
}

static std::string TarStr(const char* s, size_t max) {
    std::string r;
    for (size_t i = 0; i < max && s[i]; i++) r.push_back(s[i]);
    return r;
}

bool ExtractTarTo(const std::vector<uint8_t>& tar, const fs::path& destDir, std::string* err) {
    if (tar.size() < 1024) { if (err) *err = "tar 数据太短"; return false; }
    MakeDirs(destDir);
    std::string longName;
    size_t p = 0;
    int written = 0;
    while (p + 512 <= tar.size()) {
        const char* h = (const char*)(tar.data() + p);
        bool allZero = true;
        for (int i = 0; i < 512; i++) { if (h[i]) { allZero = false; break; } }
        if (allZero) break; // 两个 512 字节零块表示归档结束

        uint64_t size = TarOctal(h + 124, 12);
        char type = h[156] ? h[156] : '0';
        std::string name = TarStr(h, 100);
        std::string prefix = TarStr(h + 345, 155);
        if (!prefix.empty()) name = prefix + "/" + name;
        size_t dataOff = p + 512;
        if (dataOff + size > tar.size()) { if (err) *err = "tar 数据截断"; return false; }
        const uint8_t* body = tar.data() + dataOff;

        if (type == 'L') { // GNU 长文件名：下一项使用它
            longName.clear();
            for (uint64_t i = 0; i < size && body[i]; i++) longName.push_back((char)body[i]);
        } else if (type == '0' || type == '\0') {
            if (!longName.empty()) { name = longName; longName.clear(); }
            ReplaceAll(name, "\\", "/");
            while (!name.empty() && name[0] == '/') name.erase(name.begin());
            if (name.empty() || name.find("../") != std::string::npos || name == "..") {
                p = dataOff + ((size + 511) / 512) * 512;
                continue;
            }
            std::vector<std::string> parts = Split(name, '/');
            fs::path cur = destDir;
            for (size_t k = 0; k + 1 < parts.size(); k++) {
                if (parts[k].empty() || parts[k] == "." || parts[k] == "..") continue;
                cur /= U8ToW(parts[k]);
            }
            if (!parts.empty() && !parts.back().empty() && parts.back() != "." && parts.back() != "..") {
                MakeDirs(cur);
                WriteBytes(cur / U8ToW(parts.back()), body, (size_t)size);
                written++;
            }
        }
        p = dataOff + ((size + 511) / 512) * 512;
    }
    if (written == 0) { if (err) *err = "tar 中没有可提取的文件"; return false; }
    return true;
}

bool ExtractTarGzTo(const fs::path& gzPath, const fs::path& destDir, std::string* err) {
    std::vector<uint8_t> raw;
    if (!ReadBytes(gzPath, raw)) { if (err) *err = "读取压缩包失败"; return false; }
    std::vector<uint8_t> tar;
    if (!GunzipBytes(raw, tar, err)) return false;
    return ExtractTarTo(tar, destDir, err);
}
