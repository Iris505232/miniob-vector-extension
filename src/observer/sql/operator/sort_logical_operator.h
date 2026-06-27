/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#pragma once

#include "sql/operator/logical_operator.h"
#include "sql/expr/expression.h"

/**
 * @brief ORDER BY 排序逻辑算子
 *
 * 逻辑算子只描述：
 * 1. 按哪些表达式排序；
 * 2. 每个表达式采用升序还是降序。
 *
 * 它不负责真正执行排序。
 */
class SortLogicalOperator : public LogicalOperator
{
public:
  SortLogicalOperator(
      vector<unique_ptr<Expression>> &&order_expressions,
      vector<bool> &&ascending)
      : ascending_(std::move(ascending))
  {
    expressions_ = std::move(order_expressions);
  }

  virtual ~SortLogicalOperator() = default;

  LogicalOperatorType type() const override
  {
    return LogicalOperatorType::SORT;
  }

  OpType get_op_type() const override
  {
    return OpType::LOGICALORDERBY;
  }

  vector<unique_ptr<Expression>> &order_expressions()
  {
    return expressions_;
  }

  const vector<unique_ptr<Expression>> &order_expressions() const
  {
    return expressions_;
  }

  vector<bool> &ascending()
  {
    return ascending_;
  }

  const vector<bool> &ascending() const
  {
    return ascending_;
  }

private:
  /**
   * 与 expressions_ 一一对应：
   * true 表示 ASC；
   * false 表示 DESC。
   */
  vector<bool> ascending_;
};