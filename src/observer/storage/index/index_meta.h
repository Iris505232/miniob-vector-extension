/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

//
// Created by Wangyunlai on 2021/5/12.
//

#pragma once

#include "common/sys/rc.h"
#include "common/lang/string.h"

class TableMeta;
class FieldMeta;

namespace Json {
class Value;
}

/**
 * @brief 索引元数据
 */
class IndexMeta
{
public:
  IndexMeta() = default;

  /**
   * 保留普通索引旧接口，避免破坏已有调用。
   */
  RC init(
      const char *name,
      const FieldMeta &field);

  /**
   * 通用索引初始化接口。
   */
  RC init(
      const char *name,
      const FieldMeta &field,
      const char *index_type,
      const char *distance_type,
      int lists,
      int probes);

public:
  const char *name() const;
  const char *field() const;

  const char *index_type() const
  {
    return index_type_.c_str();
  }

  const char *distance_type() const
  {
    return distance_type_.c_str();
  }

  int lists() const
  {
    return lists_;
  }

  int probes() const
  {
    return probes_;
  }

  bool is_vector_index() const
  {
    return index_type_ == "ivfflat";
  }

  void desc(ostream &os) const;

public:
  void to_json(Json::Value &json_value) const;

  static RC from_json(
      const TableMeta &table,
      const Json::Value &json_value,
      IndexMeta &index);

protected:
  string name_;
  string field_;

  /**
   * bplus_tree 或 ivfflat。
   */
  string index_type_ = "bplus_tree";

  /**
   * 普通索引为空；
   * 向量索引为 l2_distance、cosine_distance
   * 或 inner_product。
   */
  string distance_type_;

  int lists_  = 0;
  int probes_ = 0;
};
