//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/include/page/b_plus_tree_leaf_page.h
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
#pragma once

#include <utility>
#include <vector>

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

#define B_PLUS_TREE_LEAF_PAGE_TYPE BPlusTreeLeafPage<KeyType, ValueType, KeyComparator>
#define LEAF_PAGE_HEADER_SIZE 28
// 多留一个位置，避免插入后页面暂时溢出时写到页面范围之外
#define LEAF_PAGE_SIZE (((BUSTUB_PAGE_SIZE - LEAF_PAGE_HEADER_SIZE) / sizeof(MappingType)) - 1)

template <typename KeyType, typename ValueType, typename KeyComparator>
class BPlusTreeInternalPage;

/**
 * Store indexed key and record id(record id = page id combined with slot id,
 * see include/common/rid.h for detailed implementation) together within leaf
 * page. Only support unique key.
 *
 * Leaf page format (keys are stored in order):
 *  ----------------------------------------------------------------------
 * | HEADER | KEY(1) + RID(1) | KEY(2) + RID(2) | ... | KEY(n) + RID(n)
 *  ----------------------------------------------------------------------
 *
 *  Header format (size in byte, 28 bytes in total):
 *  ---------------------------------------------------------------------
 * | PageType (4) | LSN (4) | CurrentSize (4) | MaxSize (4) |
 *  ---------------------------------------------------------------------
 *  -----------------------------------------------
 * | ParentPageId (4) | PageId (4) | NextPageId (4)
 *  -----------------------------------------------
 */
INDEX_TEMPLATE_ARGUMENTS
class BPlusTreeLeafPage : public BPlusTreePage {
 public:
  // After creating a new leaf page from buffer pool, must call initialize
  // method to set default values
  void Init(page_id_t page_id, page_id_t parent_id = INVALID_PAGE_ID, int max_size = LEAF_PAGE_SIZE);
  // helper methods

  //insert用于实现在叶子节点中插入，不负责后续分裂逻辑
  void insert(const KeyType &key, const ValueType &value, const KeyComparator &comparator);
  //DisplaceHalf用于将叶子节点two_page的一半移动到新结点four_page
  void DisplaceHalf(BPlusTreeLeafPage *four_page);
  //RemoveAt用于删除index处的KV对
  void RemoveAt(int index);
  //DisplaceHead用于将兄弟节点two_page的首个KV对移动到需要的节点four_page;参数parent为父页面指针，parent_index为指向右边节点的父节点中的KV对序号
  void DisplaceHead(BPlusTreeLeafPage *four_page, BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *parent,
                    int parent_index, const KeyComparator &comparator);
  //DisplaceTail用于将兄弟节点two_page的最后一个KV对移动到需要的节点four_page;参数parent为父页面指针，parent_index为指向右边节点的父节点中的KV对序号
  void DisplaceTail(BPlusTreeLeafPage *four_page, BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *parent,
                    int parent_index, const KeyComparator &comparator);
  //DisplaceAll用于将右节点four_page合并到左节点two_page
  void DisplaceAll(BPlusTreeLeafPage *four_page);
  auto GetNextPageId() const -> page_id_t;
  void SetNextPageId(page_id_t next_page_id);
  auto KeyAt(int index) const -> KeyType;
  auto ValueAt(int index) const -> ValueType;
  // 迭代器需要整对读取键和值，所以这里返回当前位置的完整键值对
  auto GetItemAt(int index) const -> const MappingType &;
  //BiSearch用于在叶子节点中二分查找
  auto BiSearch(const KeyType &key, const KeyComparator &comparator) -> int;

 private:
  page_id_t next_page_id_;
  // Flexible array member for page data.
  MappingType array_[1];
};
}  // namespace bustub
