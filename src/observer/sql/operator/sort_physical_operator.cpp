/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#include "sql/operator/sort_physical_operator.h"

#include <algorithm>
#include <climits>
#include <cmath>

#include "common/log/log.h"

using namespace std;

SortPhysicalOperator::SortPhysicalOperator(
    vector<unique_ptr<Expression>> &&order_expressions,
    vector<bool> &&ascending)
    : order_expressions_(std::move(order_expressions)),
      ascending_(std::move(ascending))
{}

RC SortPhysicalOperator::validate_sort_key(
    const Value &value) const
{
  if (value.attr_type() == AttrType::UNDEFINED) {
    LOG_WARN("ORDER BY key has undefined type");
    return RC::INVALID_ARGUMENT;
  }

  if (value.attr_type() == AttrType::VECTORS) {
    const int element_size = static_cast<int>(sizeof(float));

    if (value.data() == nullptr || value.length() <= 0 || value.length() % element_size != 0) {
      LOG_WARN("invalid VECTOR ORDER BY key. length=%d", value.length());
      return RC::INVALID_ARGUMENT;
    }
  }

  return RC::SUCCESS;
}

int SortPhysicalOperator::compare_sort_value(
    const Value &left,
    const Value &right) const
{
  if (left.attr_type() != right.attr_type()) {
    return static_cast<int>(left.attr_type()) < static_cast<int>(right.attr_type()) ? -1 : 1;
  }

  if (left.attr_type() == AttrType::VECTORS) {
    const int left_dim  = left.get_vector_dim();
    const int right_dim = right.get_vector_dim();

    const float *left_data  = left.get_vector();
    const float *right_data = right.get_vector();

    const int common_dim =
        std::min(left_dim, right_dim);

    for (int i = 0; i < common_dim; i++) {
      const float left_value  = left_data[i];
      const float right_value = right_data[i];

      const bool left_nan  = std::isnan(left_value);
      const bool right_nan = std::isnan(right_value);

      if (left_nan && right_nan) {
        continue;
      }

      if (left_nan) {
        return 1;
      }

      if (right_nan) {
        return -1;
      }

      if (left_value < right_value) {
        return -1;
      }

      if (left_value > right_value) {
        return 1;
      }
    }

    if (left_dim < right_dim) {
      return -1;
    }

    if (left_dim > right_dim) {
      return 1;
    }

    return 0;
  }

  if (left.attr_type() == AttrType::BOOLEANS) {
    const bool left_value  = left.get_boolean();
    const bool right_value = right.get_boolean();

    if (left_value == right_value) {
      return 0;
    }

    return left_value ? 1 : -1;
  }

  int result = left.compare(right);

  if (result == INT32_MAX) {
    LOG_WARN(
        "unsupported ORDER BY value comparison. type=%s",
        attr_type_to_string(left.attr_type()));
    return 0;
  }

  if (result < 0) {
    return -1;
  }

  if (result > 0) {
    return 1;
  }

  return 0;
}

bool SortPhysicalOperator::row_less(const SortRow &left, const SortRow &right) const
{
  const size_t key_count = std::min(left.keys.size(), right.keys.size());

  for (size_t i = 0; i < key_count; i++) {
    const int compare_result = compare_sort_value(left.keys[i], right.keys[i]);

    if (compare_result == 0) {
      continue;
    }

    if (ascending_[i]) {
      return compare_result < 0;
    }

    return compare_result > 0;
  }
  return false;
}

