// Small JSON reader for responses held in memory: navigates a document by
// member names and array indices and unescapes strings, without allocating
// or building a tree. Intended for service answers of a few kilobytes.
#pragma once

#include <cstddef>

namespace json {

class Value {
public:
    Value() = default;
    Value(const char* p, const char* end) : p_(p), end_(end) {}

    bool ok() const { return p_ != nullptr; }
    bool IsObject() const { return p_ && *p_ == '{'; }
    bool IsArray() const { return p_ && *p_ == '['; }
    bool IsString() const { return p_ && *p_ == '"'; }
    bool IsNull() const;

    // Member of an object, element of an array; an invalid Value when absent.
    Value Get(const char* key) const;
    Value At(int index) const;
    // Dotted path with indices, e.g. "result.task.artifacts[0].parts[0].data".
    Value Path(const char* path) const;
    int Size() const;  // elements of an array or members of an object

    // The unescaped string (UTF-8). False if not a string or out is too small.
    bool Str(char* out, size_t size) const;
    // Compares an unescaped-free string value with text.
    bool Equals(const char* text) const;
    bool Num(double* out) const;
    // The value's JSON text.
    const char* begin() const { return p_; }
    size_t Length() const;

private:
    const char* p_ = nullptr;
    const char* end_ = nullptr;
};

Value Parse(const char* doc, size_t length);

// Writes text as the inside of a JSON string. Returns the length, or -1 if
// out is too small. With out == nullptr, returns the length it would need.
int Escape(const char* text, char* out, size_t size);

}  // namespace json
