#include "sql/operator/vector_index_scan_physical_operator.h"

#include "common/log/log.h"
#include "storage/table/table.h"

RC VectorIndexScanPhysicalOperator::open(Trx *trx)
{
  (void)trx;

  if (table_ == nullptr ||
      index_ == nullptr ||
      top_k_ < 0) {
    return RC::INVALID_ARGUMENT;
  }

  if (query_vector_.attr_type() !=
      AttrType::VECTORS) {
    LOG_WARN(
        "vector index query requires VECTOR value");

    return RC::SCHEMA_FIELD_TYPE_MISMATCH;
  }

  if (query_vector_.length() <= 0 ||
      query_vector_.length() %
              static_cast<int>(sizeof(float)) !=
          0) {
    LOG_WARN(
        "invalid vector query length: %d",
        query_vector_.length());

    return RC::INVALID_ARGUMENT;
  }

  const int dimension =
      query_vector_.length() /
      static_cast<int>(sizeof(float));

  if (dimension != index_->dimension()) {
    LOG_WARN(
        "query vector dimension mismatch. "
        "query=%d, index=%d",
        dimension,
        index_->dimension());

    return RC::INVALID_ARGUMENT;
  }

  const vector<FieldMeta> *fields =
      table_->table_meta().field_metas();

  if (fields == nullptr) {
    LOG_WARN(
        "failed to get table fields. table=%s",
        table_->name());

    return RC::INTERNAL;
  }

  current_position_ = 0;
  results_.clear();

  tuple_.set_schema(
      table_,
      fields);

  return index_->ann_search(
      reinterpret_cast<const float *>(
          query_vector_.data()),
      dimension,
      top_k_,
      results_);
}

RC VectorIndexScanPhysicalOperator::next()
{
  while (current_position_ < results_.size()) {
    const RID rid =
        results_[current_position_++].rid;

    RC rc =
        table_->get_record(
            rid,
            current_record_);

    if (rc == RC::SUCCESS) {
      tuple_.set_record(&current_record_);
      return RC::SUCCESS;
    }

    /*
     * 索引中记录已经被删除时跳过。
     */
    if (rc == RC::RECORD_NOT_EXIST ||
        rc == RC::RECORD_INVALID_RID) {
      continue;
    }

    LOG_WARN(
        "failed to get record from vector index result. "
        "rid=%s, rc=%s",
        rid.to_string().c_str(),
        strrc(rc));

    return rc;
  }

  return RC::RECORD_EOF;
}

RC VectorIndexScanPhysicalOperator::close()
{
  results_.clear();
  current_position_ = 0;

  return RC::SUCCESS;
}

RC VectorIndexScanPhysicalOperator::tuple_schema(
    TupleSchema &schema) const
{
  if (table_ == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  const vector<FieldMeta> *fields =
      table_->table_meta().field_metas();

  if (fields == nullptr) {
    LOG_WARN(
        "failed to get table fields. table=%s",
        table_->name());

    return RC::INTERNAL;
  }

  for (const FieldMeta &field : *fields) {
    schema.append_cell(
        table_->name(),
        field.name());
  }

  return RC::SUCCESS;
}

