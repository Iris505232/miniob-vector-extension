/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#pragma once

#include "sql/operator/physical_operator.h"

/**
 * @brief LIMIT 物理算子
 *
 * 每次 next 调用子算子读取一条记录。
 * 达到限制后直接返回 RECORD_EOF。
 */
class LimitPhysicalOperator : public PhysicalOperator
{
public:
  explicit LimitPhysicalOperator(int limit)
      : limit_(limit)
  {}

  virtual ~LimitPhysicalOperator() = default;

  PhysicalOperatorType type() const override
  {
    return PhysicalOperatorType::LIMIT;
  }

  OpType get_op_type() const override
  {
    return OpType::LIMIT;
  }

  RC open(Trx *trx) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;

  RC tuple_schema(TupleSchema &schema) const override;

private:
  int limit_ = -1;
  int count_ = 0;
};