#include "storage/index/ivfflat_index.h"

#include "common/log/log.h"
#include "storage/table/table.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace {

constexpr int KMEANS_MAX_ITERATIONS = 20;
constexpr double FLOAT_EPSILON      = 1e-12;

}  // namespace

RC IvfflatIndex::create(
    Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const FieldMeta &field_meta)
{
  (void)file_name;

  if (inited_) {
    return RC::RECORD_OPENNED;
  }

  if (table == nullptr ||
      field_meta.type() != AttrType::VECTORS ||
      field_meta.len() <= 0 ||
      field_meta.len() % static_cast<int>(sizeof(float)) != 0) {
    LOG_WARN(
        "invalid IVF_Flat create arguments. table=%p, field=%s, len=%d",
        table,
        field_meta.name(),
        field_meta.len());

    return RC::INVALID_ARGUMENT;
  }

  if (!index_meta.is_vector_index() ||
      index_meta.lists() <= 0 ||
      index_meta.probes() <= 0 ||
      index_meta.probes() > index_meta.lists()) {
    LOG_WARN(
        "invalid IVF_Flat metadata. index=%s, lists=%d, probes=%d",
        index_meta.name(),
        index_meta.lists(),
        index_meta.probes());

    return RC::INVALID_ARGUMENT;
  }

  RC rc = Index::init(index_meta, field_meta);
  if (OB_FAIL(rc)) {
    return rc;
  }

  table_         = table;
  dimension_     = field_meta.len() / sizeof(float);
  lists_         = index_meta.lists();
  probes_        = index_meta.probes();
  distance_type_ = index_meta.distance_type();

  entries_.clear();
  centroids_.clear();
  inverted_lists_.clear();

  inited_  = true;
  trained_ = false;

  LOG_INFO(
      "created IVF_Flat index. index=%s, field=%s, dimension=%d, "
      "distance=%s, lists=%d, probes=%d",
      index_meta.name(),
      field_meta.name(),
      dimension_,
      distance_type_.c_str(),
      lists_,
      probes_);

  return RC::SUCCESS;
}

RC IvfflatIndex::open(
    Table *table,
    const char *file_name,
    const IndexMeta &index_meta,
    const FieldMeta &field_meta)
{

  return create(
      table,
      file_name,
      index_meta,
      field_meta);
}

bool IvfflatIndex::same_rid(
    const RID &left,
    const RID &right)
{
  return left.page_num == right.page_num &&
         left.slot_num == right.slot_num;
}

RC IvfflatIndex::insert_entry(
    const char *record,
    const RID *rid)
{
  if (!inited_ ||
      record == nullptr ||
      rid == nullptr ||
      dimension_ <= 0) {
    return RC::INVALID_ARGUMENT;
  }

  const char *vector_address =
      record + field_meta_.offset();

  Entry entry;
  entry.rid = *rid;
  entry.values.resize(dimension_);

  std::memcpy(
      entry.values.data(),
      vector_address,
      static_cast<size_t>(dimension_) * sizeof(float));

  for (float value : entry.values) {
    if (!std::isfinite(value)) {
      LOG_WARN(
          "vector index received non-finite value. index=%s",
          index_meta_.name());

      return RC::INVALID_ARGUMENT;
    }
  }

  entries_.push_back(entry);

  if (trained_) {
    if (centroids_.empty()) {
      centroids_.push_back(entry.values);
      inverted_lists_.resize(1);
      inverted_lists_[0].push_back(entry);
    } else {
      const int cluster =
          nearest_centroid(entry.values);

      if (cluster < 0 ||
          cluster >= static_cast<int>(
                         inverted_lists_.size())) {
        return RC::INTERNAL;
      }

      inverted_lists_[cluster].push_back(entry);
    }
  }

  return RC::SUCCESS;
}

RC IvfflatIndex::delete_entry(
    const char *record,
    const RID *rid)
{
  (void)record;

  if (!inited_ || rid == nullptr) {
    return RC::INVALID_ARGUMENT;
  }

  bool removed = false;

  auto entry_iterator =
      std::remove_if(
          entries_.begin(),
          entries_.end(),
          [&](const Entry &entry) {
            if (same_rid(entry.rid, *rid)) {
              removed = true;
              return true;
            }

            return false;
          });

  entries_.erase(
      entry_iterator,
      entries_.end());

  for (std::vector<Entry> &list :
       inverted_lists_) {
    auto list_iterator =
        std::remove_if(
            list.begin(),
            list.end(),
            [&](const Entry &entry) {
              return same_rid(
                  entry.rid,
                  *rid);
            });

    list.erase(
        list_iterator,
        list.end());
  }

  if (!removed) {
    LOG_WARN(
        "RID does not exist in IVF_Flat index. rid=%s, index=%s",
        rid->to_string().c_str(),
        index_meta_.name());

    return RC::RECORD_INVALID_KEY;
  }

  return RC::SUCCESS;
}

