#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <iostream>
#include <set>

namespace es {

enum class ESTag : int64_t {
    Int64 = 0, Double = 1, String = 2, Object = 3, Bool = 4, Null = 5
};

struct ESValue {
    int64_t tag;
    union {
        int64_t i64;
        double f64;
        const char* str;
        int64_t objId;
        bool b;
    } data;

    static ESValue ofInt(int64_t v)         { ESValue r; r.tag = 0; r.data.i64 = v; return r; }
    static ESValue ofDouble(double v)       { ESValue r; r.tag = 1; r.data.f64 = v; return r; }
    static ESValue ofString(const char* v)  { ESValue r; r.tag = 2; r.data.str = v; return r; }
    static ESValue ofObject(int64_t id)     { ESValue r; r.tag = 3; r.data.objId = id; return r; }
    static ESValue ofBool(bool v)           { ESValue r; r.tag = 4; r.data.b = v; return r; }
    static ESValue nullval()                { ESValue r; r.tag = 5; r.data.i64 = 0; return r; }
};

} // namespace es

// All runtime functions use explicit pointers to avoid ABI issues

extern "C" {

void es_init_string_pool();
const char* es_intern_string(const char* s);

// Arithmetic: write result to *ret
void es_add(es::ESValue* ret, const es::ESValue* a, const es::ESValue* b);
void es_sub(es::ESValue* ret, const es::ESValue* a, const es::ESValue* b);
void es_mul(es::ESValue* ret, const es::ESValue* a, const es::ESValue* b);
void es_div(es::ESValue* ret, const es::ESValue* a, const es::ESValue* b);
void es_mod(es::ESValue* ret, const es::ESValue* a, const es::ESValue* b);

// Comparison
int64_t es_cmp(const es::ESValue* a, const es::ESValue* b);
bool es_to_bool(const es::ESValue* v);
void es_log_not(es::ESValue* ret, const es::ESValue* v);

// Print
void es_print(const es::ESValue* v);
void es_println(const es::ESValue* v);

// Object/Array
void es_init_object_heap();
int64_t es_new_object();
int64_t es_new_array(int32_t numElems, const es::ESValue* elems);
void es_field_load(es::ESValue* ret, int64_t objId, const char* fieldName);
void es_field_store(int64_t objId, const char* fieldName, const es::ESValue* val);
void es_array_load(es::ESValue* ret, int64_t arrId, int64_t idx);
void es_array_store(int64_t arrId, int64_t idx, const es::ESValue* val);
int64_t es_array_len(int64_t arrId);

void es_register_class(const char* className, int32_t numFields, const char** fieldNames);

// Grammar matching
void es_match_grammar(es::ESValue* ret, const char* grammarName, const char* input);

} // extern "C"
