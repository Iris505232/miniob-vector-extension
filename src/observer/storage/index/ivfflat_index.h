/* Copyright (c) 2021 OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#pragma once

#include "storage/index/index.h"

#include <string>
#include <vector>

/**
 * @brief IVF_Flat 向量索引
 *
 * 当前实现采用内存存储：
 * 1. entries_ 保存全部向量与 RID；
 * 2. K-Means 生成聚类中心；
 * 3. inverted_lists_ 保存各簇记录；
 * 4. 数据库重启时根据表数据重新构建。
 */
class IvfflatIndex : public Index
{
public:
  struct Entry
  {
    RID                rid;
    std::vector<float> values;
  };

  struct SearchResult
  {
    RID   rid;
    float score = 0.0F;
  };

public:
  IvfflatIndex() = default;
  ~IvfflatIndex() override = default;

  RC create(
      Table *table,
      const char *file_name,
      const IndexMeta &index_meta,
      const FieldMeta &field_meta) override;

  RC open(
      Table *table,
      const char *file_name,
      const IndexMeta &index_meta,
      const FieldMeta &field_meta) override;

  bool is_vector_index() override
  {
    return true;
  }

  RC insert_entry(
      const char *record,
      const RID *rid) override;

  RC delete_entry(
      const char *record,
      const RID *rid) override;

  IndexScanner *create_scanner(
      const char *left_key,
      int left_len,
      bool left_inclusive,
      const char *right_key,
      int right_len,
      bool right_inclusive) override
  {
    return nullptr;
  }

  RC sync() override
  {

    return RC::SUCCESS;
  }

  /**
   * @brief 对当前 entries_ 执行 K-Means 训练。
   */
  RC train();

  /**
   * @brief ANN 查询。
   *
   * @param query 查询向量
   * @param dimension 查询向量维度
   * @param top_k 最多返回的记录数
   * @param results 返回按相似性排好序的 RID 与分数
   */
  RC ann_search(
      const float *query,
      int dimension,
      int top_k,
      std::vector<SearchResult> &results) const;

  int dimension() const
  {
    return dimension_;
  }

  int lists() const
  {
    return lists_;
  }

  int probes() const
  {
    return probes_;
  }

  const std::string &distance_type() const
  {
    return distance_type_;
  }

private:
  float metric_value(
      const std::vector<float> &left,
      const std::vector<float> &right) const;

  float metric_value(
      const std::vector<float> &left,
      const float *right) const;

  bool better(float left, float right) const;

  int nearest_centroid(
      const std::vector<float> &values) const;

  void rebuild_inverted_lists(
      const std::vector<int> &assignments);

  static bool same_rid(
      const RID &left,
      const RID &right);

private:
  bool inited_  = false;
  bool trained_ = false;

  Table *table_ = nullptr;

  int dimension_ = 0;
  int lists_     = 1;
  int probes_    = 1;

  std::string distance_type_ = "l2_distance";

  std::vector<Entry> entries_;

  std::vector<std::vector<float>> centroids_;

  std::vector<std::vector<Entry>> inverted_lists_;
};