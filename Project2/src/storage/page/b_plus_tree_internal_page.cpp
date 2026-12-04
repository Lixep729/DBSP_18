//===----------------------------------------------------------------------===//
//
//                         CMU-DB Project (15-445/645)
//                         ***DO NO SHARE PUBLICLY***
//
// Identification: src/page/b_plus_tree_internal_page.cpp
//
// Copyright (c) 2018, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <iostream>
#include <sstream>

#include "common/exception.h"
#include "storage/page/b_plus_tree_internal_page.h"

namespace bustub {
namespace {

auto IsAlreadyLatched(Page *page, const std::deque<Page *> *locked_pages) -> bool {
  return locked_pages != nullptr && std::find(locked_pages->begin(), locked_pages->end(), page) != locked_pages->end();
}

void SetChildParent(Page *page, BPlusTreePage *child, page_id_t parent_id, const std::deque<Page *> *locked_pages) {
  bool latch_here = !IsAlreadyLatched(page, locked_pages);
  //如果当前操作已经锁住这个子页，就不用再重复加锁
  if (latch_here) {
    page->WLatch();
  }
  child->SetParentPageId(parent_id);
  if (latch_here) {
    page->WUnlatch();
  }
}

}  // namespace

/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/
/*
 * Init method after creating a new internal page
 * Including set page type, set current size, set page id, set parent id and set
 * max page size
 */
INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::Init(page_id_t page_id, page_id_t parent_id, int max_size) {
  SetPageType(IndexPageType::INTERNAL_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
  SetParentPageId(parent_id);
  SetPageId(page_id);
  array_[0].first = KeyType{};
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueIndex(const ValueType &value) -> int {
  for (int i = 0; i < GetSize(); i++) {
    if (ValueAt(i) == value) {
      return i;
    }
  }
  return -1;
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::insert(const ValueType &value, const KeyType &split_key,
                                            const ValueType &split_value) {
  int i = ValueIndex(value);
  int j = GetSize() - 1;
  for (; j > i; j--) {
    array_[j + 1] = array_[j];
  }
  array_[i + 1].first = split_key;
  array_[i + 1].second = split_value;
  IncreaseSize(1);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::DisplaceHalf(BPlusTreeInternalPage *four_page,
                                                  BufferPoolManager *buffer_pool_manager,
                                                  const std::deque<Page *> *locked_pages) {
  int mid = GetSize() / 2;
  int n = GetSize() - mid;
  // 移动一半的KV到four_page
  for (int i = 0; i < n; i++) {
    four_page->array_[i] = array_[mid + i];
  }
  // 更新two_page和four_page的大小
  four_page->SetSize(n);
  SetSize(mid);
  // 更新four_page的子节点的父节点
  for (int j = 0; j < n; j++) {
    page_id_t child_page_id = four_page->ValueAt(j);
    Page *child_page = buffer_pool_manager->FetchPage(child_page_id);
    auto *child = reinterpret_cast<BPlusTreePage *>(child_page->GetData());
    SetChildParent(child_page, child, four_page->GetPageId(), locked_pages);
    buffer_pool_manager->UnpinPage(child_page_id, true);
  }
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::RemoveAt(int index) {
  if (index == 0) {
    return;
  } else {
    for (int i = index + 1; i < GetSize(); i++) {
      array_[i - 1] = array_[i];
    }
  }
  IncreaseSize(-1);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::DisplaceHead(BPlusTreeInternalPage *four_page, BPlusTreeInternalPage *parent,
                                                  int parent_index, BufferPoolManager *bpm,
                                                  const std::deque<Page *> *locked_pages) {
  int size = four_page->GetSize();
  // 父节点的Key下降到four_page的末尾，two_page的第1个Key上升到父节点,第0个Value移到four_page的末尾
  four_page->array_[size].first = parent->KeyAt(parent_index);
  four_page->array_[size].second = array_[0].second;
  four_page->IncreaseSize(1);
  parent->SetKeyAt(parent_index, array_[1].first);
  // two_page整体前移
  for (int i = 1; i < GetSize(); i++) {
    array_[i - 1] = array_[i];
  }
  IncreaseSize(-1);
  SetKeyAt(0, KeyType{});
  // 更新Value对应子节点的 parent_page_id_为four_page
  page_id_t child_page_id = four_page->array_[size].second;
  Page *child_page = bpm->FetchPage(child_page_id);
  auto *child = reinterpret_cast<BPlusTreePage *>(child_page->GetData());
  SetChildParent(child_page, child, four_page->GetPageId(), locked_pages);
  bpm->UnpinPage(child_page_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::DisplaceTail(BPlusTreeInternalPage *four_page, BPlusTreeInternalPage *parent,
                                                  int parent_index, BufferPoolManager *bpm,
                                                  const std::deque<Page *> *locked_pages) {
  // four_page整体后移
  for (int i = four_page->GetSize(); i > 0; i--) {
    four_page->array_[i] = four_page->array_[i - 1];
  }
  // 实际将父节点的Key下移给four_page，two_page的最后一个Key上升,Value给four_page
  four_page->SetKeyAt(0, KeyType{});
  four_page->SetValueAt(0, array_[GetSize() - 1].second);
  four_page->IncreaseSize(1);
  parent->SetKeyAt(parent_index, array_[GetSize() - 1].first);
  IncreaseSize(-1);
  // 更新Value对应子节点的 parent_page_id_为four_page
  page_id_t child_page_id = four_page->ValueAt(0);
  Page *child_page = bpm->FetchPage(child_page_id);
  auto *child = reinterpret_cast<BPlusTreePage *>(child_page->GetData());
  SetChildParent(child_page, child, four_page->GetPageId(), locked_pages);
  bpm->UnpinPage(child_page_id, true);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::DisplaceAll(BPlusTreeInternalPage *four_page, int parent_index,
                                                 BPlusTreeInternalPage *parent,
                                                 BufferPoolManager *buffer_pool_manager,
                                                 const std::deque<Page *> *locked_pages) {
  // 接受起点
  int start_index = four_page->GetSize();
  // 先插父节点的对应Key,右节点的Value，组成新KV对
  four_page->array_[start_index].first = parent->KeyAt(parent_index);
  four_page->array_[start_index].second = array_[0].second;
  // 开始移动
  for (int i = 1; i < GetSize(); i++) {
    four_page->array_[start_index + i] = array_[i];
  }
  // 更新大小
  four_page->IncreaseSize(GetSize());
  // 更新移动的Value对应子节点的 parent_page_id_为four_page的id
  for (int i = start_index; i < four_page->GetSize(); i++) {
    page_id_t child_page_id = four_page->ValueAt(i);
    Page *child_page = buffer_pool_manager->FetchPage(child_page_id);
    auto *child = reinterpret_cast<BPlusTreePage *>(child_page->GetData());
    SetChildParent(child_page, child, four_page->GetPageId(), locked_pages);
    buffer_pool_manager->UnpinPage(child_page_id, true);
  }
}

/*
 * Helper method to get/set the key associated with input "index"(a.k.a
 * array offset)
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::KeyAt(int index) const -> KeyType {
  KeyType key{};
  key = array_[index].first;
  return key;
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetKeyAt(int index, const KeyType &key) { array_[index].first = key; }

/*
 * Helper method to get the value associated with input "index"(a.k.a array
 * offset)
 */
INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueAt(int index) const -> ValueType { return array_[index].second; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetValueAt(int index, const ValueType &value) { array_[index].second = value; }

// valuetype for internalNode should be page id_t
template class BPlusTreeInternalPage<GenericKey<4>, page_id_t, GenericComparator<4>>;
template class BPlusTreeInternalPage<GenericKey<8>, page_id_t, GenericComparator<8>>;
template class BPlusTreeInternalPage<GenericKey<16>, page_id_t, GenericComparator<16>>;
template class BPlusTreeInternalPage<GenericKey<32>, page_id_t, GenericComparator<32>>;
template class BPlusTreeInternalPage<GenericKey<64>, page_id_t, GenericComparator<64>>;
}  // namespace bustub
