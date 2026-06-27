/* Copyright (c) 2021 Xie Meiyi(xiemeiyi@hust.edu.cn) and OceanBase and/or its affiliates. All rights reserved.
miniob is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
         http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include "storage/table/heap_table_engine.h"
#include "storage/record/heap_record_scanner.h"
#include "common/log/log.h"
#include "storage/index/bplus_tree_index.h"
#include "storage/common/meta_util.h"
#include "storage/db/db.h"
#include "storage/index/ivfflat_index.h"

static RC persist_new_index_meta(
    Db *db,
    TableMeta *table_meta,
    const IndexMeta &new_index_meta)
{
  if (db == nullptr ||
      table_meta == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  TableMeta new_table_meta(*table_meta);

  RC rc =
      new_table_meta.add_index(
          new_index_meta);

  if (OB_FAIL(rc)) {
    LOG_ERROR(
        "failed to add index meta. table=%s, index=%s, rc=%s",
        table_meta->name(),
        new_index_meta.name(),
        strrc(rc));

    return rc;
  }

  const string tmp_file =
      table_meta_file(
          db->path().c_str(),
          table_meta->name()) +
      ".tmp";

  fstream fs;

  fs.open(
      tmp_file,
      ios_base::out |
          ios_base::binary |
          ios_base::trunc);

  if (!fs.is_open()) {
    LOG_ERROR(
        "failed to open temporary table meta file: %s",
        tmp_file.c_str());

    return RC::IOERR_OPEN;
  }

  if (new_table_meta.serialize(fs) < 0) {
    fs.close();

    LOG_ERROR(
        "failed to serialize table meta: %s",
        tmp_file.c_str());

    return RC::IOERR_WRITE;
  }

  fs.close();

  const string meta_file =
      table_meta_file(
          db->path().c_str(),
          table_meta->name());

  if (rename(
          tmp_file.c_str(),
          meta_file.c_str()) != 0) {
    LOG_ERROR(
        "failed to rename table meta file. tmp=%s, target=%s",
        tmp_file.c_str(),
        meta_file.c_str());

    return RC::IOERR_WRITE;
  }

  table_meta->swap(new_table_meta);

  return RC::SUCCESS;
}
HeapTableEngine::~HeapTableEngine()
{
  if (record_handler_ != nullptr) {
    delete record_handler_;
    record_handler_ = nullptr;
  }

  if (data_buffer_pool_ != nullptr) {
    data_buffer_pool_->close_file();
    data_buffer_pool_ = nullptr;
  }

  for (vector<Index *>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
    Index *index = *it;
    delete index;
  }
  indexes_.clear();

  LOG_INFO("Table has been closed: %s", table_meta_->name());
}
RC HeapTableEngine::insert_record(Record &record)
{
  RC rc = RC::SUCCESS;
  rc    = record_handler_->insert_record(record.data(), table_meta_->record_size(), &record.rid());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Insert record failed. table name=%s, rc=%s", table_meta_->name(), strrc(rc));
    return rc;
  }

  rc = insert_entry_of_indexes(record.data(), record.rid());
  if (rc != RC::SUCCESS) {  // 可能出现了键值重复
    RC rc2 = delete_entry_of_indexes(record.data(), record.rid(), false /*error_on_not_exists*/);
    if (rc2 != RC::SUCCESS) {
      LOG_ERROR("Failed to rollback index data when insert index entries failed. table name=%s, rc=%d:%s",
                table_meta_->name(), rc2, strrc(rc2));
    }
    rc2 = record_handler_->delete_record(&record.rid());
    if (rc2 != RC::SUCCESS) {
      LOG_PANIC("Failed to rollback record data when insert index entries failed. table name=%s, rc=%d:%s",
                table_meta_->name(), rc2, strrc(rc2));
    }
  }
  return rc;
}

RC HeapTableEngine::insert_chunk(const Chunk& chunk)
{
  RC rc = RC::SUCCESS;
  rc    = record_handler_->insert_chunk(chunk, table_meta_->record_size());
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Insert chunk failed. table name=%s, rc=%s", table_meta_->name(), strrc(rc));
    return rc;
  }

  // TODO: insert chunk support update index
  return rc;
}

