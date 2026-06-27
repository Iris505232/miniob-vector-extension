/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#pragma once

#include "sql/operator/logical_operator.h"

/**
 * @brief LIMIT 逻辑算子
 *
 * 只负责描述最多输出多少条记录，
 * 不执行实际截断。
 */
class LimitLogicalOperator : public LogicalOperator
{
public:
  explicit LimitLogicalOperator(int limit)
      : limit_(limit)
  {}

  virtual ~LimitLogicalOperator() = default;

  LogicalOperatorType type() const override
  {
    return LogicalOperatorType::LIMIT;
  }

  OpType get_op_type() const override
  {
    return OpType::LOGICALLIMIT;
  }

  int limit() const
  {
    return limit_;
  }

private:
  int limit_ = -1;
};