bool IvfflatIndex::better(
    float left,
    float right) const
{

  if (distance_type_ == "inner_product") {
    return left > right;
  }

  return left < right;
}

float IvfflatIndex::metric_value(
    const std::vector<float> &left,
    const std::vector<float> &right) const
{
  if (left.size() != right.size()) {
    return std::numeric_limits<float>::infinity();
  }

  return metric_value(
      left,
      right.data());
}

float IvfflatIndex::metric_value(
    const std::vector<float> &left,
    const float *right) const
{
  if (right == nullptr ||
      static_cast<int>(left.size()) != dimension_) {
    return std::numeric_limits<float>::infinity();
  }

  double sum_square    = 0.0;
  double dot           = 0.0;
  double left_norm_sq  = 0.0;
  double right_norm_sq = 0.0;

  for (int i = 0; i < dimension_; i++) {
    const double left_value =
        static_cast<double>(left[i]);

    const double right_value =
        static_cast<double>(right[i]);

    const double difference =
        left_value - right_value;

    sum_square += difference * difference;
    dot += left_value * right_value;

    left_norm_sq += left_value * left_value;
    right_norm_sq += right_value * right_value;
  }

  if (distance_type_ == "inner_product") {
    return static_cast<float>(dot);
  }

  if (distance_type_ == "cosine_distance") {
    const bool left_zero =
        left_norm_sq <= FLOAT_EPSILON;

    const bool right_zero =
        right_norm_sq <= FLOAT_EPSILON;

    if (left_zero && right_zero) {
      return 0.0F;
    }

    if (left_zero || right_zero) {
      return 1.0F;
    }

    double cosine =
        dot /
        (std::sqrt(left_norm_sq) *
         std::sqrt(right_norm_sq));

    cosine =
        std::max(
            -1.0,
            std::min(1.0, cosine));

    return static_cast<float>(
        1.0 - cosine);
  }


  return static_cast<float>(
      std::sqrt(sum_square));
}

int IvfflatIndex::nearest_centroid(
    const std::vector<float> &values) const
{
  if (centroids_.empty()) {
    return -1;
  }

  int best_cluster = 0;

  float best_score =
      metric_value(
          centroids_[0],
          values);

  for (size_t i = 1;
       i < centroids_.size();
       i++) {
    const float score =
        metric_value(
            centroids_[i],
            values);

    if (better(score, best_score)) {
      best_score   = score;
      best_cluster = static_cast<int>(i);
    }
  }

  return best_cluster;
}

void IvfflatIndex::rebuild_inverted_lists(
    const std::vector<int> &assignments)
{
  inverted_lists_.clear();
  inverted_lists_.resize(
      centroids_.size());

  for (size_t i = 0;
       i < entries_.size();
       i++) {
    const int cluster =
        assignments[i];

    if (cluster >= 0 &&
        cluster <
            static_cast<int>(
                inverted_lists_.size())) {
      inverted_lists_[cluster].push_back(
          entries_[i]);
    }
  }
}