RC HeapTableEngine::visit_record(const RID &rid, function<bool(Record &)> visitor)
{
  return record_handler_->visit_record(rid, visitor);
}

RC HeapTableEngine::get_record(const RID &rid, Record &record)
{
  RC rc = record_handler_->get_record(rid, record);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to visit record. rid=%s, table=%s, rc=%s", rid.to_string().c_str(), table_meta_->name(), strrc(rc));
    return rc;
  }

  return rc;
}

RC HeapTableEngine::delete_record(const Record &record)
{
  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    rc = index->delete_entry(record.data(), &record.rid());
    ASSERT(RC::SUCCESS == rc, 
           "failed to delete entry from index. table name=%s, index name=%s, rid=%s, rc=%s",
           table_meta_->name(), index->index_meta().name(), record.rid().to_string().c_str(), strrc(rc));
  }
  rc = record_handler_->delete_record(&record.rid());
  return rc;
}

RC HeapTableEngine::get_record_scanner(RecordScanner *&scanner, Trx *trx, ReadWriteMode mode)
{
  scanner = new HeapRecordScanner(table_, *data_buffer_pool_, trx, db_->log_handler(), mode, nullptr);
  RC rc = scanner->open_scan();
  if (rc != RC::SUCCESS) {
    LOG_ERROR("failed to open scanner. rc=%s", strrc(rc));
  }
  return rc;
}

RC HeapTableEngine::get_chunk_scanner(ChunkFileScanner &scanner, Trx *trx, ReadWriteMode mode)
{
  RC rc = scanner.open_scan_chunk(table_, *data_buffer_pool_, db_->log_handler(), mode);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("failed to open scanner. rc=%s", strrc(rc));
  }
  return rc;
}

