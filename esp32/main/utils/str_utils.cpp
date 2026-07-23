#include "str_utils.h"

void utils::string_view_safe_copy(std::string_view src, char *dst,
                                  size_t dst_size) {
  if (dst_size == 0)
    return;

  // Copy at most dst_size - 1 characters to leave room for null terminator
  size_t copy_len = std::min(src.size(), dst_size - 1);
  src.copy(dst, copy_len);
  dst[copy_len] = '\0'; // Guarantee null termination
}
