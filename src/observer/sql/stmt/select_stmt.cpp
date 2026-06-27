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
// Created by Wangyunlai on 2022/6/6.
//

#include "sql/stmt/select_stmt.h"
#include "common/lang/string.h"
#include "common/log/log.h"
#include "sql/stmt/filter_stmt.h"
#include "storage/db/db.h"
#include "storage/table/table.h"
#include "sql/parser/expression_binder.h"

using namespace std;
using namespace common;

SelectStmt::~SelectStmt()
{
  if (nullptr != filter_stmt_) {
    delete filter_stmt_;
    filter_stmt_ = nullptr;
  }
}

RC SelectStmt::create(Db *db, SelectSqlNode &select_sql, Stmt *&stmt)
{
  if (nullptr == db) {
    LOG_WARN("invalid argument. db is null");
    return RC::INVALID_ARGUMENT;
  }

  BinderContext binder_context;

  // collect tables in `from` statement
  vector<Table *>                tables;
  unordered_map<string, Table *> table_map;
  for (size_t i = 0; i < select_sql.relations.size(); i++) {
    const char *table_name = select_sql.relations[i].c_str();
    if (nullptr == table_name) {
      LOG_WARN("invalid argument. relation name is null. index=%d", i);
      return RC::INVALID_ARGUMENT;
    }

    Table *table = db->find_table(table_name);
    if (nullptr == table) {
      LOG_WARN("no such table. db=%s, table_name=%s", db->name(), table_name);
      return RC::SCHEMA_TABLE_NOT_EXIST;
    }

    binder_context.add_table(table);
    tables.push_back(table);
    table_map.insert({table_name, table});
  }

  // collect query fields in `select` statement
  vector<unique_ptr<Expression>> bound_expressions;
  ExpressionBinder expression_binder(binder_context);
  
 for (unique_ptr<Expression> &expression : select_sql.expressions) {
  if (expression == nullptr) {
    return RC::INVALID_ARGUMENT;
  }
  const string output_name = expression->name();

  const bool is_star =
      expression->type() == ExprType::STAR;

  vector<unique_ptr<Expression>> current_bound_expressions;

  RC rc = expression_binder.bind_expression(
      expression,
      current_bound_expressions);

  if (OB_FAIL(rc)) {
    LOG_INFO("bind expression failed. rc=%s", strrc(rc));
    return rc;
  }

  if (!is_star &&
      current_bound_expressions.size() != 1) {
    LOG_WARN(
        "invalid bound select expression count. count=%d",
        static_cast<int>(current_bound_expressions.size()));
    return RC::INVALID_ARGUMENT;
  }

  if (!is_star &&
      !current_bound_expressions.empty() &&
      !output_name.empty()) {
    current_bound_expressions[0]->set_name(output_name);
  }

  for (unique_ptr<Expression> &bound_expression :
       current_bound_expressions) {
    bound_expressions.emplace_back(
        std::move(bound_expression));
  }
}

  vector<unique_ptr<Expression>> group_by_expressions;
  for (unique_ptr<Expression> &expression : select_sql.group_by) {
    RC rc = expression_binder.bind_expression(expression, group_by_expressions);
    if (OB_FAIL(rc)) {
      LOG_INFO("bind expression failed. rc=%s", strrc(rc));
      return rc;
    }
  }
  /**
  * 绑定 ORDER BY 表达式。
  */
  vector<unique_ptr<Expression>> order_by_expressions;
  vector<bool>                   order_by_ascending;

  for (OrderBySqlNode &order_item : select_sql.order_by) {
    if (order_item.expression == nullptr) {
      LOG_WARN("order by expression is null");
      return RC::INVALID_ARGUMENT;
    }

    bool alias_resolved = false;

    if (order_item.expression->type() ==
        ExprType::UNBOUND_FIELD) {
      auto *unbound_field =
          static_cast<UnboundFieldExpr *>(
              order_item.expression.get());

      const char *table_name =
          unbound_field->table_name();

      const char *candidate_name =
          unbound_field->field_name();

      if (is_blank(table_name)) {
        const Expression *matched_expression = nullptr;
        int               matched_count      = 0;

        for (const unique_ptr<Expression> &select_expression :
            bound_expressions) {
          if (select_expression == nullptr) {
            continue;
          }

          if (0 == strcasecmp(
                      select_expression->name(),
                      candidate_name)) {
            matched_expression =
                select_expression.get();

            matched_count++;
          }
        }

        if (matched_count > 1) {
          LOG_WARN(
              "ambiguous ORDER BY alias: %s",
              candidate_name);
          return RC::INVALID_ARGUMENT;
        }

        if (matched_count == 1) {
          order_by_expressions.emplace_back(
              matched_expression->copy());

          alias_resolved = true;
        }
      }
    }

    if (!alias_resolved) {
      vector<unique_ptr<Expression>>
          current_bound_expressions;

      RC rc = expression_binder.bind_expression(
          order_item.expression,
          current_bound_expressions);

      if (OB_FAIL(rc)) {
        LOG_WARN(
            "failed to bind ORDER BY expression. rc=%s",
            strrc(rc));
        return rc;
      }

      if (current_bound_expressions.size() != 1) {
        LOG_WARN(
            "invalid ORDER BY expression count. count=%d",
            static_cast<int>(
                current_bound_expressions.size()));
        return RC::INVALID_ARGUMENT;
      }

      order_by_expressions.emplace_back(
          std::move(current_bound_expressions[0]));
    }

    order_by_ascending.push_back(
        order_item.ascending);
  }
  Table *default_table = nullptr;
  if (tables.size() == 1) {
    default_table = tables[0];
  }

  // create filter statement in `where` statement
  FilterStmt *filter_stmt = nullptr;
  RC          rc          = FilterStmt::create(db,
      default_table,
      &table_map,
      select_sql.conditions.data(),
      static_cast<int>(select_sql.conditions.size()),
      filter_stmt);
  if (rc != RC::SUCCESS) {
    LOG_WARN("cannot construct filter stmt");
    return rc;
  }

  // everything alright
  SelectStmt *select_stmt = new SelectStmt();

  select_stmt->tables_.swap(tables);
  select_stmt->query_expressions_.swap(bound_expressions);
  select_stmt->filter_stmt_ = filter_stmt;
  select_stmt->group_by_.swap(group_by_expressions);
  select_stmt->order_by_.swap(order_by_expressions);
  select_stmt->order_by_ascending_.swap(order_by_ascending);
  select_stmt->limit_ = select_sql.limit;
  stmt                      = select_stmt;
  return RC::SUCCESS;
}