RC HeapTableEngine::create_index(Trx *trx, const FieldMeta *field_meta, const char *index_name)
{
  if (common::is_blank(index_name) || nullptr == field_meta) {
    LOG_INFO("Invalid input arguments, table name is %s, index_name is blank or attribute_name is blank", table_meta_->name());
    return RC::INVALID_ARGUMENT;
  }

  IndexMeta new_index_meta;

  RC rc = new_index_meta.init(index_name, *field_meta);
  if (rc != RC::SUCCESS) {
    LOG_INFO("Failed to init IndexMeta in table:%s, index_name:%s, field_name:%s", 
             table_meta_->name(), index_name, field_meta->name());
    return rc;
  }

  // 创建索引相关数据
  BplusTreeIndex *index      = new BplusTreeIndex();
  string          index_file = table_index_file(db_->path().c_str(), table_meta_->name(), index_name);

  rc = index->create(table_, index_file.c_str(), new_index_meta, *field_meta);
  if (rc != RC::SUCCESS) {
    delete index;
    LOG_ERROR("Failed to create bplus tree index. file name=%s, rc=%d:%s", index_file.c_str(), rc, strrc(rc));
    return rc;
  }

  // 遍历当前的所有数据，插入这个索引
  RecordScanner *scanner = nullptr;
  rc = get_record_scanner(scanner, trx, ReadWriteMode::READ_ONLY);
  if (rc != RC::SUCCESS) {
    LOG_WARN("failed to create scanner while creating index. table=%s, index=%s, rc=%s", 
             table_meta_->name(), index_name, strrc(rc));
    return rc;
  }

  Record record;
  while (OB_SUCC(rc = scanner->next(record))) {
    rc = index->insert_entry(record.data(), &record.rid());
    if (rc != RC::SUCCESS) {
      LOG_WARN("failed to insert record into index while creating index. table=%s, index=%s, rc=%s",
               table_meta_->name(), index_name, strrc(rc));
      return rc;
    }
  }
  if (RC::RECORD_EOF == rc) {
    rc = RC::SUCCESS;
  } else {
    LOG_WARN("failed to insert record into index while creating index. table=%s, index=%s, rc=%s",
             table_meta_->name(), index_name, strrc(rc));
    return rc;
  }
  scanner->close_scan();
  delete scanner;
  LOG_INFO("inserted all records into new index. table=%s, index=%s", table_meta_->name(), index_name);

  indexes_.push_back(index);

  /// 接下来将这个索引放到表的元数据中
  TableMeta new_table_meta(*table_meta_);
  rc = new_table_meta.add_index(new_index_meta);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to add index (%s) on table (%s). error=%d:%s", index_name, table_meta_->name(), rc, strrc(rc));
    return rc;
  }

  /// 内存中有一份元数据，磁盘文件也有一份元数据。修改磁盘文件时，先创建一个临时文件，写入完成后再rename为正式文件
  /// 这样可以防止文件内容不完整
  // 创建元数据临时文件
  string  tmp_file = table_meta_file(db_->path().c_str(), table_meta_->name()) + ".tmp";
  fstream fs;
  fs.open(tmp_file, ios_base::out | ios_base::binary | ios_base::trunc);
  if (!fs.is_open()) {
    LOG_ERROR("Failed to open file for write. file name=%s, errmsg=%s", tmp_file.c_str(), strerror(errno));
    return RC::IOERR_OPEN;  // 创建索引中途出错，要做还原操作
  }
  if (new_table_meta.serialize(fs) < 0) {
    LOG_ERROR("Failed to dump new table meta to file: %s. sys err=%d:%s", tmp_file.c_str(), errno, strerror(errno));
    return RC::IOERR_WRITE;
  }
  fs.close();

  // 覆盖原始元数据文件
  string meta_file = table_meta_file(db_->path().c_str(), table_meta_->name());

  int ret = rename(tmp_file.c_str(), meta_file.c_str());
  if (ret != 0) {
    LOG_ERROR("Failed to rename tmp meta file (%s) to normal meta file (%s) while creating index (%s) on table (%s). "
              "system error=%d:%s",
              tmp_file.c_str(), meta_file.c_str(), index_name, table_meta_->name(), errno, strerror(errno));
    return RC::IOERR_WRITE;
  }

  table_meta_->swap(new_table_meta);

  LOG_INFO("Successfully added a new index (%s) on the table (%s)", index_name, table_meta_->name());
  return rc;
}
RC HeapTableEngine::create_vector_index(
    Trx *trx,
    const FieldMeta *field_meta,
    const char *index_name,
    const char *index_type,
    const char *distance_type,
    int lists,
    int probes)
{
  if (common::is_blank(index_name) ||
      common::is_blank(index_type) ||
      common::is_blank(distance_type) ||
      field_meta == nullptr ||
      field_meta->type() != AttrType::VECTORS ||
      lists <= 0 ||
      probes <= 0 ||
      probes > lists) {
    LOG_WARN(
        "invalid vector index arguments. table=%s, index=%s, type=%s, "
        "distance=%s, lists=%d, probes=%d",
        table_meta_->name(),
        index_name == nullptr ? "null" : index_name,
        index_type == nullptr ? "null" : index_type,
        distance_type == nullptr ? "null" : distance_type,
        lists,
        probes);

    return RC::INVALID_ARGUMENT;
  }

  /*
   * persist_new_index_meta 会执行 table_meta_->swap(new_table_meta)。
   * swap 后，传进来的 field_meta 指针可能已经失效，因此必须提前复制
   * 后续日志和错误处理所需的字符串，禁止在 swap 后再次解引用 field_meta。
   */
  const string safe_index_name(index_name);
  const string safe_index_type(index_type);
  const string safe_distance_type(distance_type);
  const string safe_field_name(field_meta->name());

  IndexMeta new_index_meta;

  RC rc = new_index_meta.init(
      safe_index_name.c_str(),
      *field_meta,
      safe_index_type.c_str(),
      safe_distance_type.c_str(),
      lists,
      probes);

  if (OB_FAIL(rc)) {
    LOG_WARN(
        "failed to initialize IVF_Flat index metadata. table=%s, index=%s, rc=%s",
        table_meta_->name(),
        safe_index_name.c_str(),
        strrc(rc));
    return rc;
  }

  auto *index = new IvfflatIndex();

  rc = index->create(
      table_,
      "",
      new_index_meta,
      *field_meta);

  if (OB_FAIL(rc)) {
    LOG_WARN(
        "failed to create IVF_Flat index object. table=%s, index=%s, rc=%s",
        table_meta_->name(),
        safe_index_name.c_str(),
        strrc(rc));
    delete index;
    return rc;
  }

  /* 扫描创建索引前已经存在的全部记录。 */
  RecordScanner *scanner = nullptr;

  rc = get_record_scanner(
      scanner,
      trx,
      ReadWriteMode::READ_ONLY);

  if (OB_FAIL(rc)) {
    LOG_WARN(
        "failed to create scanner while building IVF_Flat index. table=%s, index=%s, rc=%s",
        table_meta_->name(),
        safe_index_name.c_str(),
        strrc(rc));
    delete index;
    return rc;
  }

  Record record;

  while (OB_SUCC(rc = scanner->next(record))) {
    rc = index->insert_entry(
        record.data(),
        &record.rid());

    if (OB_FAIL(rc)) {
      break;
    }
  }

  scanner->close_scan();
  delete scanner;
  scanner = nullptr;

  if (rc == RC::RECORD_EOF) {
    rc = RC::SUCCESS;
  }

  if (OB_FAIL(rc)) {
    LOG_WARN(
        "failed to load table records into IVF_Flat index. table=%s, index=%s, rc=%s",
        table_meta_->name(),
        safe_index_name.c_str(),
        strrc(rc));

    delete index;
    return rc;
  }

  rc = index->train();

  if (OB_FAIL(rc)) {
    LOG_WARN(
        "failed to train IVF_Flat index. table=%s, index=%s, rc=%s",
        table_meta_->name(),
        safe_index_name.c_str(),
        strrc(rc));
    delete index;
    return rc;
  }

  /*
   * 先持久化元数据，成功后再挂入内存索引集合。
   * 注意：该调用之后不能再使用原 field_meta 指针。
   */
  rc = persist_new_index_meta(
      db_,
      table_meta_,
      new_index_meta);

  if (OB_FAIL(rc)) {
    delete index;
    return rc;
  }

  indexes_.push_back(index);

  LOG_INFO(
      "successfully created IVF_Flat index. table=%s, index=%s, "
      "field=%s, distance=%s, lists=%d, probes=%d",
      table_meta_->name(),
      safe_index_name.c_str(),
      safe_field_name.c_str(),
      safe_distance_type.c_str(),
      lists,
      probes);

  return RC::SUCCESS;
}
RC HeapTableEngine::insert_entry_of_indexes(const char *record, const RID &rid)
{
  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    rc = index->insert_entry(record, &rid);
    if (rc != RC::SUCCESS) {
      break;
    }
  }
  return rc;
}

