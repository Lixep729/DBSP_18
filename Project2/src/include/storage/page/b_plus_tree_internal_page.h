//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/include/page/b_plus_tree_internal_page.h
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
#pragma once

#include <deque>
#include <queue>

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

#define B_PLUS_TREE_INTERNAL_PAGE_TYPE BPlusTreeInternalPage<KeyType, ValueType, KeyComparator>
#define INTERNAL_PAGE_HEADER_SIZE 24
// 多留一个位置，用来接收页面分裂时插入的分隔键
#define INTERNAL_PAGE_SIZE (((BUSTUB_PAGE_SIZE - INTERNAL_PAGE_HEADER_SIZE) / sizeof(MappingType)) - 1)
/**
 * Store n indexed keys and n+1 child pointers (page_id) within internal page.
 * Pointer PAGE_ID(i) points to a subtree in which all keys K satisfy:
 * K(i) <= K < K(i+1).
 * NOTE: since the number of keys does not equal to number of child pointers,
 * the first key always remains invalid. That is to say, any search/lookup
 * should ignore the first key.
 *
 * Internal page format (keys are stored in increasing order):
 *  --------------------------------------------------------------------------
 * | HEADER | KEY(1)+PAGE_ID(1) | KEY(2)+PAGE_ID(2) | ... | KEY(n)+PAGE_ID(n) |
 *  --------------------------------------------------------------------------
 */
INDEX_TEMPLATE_ARGUMENTS
class BPlusTreeInternalPage : public BPlusTreePage {
 public:
  // must call initialize method after "create" a new node
  void Init(page_id_t page_id, page_id_t parent_id = INVALID_PAGE_ID, int max_size = INTERNAL_PAGE_SIZE);
  //insert用于实现在内部节点中插入，不负责后续分裂逻辑
  void insert(const ValueType &value, const KeyType &split_key, const ValueType &split_value);
  //ValueIndex用于找到值是value的KV对序号
  auto ValueIndex(const ValueType &value) -> int;
  //DisplaceHalf用于将节点two_page的一半移动到新结点four_page
  // locked_pages记录调用方已持有写锁的页面，更新子页父页编号时用来避免重复加锁
  void DisplaceHalf(BPlusTreeInternalPage *four_page, BufferPoolManager *buffer_pool_manager,
                    const std::deque<Page *> *locked_pages = nullptr);
  //RemoveAt用于删除index处的KV对
  void RemoveAt(int index);
  //DisplaceHead用于将兄弟节点two_page的首个KV对移动到需要的节点four_page;参数parent为父页面指针，parent_index为指向右边节点的父节点中的KV对序号
  void DisplaceHead(BPlusTreeInternalPage *four_page, BPlusTreeInternalPage *parent, int parent_index,
                    BufferPoolManager *bpm, const std::deque<Page *> *locked_pages = nullptr);
  //DisplaceTail用于将兄弟节点two_page的最后一个KV对移动到需要的节点four_page;参数parent为父页面指针，parent_index为指向右边节点的父节点中的KV对序号
  void DisplaceTail(BPlusTreeInternalPage *four_page, BPlusTreeInternalPage *parent, int parent_index,
                    BufferPoolManager *bpm, const std::deque<Page *> *locked_pages = nullptr);
  //DisplaceAll用于将右节点four_page合并到左节点two_page
  void DisplaceAll(BPlusTreeInternalPage *four_page, int parent_index, BPlusTreeInternalPage *parent,
                   BufferPoolManager *buffer_pool_manager, const std::deque<Page *> *locked_pages = nullptr);
  auto KeyAt(int index) const -> KeyType;
  void SetKeyAt(int index, const KeyType &key);
  auto ValueAt(int index) const -> ValueType;
  void SetValueAt(int index, const ValueType &value);

 private:
  // Flexible array member for page data.
  MappingType array_[1];
};
}  // namespace bustub
