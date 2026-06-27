/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#include "sql/operator/limit_physical_operator.h"

#include "common/log/log.h"

RC LimitPhysicalOperator::open(Trx *trx)
{
  count_ = 0;

  if (children_.size() != 1) {
    LOG_WARN(
        "limit physical operator expects one child, actual=%d",
        static_cast<int>(children_.size()));
    return RC::INTERNAL;
  }

  if (limit_ < 0) {
    LOG_WARN("invalid limit value: %d", limit_);
    return RC::INVALID_ARGUMENT;
  }

  return children_[0]->open(trx);
}

RC LimitPhysicalOperator::next()
{
  if (children_.size() != 1) {
    return RC::INTERNAL;
  }

  if (count_ >= limit_) {
    return RC::RECORD_EOF;
  }

  RC rc = children_[0]->next();

  if (rc == RC::SUCCESS) {
    count_++;
  }

  return rc;
}

Tuple *LimitPhysicalOperator::current_tuple()
{
  if (children_.size() != 1) {
    return nullptr;
  }

  return children_[0]->current_tuple();
}

RC LimitPhysicalOperator::close()
{
  count_ = 0;

  if (children_.size() != 1) {
    return RC::SUCCESS;
  }

  return children_[0]->close();
}

RC LimitPhysicalOperator::tuple_schema(
    TupleSchema &schema) const
{
  if (children_.size() != 1) {
    return RC::INTERNAL;
  }
  return children_[0]->tuple_schema(schema);
}