RC HeapTableEngine::delete_entry_of_indexes(const char *record, const RID &rid, bool error_on_not_exists)
{
  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    rc = index->delete_entry(record, &rid);
    if (rc != RC::SUCCESS) {
      if (rc != RC::RECORD_INVALID_KEY || !error_on_not_exists) {
        break;
      }
    }
  }
  return rc;
}

RC HeapTableEngine::sync()
{
  RC rc = RC::SUCCESS;
  for (Index *index : indexes_) {
    rc = index->sync();
    if (rc != RC::SUCCESS) {
      LOG_ERROR("Failed to flush index's pages. table=%s, index=%s, rc=%d:%s",
          table_meta_->name(),
          index->index_meta().name(),
          rc,
          strrc(rc));
      return rc;
    }
  }

  rc = data_buffer_pool_->flush_all_pages();
  LOG_INFO("Sync table over. table=%s", table_meta_->name());
  return rc;
}

Index *HeapTableEngine::find_index(const char *index_name) const
{
  for (Index *index : indexes_) {
    if (0 == strcmp(index->index_meta().name(), index_name)) {
      return index;
    }
  }
  return nullptr;
}
Index *HeapTableEngine::find_index_by_field(
    const char *field_name) const
{
  if (field_name == nullptr) {
    return nullptr;
  }

  for (Index *index : indexes_) {
    if (index == nullptr ||
        index->is_vector_index()) {
      continue;
    }

    if (0 == strcmp(
                 index->index_meta().field(),
                 field_name)) {
      return index;
    }
  }

  return nullptr;
}
Index *HeapTableEngine::find_vector_index_by_field(
    const char *field_name) const
{
  if (field_name == nullptr) {
    return nullptr;
  }

  for (Index *index : indexes_) {
    if (index == nullptr ||
        !index->is_vector_index()) {
      continue;
    }

    if (0 == strcmp(
                 index->index_meta().field(),
                 field_name)) {
      return index;
    }
  }

  return nullptr;
}
RC HeapTableEngine::init()
{
  string data_file = table_data_file(db_->path().c_str(), table_meta_->name());

  BufferPoolManager &bpm = db_->buffer_pool_manager();
  RC                 rc  = bpm.open_file(db_->log_handler(), data_file.c_str(), data_buffer_pool_);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to open disk buffer pool for file:%s. rc=%d:%s", data_file.c_str(), rc, strrc(rc));
    return rc;
  }

  record_handler_ = new RecordFileHandler(table_meta_->storage_format());

  rc = record_handler_->init(*data_buffer_pool_, db_->log_handler(), table_meta_, table_->lob_handler_);
  if (rc != RC::SUCCESS) {
    LOG_ERROR("Failed to init record handler. rc=%s", strrc(rc));
    delete record_handler_;
    record_handler_ = nullptr;
    return rc;
  }

  return rc;
}

