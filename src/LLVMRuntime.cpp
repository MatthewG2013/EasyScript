#include "LLVMRuntime.h"
#include "GrammarMatcher.h"
#include <cmath>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include <sstream>
#include <mutex>
#include <locale>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace es;

// Static initializer: set up UTF-8 console before main() in standalone executables
static struct RuntimeInit {
    RuntimeInit() {
#ifdef _WIN32
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCP(CP_UTF8);
#endif
        try {
            std::locale::global(std::locale("en_US.UTF-8"));
        } catch (const std::runtime_error&) {
            try { std::locale::global(std::locale("")); } catch (...) {}
        }
    }
} s_runtimeInit;

static std::set<std::string>* s_stringPool = nullptr;
static std::mutex s_poolMutex;
static std::unordered_map<int64_t, std::unordered_map<std::string, ESValue>>* s_objectHeap = nullptr;
static int64_t s_objCounter = 0;
static std::mutex s_heapMutex;
static std::unordered_map<std::string, std::vector<std::string>>* s_classLayouts = nullptr;

static double toDouble(const ESValue& v) {
    switch (static_cast<ESTag>(v.tag)) {
        case ESTag::Int64:  return static_cast<double>(v.data.i64);
        case ESTag::Double: return v.data.f64;
        case ESTag::Bool:   return v.data.b ? 1.0 : 0.0;
        default:            return 0.0;
    }
}

