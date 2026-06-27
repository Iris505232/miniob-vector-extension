#pragma once

#include "common/value.h"
#include "sql/operator/physical_operator.h"
#include "storage/index/ivfflat_index.h"
#include "storage/record/record.h"

class Table;

/**
 * @brief IVF_Flat 向量索引扫描算子
 */
class VectorIndexScanPhysicalOperator
    : public PhysicalOperator
{
public:
  VectorIndexScanPhysicalOperator(
      Table *table,
      IvfflatIndex *index,
      const Value &query_vector,
      int top_k)
      : table_(table),
        index_(index),
        query_vector_(query_vector),
        top_k_(top_k)
  {}

  ~VectorIndexScanPhysicalOperator() override = default;

  PhysicalOperatorType type() const override
  {
    return PhysicalOperatorType::VECTOR_INDEX_SCAN;
  }

  OpType get_op_type() const override
  {
    return OpType::VECTORINDEXSCAN;
  }

  RC open(Trx *trx) override;
  RC next() override;
  RC close() override;

  Tuple *current_tuple() override
  {
    return &tuple_;
  }

  RC tuple_schema(TupleSchema &schema) const override;

private:
  Table          *table_ = nullptr;
  IvfflatIndex   *index_ = nullptr;
  Value           query_vector_;
  int             top_k_ = 0;

  vector<IvfflatIndex::SearchResult> results_;
  size_t                              current_position_ = 0;

  /**
   * 必须作为成员变量存在。
   * 如果使用 next() 内的局部 Record，
   * current_tuple() 会指向已经析构的数据。
   */
  Record   current_record_;
  RowTuple tuple_;
};