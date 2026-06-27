#pragma once
#include "sql/stmt/stmt.h"
#include <string>

class DropTableStmt : public Stmt {
public:
  DropTableStmt(const char *table_name) : table_name_(table_name) {}
  virtual ~DropTableStmt() = default;

  virtual StmtType type() const override {
    return StmtType::DROP_TABLE;
  }

  const char *table_name() const {
    return table_name_.c_str();
  }

private:
  std::string table_name_;
};