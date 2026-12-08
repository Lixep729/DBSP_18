//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/page/b_plus_tree_leaf_page.cpp
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <sstream>

#include "common/exception.h"
#include "common/rid.h"
#include "storage/page/b_plus_tree_internal_page.h"
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/

/**
 * Init method after creating a new leaf page
 * Including set page type, set current size to zero, set page id/parent id, set
 * next page id and set max size
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::Init(page_id_t page_id, page_id_t parent_id, int max_size) {
  SetPageType(IndexPageType::LEAF_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
  SetParentPageId(parent_id);
  SetPageId(page_id);

  SetNextPageId(INVALID_PAGE_ID);
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::BiSearch(const KeyType &key, const KeyComparator &comparator) -> int {
  int left = 0;
  int right = GetSize() - 1;
  while (left <= right) {
    int mid = left + (right - left) / 2;
    int flag = comparator(KeyAt(mid), key);
    if (flag == 0) {
      return mid;
    } else if (flag < 0) {
      left = mid + 1;
    } else {
      right = mid - 1;
    }
  }
  return -1;
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::insert(const KeyType &key, const ValueType &value, const KeyComparator &comparator) {
  int i = GetSize() - 1;
  while (i >= 0 && comparator(KeyAt(i), key) > 0) {
    array_[i + 1] = array_[i];
    i--;
  }
  array_[i + 1].first = key;
  array_[i + 1].second = value;
  IncreaseSize(1);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::DisplaceHalf(BPlusTreeLeafPage *four_page) {
  int mid = GetSize() / 2;
  int n = GetSize() - mid;
  // 移动一半的KV到four_page
  for (int i = 0; i < n; i++) {
    four_page->array_[i] = array_[mid + i];
  }
  // 更新two_page和four_page的大小
  four_page->SetSize(n);
  SetSize(mid);
  // 更新叶子节点链表
  four_page->SetNextPageId(GetNextPageId());
  SetNextPageId(four_page->GetPageId());
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::RemoveAt(int index) {
  for (int i = index + 1; i < GetSize(); i++) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::DisplaceHead(BPlusTreeLeafPage *four_page,
                                              BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *parent,
                                              int parent_index, const KeyComparator &comparator) {
  // 把兄弟节点two_page的第一个元素挪到four_page的末尾
  four_page->array_[four_page->GetSize()] = array_[0];
  four_page->IncreaseSize(1);
  // two_page整体前移
  for (int i = 1; i < GetSize(); i++) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
  // 更新指向右边节点的父节点中的KV对的值为右节点的第一个Key
  parent->SetKeyAt(parent_index, array_[0].first);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::DisplaceTail(BPlusTreeLeafPage *four_page,
                                              BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *parent,
                                              int parent_index, const KeyComparator &comparator) {
  // four_page整体后移
  for (int i = four_page->GetSize(); i > 0; i--) {
    four_page->array_[i] = four_page->array_[i - 1];
  }
  // 把兄弟节点two_page的最后一个元素挪到four_page的开头
  four_page->array_[0] = array_[GetSize() - 1];
  four_page->IncreaseSize(1);
  IncreaseSize(-1);
  // 更新指向右边节点的父节点中的KV对的值为右节点的第一个Key
  parent->SetKeyAt(parent_index, four_page->KeyAt(0));
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::DisplaceAll(BPlusTreeLeafPage *four_page) {
  // 接受起点
  int start_index = four_page->GetSize();
  // 开始移动
  for (int i = 0; i < GetSize(); i++) {
    four_page->array_[start_index + i] = array_[i];
  }
  // 更新大小和链表指针
  four_page->IncreaseSize(GetSize());
  four_page->SetNextPageId(GetNextPageId());
}

/**
 * Helper methods to set/get next page id
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetNextPageId() const -> page_id_t { return next_page_id_; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::SetNextPageId(page_id_t next_page_id) { next_page_id_ = next_page_id; }

/*
 * Helper method to find and return the key associated with input "index"(a.k.a
 * array offset)
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyAt(int index) const -> KeyType {
  KeyType key{};
  key = array_[index].first;
  return key;
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::ValueAt(int index) const -> ValueType { return array_[index].second; }

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetItemAt(int index) const -> const MappingType & { return array_[index]; }

template class BPlusTreeLeafPage<GenericKey<4>, RID, GenericComparator<4>>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTreeLeafPage<GenericKey<16>, RID, GenericComparator<16>>;
template class BPlusTreeLeafPage<GenericKey<32>, RID, GenericComparator<32>>;
template class BPlusTreeLeafPage<GenericKey<64>, RID, GenericComparator<64>>;
}  // namespace bustub
