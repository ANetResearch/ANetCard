// JSON for the hub's HTTP bodies: a writer, and a push tokenizer that handles
// strings of any length in chunks (a mailbox poll answer carries envelopes of
// up to hundreds of kilobytes as base64url strings).
#pragma once

#include <cstddef>
#include <cstdint>

#include "util.h"

namespace anetlite {

class JsonW {
public:
    explicit JsonW(Buf& b) : b_(b) {}
    void obj() { sep(); b_.push('{'); first_ = true; }
    void end_obj() { b_.push('}'); first_ = false; }
    void arr() { sep(); b_.push('['); first_ = true; }
    void end_arr() { b_.push(']'); first_ = false; }
    void key(const char* k) { sep(); str_raw(Span(k)); b_.push(':'); first_ = true; }
    void str(Span s) { sep(); str_raw(s); }
    void str(const char* s) { str(Span(s)); }
    void b64(Span bytes);
    void num(uint64_t v);
    void num_i(int64_t v);
    void boolean(bool v) { sep(); b_.append_str(v ? "true" : "false"); }
    void null() { sep(); b_.append_str("null"); }
    void raw(Span s) { sep(); b_.append(s); }  // a complete JSON value
    bool ok() const { return b_.ok(); }

private:
    void sep() { if (!first_) b_.push(','); first_ = false; }
    void str_raw(Span s);
    Buf& b_;
    bool first_ = true;
};

// Path element of the tokenizer.
struct JsonFrame {
    bool object;
    char key[40];   // current key in an object (truncated)
    uint32_t index; // current index in an array
};

class JsonHandler {
public:
    virtual ~JsonHandler() = default;
    // A scalar value: kind is 's' (string, complete), 'n' (number), 't',
    // 'f', 'z' (null). For strings, text is the unescaped content.
    virtual bool value(const JsonFrame* path, int depth, char kind, Span text) = 0;
    // A string longer than the tokenizer's buffer, in pieces. The handler
    // receives either value() or (string_chunk()*, string_end()), never both.
    virtual bool string_chunk(const JsonFrame* path, int depth, Span piece) { (void)path; (void)depth; (void)piece; return false; }
    virtual bool string_end(const JsonFrame* path, int depth) { (void)path; (void)depth; return false; }
    virtual bool begin(const JsonFrame* path, int depth, bool object) { (void)path; (void)depth; (void)object; return true; }
    virtual bool end(const JsonFrame* path, int depth, bool object) { (void)path; (void)depth; (void)object; return true; }
    // Asks whether a string at this path should be streamed (true) rather than
    // collected up to the small buffer; lets a consumer stream short strings
    // too.
    virtual bool stream_string(const JsonFrame* path, int depth) { (void)path; (void)depth; return false; }
};

class JsonTok {
public:
    static constexpr int kMaxDepth = 8;
    static constexpr size_t kSmall = 384;
    explicit JsonTok(JsonHandler& h) : h_(h) {}
    bool feed(const uint8_t* p, size_t n);
    bool finish() const { return !err_ && done_; }
    bool error() const { return err_; }
    void reset() {
        depth_ = 0; s_ = kValue; in_key_ = false; streaming_ = false; err_ = false; done_ = false;
        expect_key_or_end_ = false; expect_value_or_end_ = false; slen_ = 0; uni_ = 0; uni_n_ = 0;
        hi_surrogate_ = 0; lit_len_ = 0;
    }

private:
    bool scalar_done(char kind);
    bool string_byte(uint8_t c);
    bool flush_string_piece();
    bool emit_string_end();
    bool after_value();

    JsonHandler& h_;
    JsonFrame st_[kMaxDepth];
    int depth_ = 0;
    enum State : uint8_t { kValue, kAfterValue, kKey, kColon, kString, kEscape, kUnicode, kNumber, kLiteral, kDone };
    State s_ = kValue;
    bool in_key_ = false;
    bool streaming_ = false;
    bool err_ = false;
    bool done_ = false;
    bool expect_key_or_end_ = false;  // just after '{'
    bool expect_value_or_end_ = false; // just after '['
    char sbuf_[kSmall];
    size_t slen_ = 0;
    uint32_t uni_ = 0;
    int uni_n_ = 0;
    uint32_t hi_surrogate_ = 0;
    char lit_[6];
    size_t lit_len_ = 0;
};

// Collects a whole (small) JSON body and answers questions about its
// members. Values are kept as unescaped text for strings, literal text for
// numbers and booleans. Members up to three levels down are named by their
// path: "challenge.seed", "items.0.state" (array elements 0 to 3 only);
// anything deeper or later in an array is skipped.
class JsonTop : public JsonHandler {
public:
    static constexpr int kMax = 20;
    explicit JsonTop(size_t cap = 16384) : cap_(cap), tok_(*this) {}
    bool parse(Span body);
    // Incremental use (as an HTTP body sink).
    void reset();
    bool feed(const uint8_t* p, size_t n) { return tok_.feed(p, n) && store_.ok() && store_.size() <= cap_; }
    bool finish() const { return tok_.finish() && store_.ok(); }
    bool get(const char* key, Span* v, char* kind = nullptr) const;
    bool get_u64(const char* key, uint64_t* v) const;
    bool value(const JsonFrame* path, int depth, char kind, Span text) override;
    bool string_chunk(const JsonFrame* path, int depth, Span piece) override;
    bool string_end(const JsonFrame* path, int depth) override;

private:
    struct Item { char key[48]; char kind; size_t off, len; };
    bool start_item(const JsonFrame* path, int depth, char kind);
    Item items_[kMax];
    int n_ = 0;
    bool open_ = false;  // a long string is being collected into the last item
    size_t cap_;
    Buf store_;
    JsonTok tok_;
};
bool parse_u64(Span s, uint64_t* v);

}  // namespace anetlite
