#include "sql/stmt/create_index_stmt.h"

#include <algorithm>
#include <cctype>

#include "common/lang/string.h"
#include "common/log/log.h"
#include "storage/db/db.h"
#include "storage/table/table.h"

using namespace std;
using namespace common;

/**
 * 转换为小写，同时去除两端空格。
 */
static string normalize_option_name(string text)
{
  while (!text.empty() &&
         std::isspace(
             static_cast<unsigned char>(text.front()))) {
    text.erase(text.begin());
  }

  while (!text.empty() &&
         std::isspace(
             static_cast<unsigned char>(text.back()))) {
    text.pop_back();
  }

  std::transform(
      text.begin(),
      text.end(),
      text.begin(),
      [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
      });

  return text;
}

/**
 * 将用户输入的距离类型转换为统一名称。
 */
static RC normalize_distance_type(
    const string &input,
    string &output)
{
  const string method =
      normalize_option_name(input);

  if (method == "l2" ||
      method == "euclidean" ||
      method == "l2_distance" ||
      method == "euclidean_distance") {
    output = "l2_distance";
    return RC::SUCCESS;
  }

  if (method == "cosine" ||
      method == "cosine_distance") {
    output = "cosine_distance";
    return RC::SUCCESS;
  }

  if (method == "dot" ||
      method == "inner_product") {
    output = "inner_product";
    return RC::SUCCESS;
  }

  LOG_WARN(
      "unsupported vector index distance type: %s",
      input.c_str());

  return RC::INVALID_ARGUMENT;
}

RC CreateIndexStmt::create(
    Db *db,
    const CreateIndexSqlNode &create_index,
    Stmt *&stmt)
{
  stmt = nullptr;

  if (db == nullptr) {
    LOG_WARN("invalid argument. db is null");
    return RC::INVALID_ARGUMENT;
  }

  const char *table_name =
      create_index.relation_name.c_str();

  if (is_blank(table_name) ||
      is_blank(create_index.index_name.c_str()) ||
      is_blank(create_index.attribute_name.c_str())) {
    LOG_WARN(
        "invalid argument. table=%s, index=%s, field=%s",
        table_name,
        create_index.index_name.c_str(),
        create_index.attribute_name.c_str());

    return RC::INVALID_ARGUMENT;
  }

  Table *table = db->find_table(table_name);

  if (table == nullptr) {
    LOG_WARN(
        "no such table. db=%s, table=%s",
        db->name(),
        table_name);

    return RC::SCHEMA_TABLE_NOT_EXIST;
  }

  const FieldMeta *field_meta =
      table->table_meta().field(
          create_index.attribute_name.c_str());

  if (field_meta == nullptr) {
    LOG_WARN(
        "no such field. db=%s, table=%s, field=%s",
        db->name(),
        table_name,
        create_index.attribute_name.c_str());

    return RC::SCHEMA_FIELD_NOT_EXIST;
  }

  /*
   * 索引名不能重复。
   */
  Index *existing_index =
      table->find_index(
          create_index.index_name.c_str());

  if (existing_index != nullptr) {
    LOG_WARN(
        "index already exists. table=%s, index=%s",
        table_name,
        create_index.index_name.c_str());

    return RC::SCHEMA_INDEX_NAME_REPEAT;
  }

  /*
   * 普通索引继续沿用原逻辑。
   */
  if (!create_index.is_vector_index) {
    stmt = new CreateIndexStmt(
        table,
        field_meta,
        create_index.index_name,
        false,
        "bplus_tree",
        "",
        0,
        0);

    return RC::SUCCESS;
  }

  /*
   * IVF_Flat 只能建立在 VECTOR 字段上。
   */
  if (field_meta->type() != AttrType::VECTORS) {
    LOG_WARN(
        "vector index requires VECTOR field. "
        "table=%s, field=%s, actual_type=%s",
        table_name,
        field_meta->name(),
        attr_type_to_string(field_meta->type()));

    return RC::SCHEMA_FIELD_TYPE_MISMATCH;
  }

  string index_type =
      normalize_option_name(
          create_index.index_type);

  if (index_type != "ivfflat" &&
      index_type != "ivf_flat") {
    LOG_WARN(
        "unsupported vector index type: %s",
        create_index.index_type.c_str());

    return RC::INVALID_ARGUMENT;
  }

  /*
   * 内部统一保存为 ivfflat。
   */
  index_type = "ivfflat";

  string distance_type;

  RC rc = normalize_distance_type(
      create_index.distance_type,
      distance_type);

  if (OB_FAIL(rc)) {
    return rc;
  }

  if (create_index.lists <= 0) {
    LOG_WARN(
        "IVF_Flat lists must be positive. lists=%d",
        create_index.lists);

    return RC::INVALID_ARGUMENT;
  }

  if (create_index.probes <= 0) {
    LOG_WARN(
        "IVF_Flat probes must be positive. probes=%d",
        create_index.probes);

    return RC::INVALID_ARGUMENT;
  }

  if (create_index.probes >
      create_index.lists) {
    LOG_WARN(
        "IVF_Flat probes cannot exceed lists. "
        "lists=%d, probes=%d",
        create_index.lists,
        create_index.probes);

    return RC::INVALID_ARGUMENT;
  }

  stmt = new CreateIndexStmt(
      table,
      field_meta,
      create_index.index_name,
      true,
      index_type,
      distance_type,
      create_index.lists,
      create_index.probes);

  return RC::SUCCESS;
}