RC IvfflatIndex::train()
{
  if (!inited_) {
    return RC::INTERNAL;
  }

  centroids_.clear();
  inverted_lists_.clear();

  if (entries_.empty()) {
    trained_ = true;

    LOG_INFO(
        "trained empty IVF_Flat index. index=%s",
        index_meta_.name());

    return RC::SUCCESS;
  }


  const int effective_lists =
      std::min(
          lists_,
          static_cast<int>(entries_.size()));

  centroids_.resize(effective_lists);


  for (int i = 0;
       i < effective_lists;
       i++) {
    const size_t position =
        static_cast<size_t>(
            (static_cast<long long>(i) *
             entries_.size()) /
            effective_lists);

    centroids_[i] =
        entries_[position].values;
  }

  std::vector<int> assignments(
      entries_.size(),
      -1);

  for (int iteration = 0;
       iteration < KMEANS_MAX_ITERATIONS;
       iteration++) {
    bool changed = false;

    for (size_t i = 0;
         i < entries_.size();
         i++) {
      const int cluster =
          nearest_centroid(
              entries_[i].values);

      if (assignments[i] != cluster) {
        assignments[i] = cluster;
        changed        = true;
      }
    }

  
    std::vector<std::vector<double>> sums(
        effective_lists,
        std::vector<double>(
            dimension_,
            0.0));

    std::vector<int> counts(
        effective_lists,
        0);

    for (size_t row = 0;
         row < entries_.size();
         row++) {
      const int cluster =
          assignments[row];

      if (cluster < 0 ||
          cluster >= effective_lists) {
        continue;
      }

      counts[cluster]++;

      for (int dimension = 0;
           dimension < dimension_;
           dimension++) {
        sums[cluster][dimension] +=
            entries_[row].values[dimension];
      }
    }

    for (int cluster = 0;
         cluster < effective_lists;
         cluster++) {
 
      if (counts[cluster] == 0) {
        continue;
      }

      for (int dimension = 0;
           dimension < dimension_;
           dimension++) {
        centroids_[cluster][dimension] =
            static_cast<float>(
                sums[cluster][dimension] /
                counts[cluster]);
      }
    }

    if (!changed) {
      break;
    }
  }


  for (size_t i = 0;
       i < entries_.size();
       i++) {
    assignments[i] =
        nearest_centroid(
            entries_[i].values);
  }

  rebuild_inverted_lists(assignments);

  trained_ = true;

  LOG_INFO(
      "trained IVF_Flat index. index=%s, entries=%d, "
      "configured_lists=%d, effective_lists=%d, probes=%d",
      index_meta_.name(),
      static_cast<int>(entries_.size()),
      lists_,
      effective_lists,
      probes_);

  return RC::SUCCESS;
}

RC IvfflatIndex::ann_search(
    const float *query,
    int dimension,
    int top_k,
    std::vector<SearchResult> &results) const
{
  results.clear();

  if (!inited_ ||
      query == nullptr ||
      dimension != dimension_ ||
      top_k < 0) {
    LOG_WARN(
        "invalid ANN search arguments. index=%s, query_dim=%d, index_dim=%d, top_k=%d",
        index_meta_.name(),
        dimension,
        dimension_,
        top_k);

    return RC::INVALID_ARGUMENT;
  }

  if (top_k == 0 ||
      entries_.empty()) {
    return RC::SUCCESS;
  }

  std::vector<const Entry *> candidates;


  if (!trained_ ||
      centroids_.empty() ||
      inverted_lists_.empty()) {
    candidates.reserve(
        entries_.size());

    for (const Entry &entry :
         entries_) {
      candidates.push_back(&entry);
    }
  } else {
    struct CentroidResult
    {
      int   cluster = -1;
      float score   = 0.0F;
    };

    std::vector<CentroidResult>
        centroid_results;

    centroid_results.reserve(
        centroids_.size());

    for (size_t i = 0;
         i < centroids_.size();
         i++) {
      CentroidResult result;

      result.cluster =
          static_cast<int>(i);

      result.score =
          metric_value(
              centroids_[i],
              query);

      centroid_results.push_back(result);
    }

    std::stable_sort(
        centroid_results.begin(),
        centroid_results.end(),
        [&](const CentroidResult &left,
            const CentroidResult &right) {
          return better(
              left.score,
              right.score);
        });

    const int selected_probe_count =
        std::min(
            std::max(1, probes_),
            static_cast<int>(
                centroid_results.size()));

    for (int i = 0;
         i < selected_probe_count;
         i++) {
      const int cluster =
          centroid_results[i].cluster;

      for (const Entry &entry :
           inverted_lists_[cluster]) {
        candidates.push_back(&entry);
      }
    }
  }

  results.reserve(candidates.size());

  for (const Entry *entry :
       candidates) {
    SearchResult result;

    result.rid =
        entry->rid;

    result.score =
        metric_value(
            entry->values,
            query);

    results.push_back(result);
  }

  std::stable_sort(
      results.begin(),
      results.end(),
      [&](const SearchResult &left,
          const SearchResult &right) {
        return better(
            left.score,
            right.score);
      });

  if (results.size() >
      static_cast<size_t>(top_k)) {
    results.resize(
        static_cast<size_t>(top_k));
  }

  return RC::SUCCESS;
}

