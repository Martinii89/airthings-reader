#pragma once

#include <string_view>
namespace utils {

void string_view_safe_copy(std::string_view src, char *dst, size_t dst_size);
}