RC SortPhysicalOperator::open(Trx *trx)
{
  rows_.clear();
  current_index_ = -1;

  if (children_.size() != 1) {
    LOG_WARN(
        "SortPhysicalOperator expects one child, actual=%d",
        static_cast<int>(children_.size()));
    return RC::INTERNAL;
  }

  if (order_expressions_.empty()) {
    LOG_WARN("ORDER BY expression list is empty");
    return RC::INVALID_ARGUMENT;
  }

  if (order_expressions_.size() != ascending_.size()) {
    LOG_WARN(
        "ORDER BY expression and direction count mismatch. "
        "expressions=%d, directions=%d",
        static_cast<int>(order_expressions_.size()),
        static_cast<int>(ascending_.size()));
    return RC::INTERNAL;
  }

  PhysicalOperator *child = children_[0].get();

  RC rc = child->open(trx);
  if (OB_FAIL(rc)) {
    LOG_WARN(
        "failed to open sort child operator. rc=%s",
        strrc(rc));
    return rc;
  }

  vector<AttrType> expected_types;
  vector<int>      expected_vector_lengths;

  while ((rc = child->next()) == RC::SUCCESS) {
    Tuple *child_tuple = child->current_tuple();

    if (child_tuple == nullptr) {
      LOG_WARN("sort child current tuple is null");
      child->close();
      rows_.clear();
      return RC::INTERNAL;
    }

    SortRow row;

    rc = ValueListTuple::make(
        *child_tuple,
        row.tuple);

    if (OB_FAIL(rc)) {
      LOG_WARN(
          "failed to materialize sort tuple. rc=%s",
          strrc(rc));
      child->close();
      rows_.clear();
      return rc;
    }

    row.keys.reserve(order_expressions_.size());

    for (const unique_ptr<Expression> &expression :
         order_expressions_) {
      if (expression == nullptr) {
        LOG_WARN("ORDER BY expression is null");
        child->close();
        rows_.clear();
        return RC::INTERNAL;
      }

      Value key;

      rc = expression->get_value(
          *child_tuple,
          key);

      if (OB_FAIL(rc)) {
        LOG_WARN(
            "failed to evaluate ORDER BY expression. rc=%s",
            strrc(rc));
        child->close();
        rows_.clear();
        return rc;
      }

      rc = validate_sort_key(key);
      if (OB_FAIL(rc)) {
        child->close();
        rows_.clear();
        return rc;
      }

      row.keys.emplace_back(std::move(key));
    }

    if (expected_types.empty()) {
      expected_types.reserve(row.keys.size());
      expected_vector_lengths.reserve(row.keys.size());

      for (const Value &key : row.keys) {
        expected_types.push_back(key.attr_type());

        if (key.attr_type() == AttrType::VECTORS) {
          expected_vector_lengths.push_back(
              key.length());
        } else {
          expected_vector_lengths.push_back(-1);
        }
      }
    } else {
      for (size_t i = 0; i < row.keys.size(); i++) {
        if (row.keys[i].attr_type() !=
            expected_types[i]) {
          LOG_WARN(
              "ORDER BY key type changed between rows. "
              "index=%d",
              static_cast<int>(i));
          child->close();
          rows_.clear();
          return RC::SCHEMA_FIELD_TYPE_MISMATCH;
        }

        if (row.keys[i].attr_type() ==
                AttrType::VECTORS &&
            row.keys[i].length() !=
                expected_vector_lengths[i]) {
          LOG_WARN(
              "ORDER BY VECTOR dimension changed between rows. "
              "index=%d",
              static_cast<int>(i));
          child->close();
          rows_.clear();
          return RC::INVALID_ARGUMENT;
        }
      }
    }

    rows_.emplace_back(std::move(row));
  }

  if (rc != RC::RECORD_EOF) {
    LOG_WARN(
        "failed while reading sort child. rc=%s",
        strrc(rc));
    child->close();
    rows_.clear();
    return rc;
  }

  std::stable_sort(
      rows_.begin(),
      rows_.end(),
      [this](const SortRow &left,
             const SortRow &right) {
        return row_less(left, right);
      });


  return RC::SUCCESS;
}

RC SortPhysicalOperator::next()
{
  const int next_index = current_index_ + 1;

  if (next_index >= static_cast<int>(rows_.size())) {
    return RC::RECORD_EOF;
  }

  current_index_ = next_index;
  return RC::SUCCESS;
}

Tuple *SortPhysicalOperator::current_tuple()
{
  if (current_index_ < 0 ||
      current_index_ >= static_cast<int>(rows_.size())) {
    return nullptr;
  }

  return &rows_[current_index_].tuple;
}

RC SortPhysicalOperator::close()
{
  RC rc = RC::SUCCESS;

  if (!children_.empty()) {
    rc = children_[0]->close();
  }

  rows_.clear();
  current_index_ = -1;

  return rc;
}

RC SortPhysicalOperator::tuple_schema(
    TupleSchema &schema) const
{
  if (children_.size() != 1) {
    return RC::INTERNAL;
  }

  return children_[0]->tuple_schema(schema);
}