RC HeapTableEngine::open()
{
  RC rc = init();

  if (OB_FAIL(rc)) {
    return rc;
  }

  const int index_num =
      table_meta_->index_num();

  for (int i = 0;
       i < index_num;
       i++) {
    const IndexMeta *index_meta =
        table_meta_->index(i);

    if (index_meta == nullptr) {
      return RC::INTERNAL;
    }

    const FieldMeta *field_meta =
        table_meta_->field(
            index_meta->field());

    if (field_meta == nullptr) {
      LOG_ERROR(
          "invalid index metadata. table=%s, index=%s, field=%s",
          table_meta_->name(),
          index_meta->name(),
          index_meta->field());

      return RC::INTERNAL;
    }

    /*
     * IVF_Flat 启动时根据表记录重新构建。
     */
    if (index_meta->is_vector_index()) {
      auto *ivf_index =
          new IvfflatIndex();

      rc = ivf_index->open(
          table_,
          "",
          *index_meta,
          *field_meta);

      if (OB_FAIL(rc)) {
        delete ivf_index;
        return rc;
      }

      RecordScanner *scanner = nullptr;

      rc = get_record_scanner(
          scanner,
          nullptr,
          ReadWriteMode::READ_ONLY);

      if (OB_FAIL(rc)) {
        delete ivf_index;
        return rc;
      }

      Record record;

      while (OB_SUCC(
          rc = scanner->next(record))) {
        rc = ivf_index->insert_entry(
            record.data(),
            &record.rid());

        if (OB_FAIL(rc)) {
          break;
        }
      }

      scanner->close_scan();
      delete scanner;
      scanner = nullptr;

      if (rc == RC::RECORD_EOF) {
        rc = RC::SUCCESS;
      }

      if (OB_FAIL(rc)) {
        delete ivf_index;
        return rc;
      }

      rc = ivf_index->train();

      if (OB_FAIL(rc)) {
        delete ivf_index;
        return rc;
      }

      indexes_.push_back(ivf_index);
      continue;
    }

    /*
     * 普通 B+Tree 索引。
     */
    auto *bplus_index =
        new BplusTreeIndex();

    const string index_file =
        table_index_file(
            db_->path().c_str(),
            table_meta_->name(),
            index_meta->name());

    rc = bplus_index->open(
        table_,
        index_file.c_str(),
        *index_meta,
        *field_meta);

    if (OB_FAIL(rc)) {
      delete bplus_index;
      return rc;
    }

    indexes_.push_back(bplus_index);
  }

  return RC::SUCCESS;
}
