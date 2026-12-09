// The nothrow forms of operator new, returning nullptr when memory runs out.
//
// The toolchain's libstdc++ implements them as the throwing form inside a
// try block. The firmware is built without C++ exceptions, and ESP-IDF's
// exception stubs turn that throw into abort(), so `new (std::nothrow)` would
// reset the card exactly when the heap is short (seen in the fetch cycle,
// sealing a message with an 7 KB largest block). Every such call in the
// firmware and in anetlite checks for nullptr and degrades instead.
#include <cstdlib>
#include <new>

void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return std::malloc(size ? size : 1); }

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return std::malloc(size ? size : 1); }
