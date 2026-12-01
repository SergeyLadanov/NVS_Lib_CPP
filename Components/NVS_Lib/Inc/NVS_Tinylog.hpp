#pragma once

// Tinylog 0.1.0 passes a compile-time checked format to printf via array::data().
// GCC and Clang warn on that call when the format takes no arguments.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-security"
#endif

#include <tinylog.hpp>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