extern "C" {

void es_init_string_pool() {
    if (!s_stringPool) s_stringPool = new std::set<std::string>();
}

const char* es_intern_string(const char* s) {
    if (!s) return "";
    es_init_string_pool();
    std::lock_guard<std::mutex> lock(s_poolMutex);
    auto it = s_stringPool->find(s);
    if (it != s_stringPool->end()) return it->c_str();
    auto [inserted, _] = s_stringPool->insert(std::string(s));
    return inserted->c_str();
}

// ---- Arithmetic ----

void es_add(ESValue* ret, const ESValue* a, const ESValue* b) {
    if (static_cast<ESTag>(a->tag) == ESTag::String || static_cast<ESTag>(b->tag) == ESTag::String) {
        std::string result;
        if (static_cast<ESTag>(a->tag) == ESTag::String && a->data.str) result += a->data.str;
        else result += std::to_string(static_cast<int64_t>(toDouble(*a)));
        if (static_cast<ESTag>(b->tag) == ESTag::String && b->data.str) result += b->data.str;
        else result += std::to_string(static_cast<int64_t>(toDouble(*b)));
        *ret = ESValue::ofString(es_intern_string(result.c_str()));
        return;
    }
    if (static_cast<ESTag>(a->tag) == ESTag::Double || static_cast<ESTag>(b->tag) == ESTag::Double) {
        *ret = ESValue::ofDouble(toDouble(*a) + toDouble(*b));
        return;
    }
    *ret = ESValue::ofInt(a->data.i64 + b->data.i64);
}

void es_sub(ESValue* ret, const ESValue* a, const ESValue* b) {
    if (static_cast<ESTag>(a->tag) == ESTag::Double || static_cast<ESTag>(b->tag) == ESTag::Double)
        *ret = ESValue::ofDouble(toDouble(*a) - toDouble(*b));
    else
        *ret = ESValue::ofInt(a->data.i64 - b->data.i64);
}

void es_mul(ESValue* ret, const ESValue* a, const ESValue* b) {
    if (static_cast<ESTag>(a->tag) == ESTag::Double || static_cast<ESTag>(b->tag) == ESTag::Double)
        *ret = ESValue::ofDouble(toDouble(*a) * toDouble(*b));
    else
        *ret = ESValue::ofInt(a->data.i64 * b->data.i64);
}

void es_div(ESValue* ret, const ESValue* a, const ESValue* b) {
    if (static_cast<ESTag>(a->tag) == ESTag::Double || static_cast<ESTag>(b->tag) == ESTag::Double) {
        double divisor = toDouble(*b);
        if (divisor == 0.0) { std::cerr << "Division by zero\n"; *ret = ESValue::nullval(); return; }
        *ret = ESValue::ofDouble(toDouble(*a) / divisor);
    } else {
        if (b->data.i64 == 0) { std::cerr << "Division by zero\n"; *ret = ESValue::nullval(); return; }
        *ret = ESValue::ofInt(a->data.i64 / b->data.i64);
    }
}

void es_mod(ESValue* ret, const ESValue* a, const ESValue* b) {
    if (static_cast<ESTag>(a->tag) == ESTag::Double || static_cast<ESTag>(b->tag) == ESTag::Double)
        *ret = ESValue::ofDouble(std::fmod(toDouble(*a), toDouble(*b)));
    else {
        if (b->data.i64 == 0) { std::cerr << "Modulo by zero\n"; *ret = ESValue::nullval(); return; }
        *ret = ESValue::ofInt(a->data.i64 % b->data.i64);
    }
}

// ---- Comparison ----

int64_t es_cmp(const ESValue* a, const ESValue* b) {
    if (static_cast<ESTag>(a->tag) == ESTag::String && static_cast<ESTag>(b->tag) == ESTag::String) {
        int cmp = std::strcmp(a->data.str ? a->data.str : "", b->data.str ? b->data.str : "");
        return (cmp < 0) ? -1 : (cmp > 0 ? 1 : 0);
    }
    double da = toDouble(*a);
    double db = toDouble(*b);
    if (da < db) return -1;
    if (da > db) return 1;
    return 0;
}

bool es_to_bool(const ESValue* v) {
    switch (static_cast<ESTag>(v->tag)) {
        case ESTag::Int64:  return v->data.i64 != 0;
        case ESTag::Double: return v->data.f64 != 0.0;
        case ESTag::String: return v->data.str && v->data.str[0] != '\0';
        case ESTag::Bool:   return v->data.b;
        case ESTag::Object: return v->data.objId != 0;
        case ESTag::Null:   return false;
        default:            return false;
    }
}

void es_log_not(ESValue* ret, const ESValue* v) {
    *ret = ESValue::ofBool(!es_to_bool(v));
}

// ---- Print ----

void es_print(const ESValue* v) {
    switch (static_cast<ESTag>(v->tag)) {
        case ESTag::Int64:  std::cout << v->data.i64; break;
        case ESTag::Double: std::cout << v->data.f64; break;
        case ESTag::String: std::cout << (v->data.str ? v->data.str : ""); break;
        case ESTag::Bool:   std::cout << (v->data.b ? "true" : "false"); break;
        case ESTag::Object: std::cout << "[object:" << v->data.objId << "]"; break;
        case ESTag::Null:   std::cout << "null"; break;
        default:            break;
    }
}

void es_println(const ESValue* v) {
    es_print(v);
    std::cout << "\n";
}

// ---- Object/Array ----

void es_init_object_heap() {
    if (!s_objectHeap) s_objectHeap = new std::unordered_map<int64_t, std::unordered_map<std::string, ESValue>>();
}

int64_t es_new_object() {
    es_init_object_heap();
    std::lock_guard<std::mutex> lock(s_heapMutex);
    int64_t id = ++s_objCounter;
    s_objectHeap->emplace(id, std::unordered_map<std::string, ESValue>());
    return id;
}

int64_t es_new_array(int32_t numElems, const ESValue* elems) {
    es_init_object_heap();
    std::lock_guard<std::mutex> lock(s_heapMutex);
    int64_t id = ++s_objCounter;
    std::unordered_map<std::string, ESValue> fields;
    fields["_len"] = ESValue::ofInt(numElems);
    for (int32_t i = 0; i < numElems; ++i) fields[std::to_string(i)] = elems[i];
    s_objectHeap->emplace(id, std::move(fields));
    return id;
}

void es_field_load(ESValue* ret, int64_t objId, const char* fieldName) {
    es_init_object_heap();
    std::lock_guard<std::mutex> lock(s_heapMutex);
    auto it = s_objectHeap->find(objId);
    if (it == s_objectHeap->end()) { *ret = ESValue::nullval(); return; }
    auto fit = it->second.find(fieldName ? fieldName : "");
    if (fit == it->second.end()) { *ret = ESValue::ofInt(0); return; }
    *ret = fit->second;
}

void es_field_store(int64_t objId, const char* fieldName, const ESValue* val) {
    es_init_object_heap();
    std::lock_guard<std::mutex> lock(s_heapMutex);
    auto it = s_objectHeap->find(objId);
    if (it == s_objectHeap->end()) return;
    it->second[fieldName ? fieldName : ""] = *val;
}

void es_array_load(ESValue* ret, int64_t arrId, int64_t idx) {
    es_field_load(ret, arrId, std::to_string(idx).c_str());
}

void es_array_store(int64_t arrId, int64_t idx, const ESValue* val) {
    es_field_store(arrId, std::to_string(idx).c_str(), val);
}

int64_t es_array_len(int64_t arrId) {
    ESValue lenVal;
    es_field_load(&lenVal, arrId, "_len");
    return (static_cast<ESTag>(lenVal.tag) == ESTag::Int64) ? lenVal.data.i64 : 0;
}

void es_register_class(const char* className, int32_t numFields, const char** fieldNames) {
    if (!s_classLayouts) s_classLayouts = new std::unordered_map<std::string, std::vector<std::string>>();
    std::vector<std::string> fields;
    for (int32_t i = 0; i < numFields; ++i) fields.push_back(fieldNames[i]);
    (*s_classLayouts)[className] = std::move(fields);
}

} // extern "C"
