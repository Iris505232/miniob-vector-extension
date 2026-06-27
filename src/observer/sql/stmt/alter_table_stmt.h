#pragma once
#include "sql/stmt/stmt.h"
#include <string>

enum class AlterType { ADD_COLUMN, DROP_COLUMN, RENAME_COLUMN, MODIFY_COLUMN};

class AlterTableStmt : public Stmt {
public:
  // 构造函数
  AlterTableStmt(const char *table_name, AlterType alter_type, const char *col_name, const char *new_col_name = nullptr,  AttrType attr_type = AttrType::UNDEFINED, int len = 0)
    : table_name_(table_name), alter_type_(alter_type), col_name_(col_name), new_col_name_(new_col_name ? new_col_name : ""), attr_type_(attr_type), len_(len) {}

  virtual ~AlterTableStmt() = default;

  // 必须实现这个虚函数，且确保 StmtType::ALTER_TABLE 在 stmt.h 中已定义
  virtual StmtType type() const override {
    return StmtType::ALTER_TABLE;
  }
  //接口
  const char* new_col_name() const { return new_col_name_.c_str(); }
  const char* table_name() const { return table_name_.c_str(); }
  AlterType alter_type() const { return alter_type_; }
  const char* col_name() const { return col_name_.c_str(); }
  AttrType attr_type() const { return attr_type_; }
  int len() const { return len_; }

private:
  std::string table_name_;
  AlterType alter_type_;
  std::string col_name_;
  std::string new_col_name_;
  AttrType attr_type_;
  int len_;
};