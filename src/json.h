#pragma once
#include <string>
#include <vector>
#include <memory>
#include <map>

// 极简 JSON 解析 / 访问器（UTF-8，中文原样保留）
struct Json {
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } type = NUL;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;

    static Json Null() { return Json(); }
    static Json Parse(const std::string& s, std::string* err = nullptr);
    // 序列化为 JSON 字符串（UTF-8 原样保留，中文不转义），pretty=true 带缩进
    static std::string Stringify(const Json& v, bool pretty = false);

    bool IsNull() const { return type == NUL; }
    bool IsObj() const { return type == OBJ; }
    bool IsArr() const { return type == ARR; }
    bool IsStr() const { return type == STR; }

    const Json* Find(const std::string& key) const {
        if (type != OBJ) return nullptr;
        for (auto& kv : obj) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    Json* Find(const std::string& key) {
        if (type != OBJ) return nullptr;
        for (auto& kv : obj) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    bool Has(const std::string& key) const { return Find(key) != nullptr; }
    const Json& Get(const std::string& key) const {
        const Json* f = Find(key);
        static const Json nullv;
        return f ? *f : nullv;
    }
    const Json& At(size_t i) const {
        static const Json nullv;
        return i < arr.size() ? arr[i] : nullv;
    }

    std::string S() const { return type == STR ? str : (type == NUM ? std::to_string((long long)num) : ""); }
    double N() const { return type == NUM ? num : 0.0; }
    long long I() const { return type == NUM ? (long long)num : 0; }
    bool B() const { return type == BOOL ? b : false; }

    std::string S(const std::string& key, const std::string& def = "") const {
        const Json* f = Find(key); return f && f->type == STR ? f->str : def;
    }
    double N(const std::string& key, double def = 0) const {
        const Json* f = Find(key); return f && f->type == NUM ? f->num : def;
    }
    long long I(const std::string& key, long long def = 0) const {
        const Json* f = Find(key); return f && f->type == NUM ? (long long)f->num : def;
    }
    bool B(const std::string& key, bool def = false) const {
        const Json* f = Find(key); return f && f->type == BOOL ? f->b : def;
    }
    // 把数组转成字符串数组
    std::vector<std::string> StrArray() const {
        std::vector<std::string> r;
        if (type == ARR) for (auto& v : arr) r.push_back(v.S());
        return r;
    }
    std::vector<std::string> StrArray(const std::string& key) const { return Get(key).StrArray(); }
};
