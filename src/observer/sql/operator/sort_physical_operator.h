/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#pragma once

#include "sql/operator/physical_operator.h"
#include "sql/expr/expression.h"
#include "sql/expr/tuple.h"

/**
 * @brief ORDER BY 排序物理算子
 *
 * 当前采用内存排序：
 * 1. 读取子算子的全部结果；
 * 2. 将每行深拷贝到 ValueListTuple；
 * 3. 计算每行的排序键；
 * 4. stable_sort；
 * 5. 按排序后的顺序返回。
 */
class SortPhysicalOperator : public PhysicalOperator
{
public:
  SortPhysicalOperator(
      vector<unique_ptr<Expression>> &&order_expressions,
      vector<bool> &&ascending);

  virtual ~SortPhysicalOperator() = default;

  PhysicalOperatorType type() const override
  {
    return PhysicalOperatorType::SORT;
  }

  OpType get_op_type() const override
  {
    return OpType::ORDERBY;
  }

  RC open(Trx *trx) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override;

  RC tuple_schema(TupleSchema &schema) const override;

private:
  /**
   * 一条已经物化的记录。
   */
  struct SortRow
  {
    /**
     * 子算子完整输出行的深拷贝。
     */
    ValueListTuple tuple;

    /**
     * ORDER BY 表达式在该行上的计算结果。
     */
    vector<Value> keys;
  };

private:
  /**
   * 校验一个排序键是否合法。
   */
  RC validate_sort_key(const Value &value) const;

  /**
   * 比较两个 Value。
   *
   * 返回：
   * -1：left < right
   *  0：left = right
   *  1：left > right
   */
  int compare_sort_value(
      const Value &left,
      const Value &right) const;

  /**
   * 比较两条记录，供 stable_sort 使用。
   */
  bool row_less(
      const SortRow &left,
      const SortRow &right) const;

private:
  vector<unique_ptr<Expression>> order_expressions_;
  vector<bool>                   ascending_;

  vector<SortRow> rows_;

  /**
   * 当前输出行下标。
   * open 完成后为 -1，第一次 next 后变成 0。
   */
  int current_index_ = -1;
};