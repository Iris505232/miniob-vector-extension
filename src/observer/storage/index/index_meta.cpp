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
// Created by Wangyunlai.wyl on 2021/5/18.
//

#include "storage/index/index_meta.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "storage/field/field_meta.h"
#include "storage/table/table_meta.h"
#include "json/json.h"

const static Json::StaticString FIELD_NAME("name");
const static Json::StaticString FIELD_FIELD_NAME("field_name");
static const char *FIELD_INDEX_TYPE    = "index_type";
static const char *FIELD_DISTANCE_TYPE = "distance_type";
static const char *FIELD_LISTS         = "lists";
static const char *FIELD_PROBES        = "probes";

RC IndexMeta::init(const char *name, const FieldMeta &field)
{
   return init(name, field, "bplus_tree", "", 0, 0);
}

RC IndexMeta::init(
    const char *name,
    const FieldMeta &field,
    const char *index_type,
    const char *distance_type,
    int lists,
    int probes)
{
  if (name == nullptr ||
      index_type == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  name_  = name;
  field_ = field.name();

  index_type_ = index_type;

  distance_type_ =
      distance_type == nullptr
          ? ""
          : distance_type;

  lists_  = lists;
  probes_ = probes;

  return RC::SUCCESS;
}

void IndexMeta::to_json(Json::Value &json_value) const
{
  json_value[FIELD_NAME]       = name_;
  json_value[FIELD_FIELD_NAME] = field_;
  json_value["index_type"]     = index_type_;
  json_value["distance_type"]  = distance_type_;
  json_value["lists"]          = lists_;
  json_value["probes"]         = probes_;
}

RC IndexMeta::from_json(
    const TableMeta &table,
    const Json::Value &json_value,
    IndexMeta &index)
{
  const Json::Value &name_value =
      json_value[FIELD_NAME];

  const Json::Value &field_value =
      json_value[FIELD_FIELD_NAME];

  /*
   * 1. 检查索引名称
   */
  if (!name_value.isString()) {
    LOG_ERROR(
        "Index name is not a string. json value=%s",
        name_value.toStyledString().c_str());

    return RC::INTERNAL;
  }

  /*
   * 2. 检查索引字段名称
   */
  if (!field_value.isString()) {
    LOG_ERROR(
        "Field name of index [%s] is not a string. json value=%s",
        name_value.asCString(),
        field_value.toStyledString().c_str());

    return RC::INTERNAL;
  }

  /*
   * 3. 根据字段名称查找 FieldMeta
   */
  const FieldMeta *field =
      table.field(field_value.asCString());

  if (field == nullptr) {
    LOG_ERROR(
        "Deserialize index [%s]: no such field: %s",
        name_value.asCString(),
        field_value.asCString());

    return RC::SCHEMA_FIELD_MISSING;
  }

  /*
   * 4. 设置默认值。
   *
   * 旧版本普通索引的 JSON 中没有下面四个字段，
   * 因此默认按 B+Tree 索引恢复。
   */
  string index_type = "bplus_tree";
  string distance_type;

  int lists  = 0;
  int probes = 0;

  /*
   * 5. 读取 index_type
   */
  if (json_value.isMember(FIELD_INDEX_TYPE)) {
    const Json::Value &index_type_value =
        json_value[FIELD_INDEX_TYPE];

    if (!index_type_value.isString()) {
      LOG_ERROR(
          "Index type of index [%s] is not a string. json value=%s",
          name_value.asCString(),
          index_type_value.toStyledString().c_str());

      return RC::INTERNAL;
    }

    index_type = index_type_value.asString();
  }

  /*
   * 6. 读取 distance_type
   */
  if (json_value.isMember(FIELD_DISTANCE_TYPE)) {
    const Json::Value &distance_type_value =
        json_value[FIELD_DISTANCE_TYPE];

    if (!distance_type_value.isString()) {
      LOG_ERROR(
          "Distance type of index [%s] is not a string. json value=%s",
          name_value.asCString(),
          distance_type_value.toStyledString().c_str());

      return RC::INTERNAL;
    }

    distance_type =
        distance_type_value.asString();
  }

  /*
   * 7. 读取 lists
   */
  if (json_value.isMember(FIELD_LISTS)) {
    const Json::Value &lists_value =
        json_value[FIELD_LISTS];

    if (!lists_value.isInt()) {
      LOG_ERROR(
          "Lists of index [%s] is not an integer. json value=%s",
          name_value.asCString(),
          lists_value.toStyledString().c_str());

      return RC::INTERNAL;
    }

    lists = lists_value.asInt();
  }

  /*
   * 8. 读取 probes
   */
  if (json_value.isMember(FIELD_PROBES)) {
    const Json::Value &probes_value =
        json_value[FIELD_PROBES];

    if (!probes_value.isInt()) {
      LOG_ERROR(
          "Probes of index [%s] is not an integer. json value=%s",
          name_value.asCString(),
          probes_value.toStyledString().c_str());

      return RC::INTERNAL;
    }

    probes = probes_value.asInt();
  }

  /*
   * 9. 对 IVF_Flat 元数据进行合法性检查。
   *
   * 普通 B+Tree 的 lists 和 probes 都可以是 0。
   */
  if (index_type == "ivfflat") {
    if (distance_type.empty()) {
      LOG_ERROR(
          "IVF_Flat index [%s] has no distance type",
          name_value.asCString());

      return RC::INTERNAL;
    }

    if (lists <= 0) {
      LOG_ERROR(
          "IVF_Flat index [%s] has invalid lists: %d",
          name_value.asCString(),
          lists);

      return RC::INTERNAL;
    }

    if (probes <= 0 || probes > lists) {
      LOG_ERROR(
          "IVF_Flat index [%s] has invalid probes. "
          "lists=%d, probes=%d",
          name_value.asCString(),
          lists,
          probes);

      return RC::INTERNAL;
    }
  }

  /*
   * 10. 使用扩展后的 init 初始化索引元数据
   */
  return index.init(
      name_value.asCString(),
      *field,
      index_type.c_str(),
      distance_type.c_str(),
      lists,
      probes);
}

const char *IndexMeta::name() const { return name_.c_str(); }

const char *IndexMeta::field() const { return field_.c_str(); }

void IndexMeta::desc(ostream &os) const { os << "index name=" << name_ << ", field=" << field_; }