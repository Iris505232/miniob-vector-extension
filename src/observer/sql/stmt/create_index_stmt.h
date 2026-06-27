/* Copyright (c) 2021 OceanBase and/or its affiliates.
 * All rights reserved.
 */

#pragma once

#include "sql/stmt/stmt.h"

struct CreateIndexSqlNode;
class Table;
class FieldMeta;

/**
 * @brief 创建普通索引或向量索引的语句
 */
class CreateIndexStmt : public Stmt
{
public:
  CreateIndexStmt(
      Table *table,
      const FieldMeta *field_meta,
      const string &index_name,
      bool is_vector_index,
      const string &index_type,
      const string &distance_type,
      int lists,
      int probes)
      : table_(table),
        field_meta_(field_meta),
        index_name_(index_name),
        is_vector_index_(is_vector_index),
        index_type_(index_type),
        distance_type_(distance_type),
        lists_(lists),
        probes_(probes)
  {}

  virtual ~CreateIndexStmt() = default;

  StmtType type() const override
  {
    return StmtType::CREATE_INDEX;
  }

  Table *table() const
  {
    return table_;
  }

  const FieldMeta *field_meta() const
  {
    return field_meta_;
  }

  const string &index_name() const
  {
    return index_name_;
  }

  bool is_vector_index() const
  {
    return is_vector_index_;
  }

  const string &index_type() const
  {
    return index_type_;
  }

  const string &distance_type() const
  {
    return distance_type_;
  }

  int lists() const
  {
    return lists_;
  }

  int probes() const
  {
    return probes_;
  }

public:
  static RC create(
      Db *db,
      const CreateIndexSqlNode &create_index,
      Stmt *&stmt);

private:
  Table           *table_      = nullptr;
  const FieldMeta *field_meta_ = nullptr;

  string index_name_;

  /**
   * false：普通 B+Tree 索引
   * true：IVF_Flat 向量索引
   */
  bool is_vector_index_ = false;

  string index_type_    = "bplus_tree";
  string distance_type_ = "";

  int lists_  = 0;
  int probes_ = 0;
};