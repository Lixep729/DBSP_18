//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/include/index/index_iterator.h
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
/**
 * index_iterator.h
 * For range scan of b+ tree
 */
#pragma once

#include <functional>
#include <utility>

#include "buffer/buffer_pool_manager.h"
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

#define INDEXITERATOR_TYPE IndexIterator<KeyType, ValueType, KeyComparator>

INDEX_TEMPLATE_ARGUMENTS
class IndexIterator {
 public:
  using RestartFunction = std::function<std::pair<Page *, int>(const KeyType &, bool)>;

  // you may define your own constructor based on your member variables
  IndexIterator();
  IndexIterator(Page *page, int index, BufferPoolManager *buffer_pool_manager, RestartFunction restart_function);
  IndexIterator(const IndexIterator &other);
  IndexIterator(IndexIterator &&other) noexcept;
  auto operator=(const IndexIterator &other) -> IndexIterator &;
  auto operator=(IndexIterator &&other) noexcept -> IndexIterator &;
  ~IndexIterator();  // NOLINT

  auto IsEnd() const -> bool;

  auto operator*() -> const MappingType &;

  auto operator++() -> IndexIterator &;

  auto operator==(const IndexIterator &itr) const -> bool;

  auto operator!=(const IndexIterator &itr) const -> bool;

 private:
  void ReleasePage();

  // 迭代器持有当前叶子页，结束或切换页面时会释放对应的锁和pin
  Page *page_{nullptr};
  int index_{0};
  BufferPoolManager *buffer_pool_manager_{nullptr};
  RestartFunction restart_function_{};
};

}  // namespace bustub
