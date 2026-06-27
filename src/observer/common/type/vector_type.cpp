#include "common/type/vector_type.h"

#include <cstring>
#include <sstream>
#include <cstdint>

#include "common/value.h"
#include "common/log/log.h"

int VectorType::compare(const Value &left, const Value &right) const
{
  if (left.attr_type() != AttrType::VECTORS ||
      right.attr_type() != AttrType::VECTORS) {
    LOG_WARN("VECTOR can only compare with VECTOR");
    return INT32_MAX;
  }

  if (left.length() <= 0 ||
      right.length() <= 0 ||
      left.data() == nullptr ||
      right.data() == nullptr ||
      left.length() % static_cast<int>(sizeof(float)) != 0 ||
      right.length() % static_cast<int>(sizeof(float)) != 0) {
    LOG_WARN(
        "invalid VECTOR value. left_len=%d, right_len=%d",
        left.length(),
        right.length());
    return INT32_MAX;
  }

  if (left.length() != right.length()) {
    return INT32_MAX;
  }

  return memcmp(left.data(), right.data(), left.length());
}

RC VectorType::to_string(const Value &val, string &result) const
{
  if (val.attr_type() != AttrType::VECTORS) {
    return RC::INVALID_ARGUMENT;
  }

  const float *data = reinterpret_cast<const float *>(val.data());
  int dim = val.length() / static_cast<int>(sizeof(float));

  if (data == nullptr || dim <= 0 || val.length() % static_cast<int>(sizeof(float)) != 0) {
    return RC::INVALID_ARGUMENT;
  }

  std::ostringstream oss;
  oss << "[";

  for (int i = 0; i < dim; i++) {
    if (i > 0) {
      oss << ",";
    }
    oss << data[i];
  }

  oss << "]";
  result = oss.str();
  return RC::SUCCESS;
}