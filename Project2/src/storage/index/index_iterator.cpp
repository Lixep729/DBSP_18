/**
 * index_iterator.cpp
 */
#include <cassert>
#include <stdexcept>

#include "storage/index/index_iterator.h"

namespace bustub {

/*
 * NOTE: you can change the destructor/constructor method here
 * set your own input parameters
 */
INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator() = default;

INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(Page *page, int index, BufferPoolManager *buffer_pool_manager,
                                  RestartFunction restart_function)
    : page_(page),
      index_(index),
      buffer_pool_manager_(buffer_pool_manager),
      restart_function_(std::move(restart_function)) {}

// 复制时重新获取当前页，让两个迭代器可以分别持有和释放自己的页面引用
INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(const INDEXITERATOR_TYPE &other)
    : index_(other.index_),
      buffer_pool_manager_(other.buffer_pool_manager_),
      restart_function_(other.restart_function_) {
  if (other.page_ != nullptr) {
    page_ = buffer_pool_manager_->FetchPage(other.page_->GetPageId());
    if (page_ == nullptr) {
      throw std::runtime_error("Failed to fetch a page while copying an index iterator");
    }
    page_->RLatch();
  }
}

// 移动时直接转交当前页，并清空旧对象，避免两个迭代器重复释放同一页
INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(INDEXITERATOR_TYPE &&other) noexcept
    : page_(other.page_),
      index_(other.index_),
      buffer_pool_manager_(other.buffer_pool_manager_),
      restart_function_(std::move(other.restart_function_)) {
  other.page_ = nullptr;
  other.index_ = 0;
  other.buffer_pool_manager_ = nullptr;
}

// 复制赋值前先释放旧页面，再为新状态获取独立的页面引用
INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator=(const INDEXITERATOR_TYPE &other) -> INDEXITERATOR_TYPE & {
  if (this != &other) {
    ReleasePage();
    index_ = other.index_;
    buffer_pool_manager_ = other.buffer_pool_manager_;
    restart_function_ = other.restart_function_;
    if (other.page_ != nullptr) {
      page_ = buffer_pool_manager_->FetchPage(other.page_->GetPageId());
      if (page_ == nullptr) {
        throw std::runtime_error("Failed to fetch a page while copying an index iterator");
      }
      page_->RLatch();
    }
  }
  return *this;
}

// 移动赋值会先释放自己的旧页面，再接管来源迭代器持有的页面
INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator=(INDEXITERATOR_TYPE &&other) noexcept -> INDEXITERATOR_TYPE & {
  if (this != &other) {
    ReleasePage();
    page_ = other.page_;
    index_ = other.index_;
    buffer_pool_manager_ = other.buffer_pool_manager_;
    restart_function_ = std::move(other.restart_function_);
    other.page_ = nullptr;
    other.index_ = 0;
    other.buffer_pool_manager_ = nullptr;
  }
  return *this;
}

INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::~IndexIterator() { ReleasePage(); }  // NOLINT

INDEX_TEMPLATE_ARGUMENTS
void INDEXITERATOR_TYPE::ReleasePage() {
  if (page_ != nullptr) {
    // 迭代器不再访问这页时，要同时释放读锁和缓冲池中的引用
    page_->RUnlatch();
    buffer_pool_manager_->UnpinPage(page_->GetPageId(), false);
    page_ = nullptr;
  }
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::IsEnd() const -> bool { return page_ == nullptr; }

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator*() -> const MappingType & {
  if (IsEnd()) {
    throw std::out_of_range("Cannot dereference the end index iterator");
  }
  auto *leaf = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(page_->GetData());
  assert(index_ >= 0 && index_ < leaf->GetSize());
  return leaf->GetItemAt(index_);
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator++() -> INDEXITERATOR_TYPE & {
  while (!IsEnd()) {
    auto *leaf = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(page_->GetData());
    if (index_ + 1 < leaf->GetSize()) {
      // 当前叶子页还有下一个键，只需要把位置往后移一格
      index_++;
      return *this;
    }

    if (leaf->GetSize() == 0 || !restart_function_) {
      ReleasePage();
      return *this;
    }

    KeyType last_key = leaf->KeyAt(leaf->GetSize() - 1);
    page_id_t next_page_id = leaf->GetNextPageId();
    if (next_page_id == INVALID_PAGE_ID) {
      ReleasePage();
      return *this;
    }

    Page *next_page = buffer_pool_manager_->FetchPage(next_page_id);
    if (next_page == nullptr) {
      throw std::runtime_error("Failed to fetch the next leaf page for an index iterator");
    }
    // 先放开当前页，再等待下一页，避免两个线程按相反顺序一直互相等锁
    ReleasePage();
    next_page->RLatch();
    auto *next_leaf = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(next_page->GetData());
    if (next_leaf->GetSize() > 0) {
      page_ = next_page;
      index_ = 0;
      return *this;
    }
    next_page->RUnlatch();
    buffer_pool_manager_->UnpinPage(next_page_id, false);

    // 下一页可能刚好被删除为空，重新从根查找最后读到的键之后的位置
    auto [restart_page, restart_index] = restart_function_(last_key, true);
    page_ = restart_page;
    index_ = restart_index;
    if (!IsEnd()) {
      auto *restart_leaf = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(page_->GetData());
      if (index_ < restart_leaf->GetSize()) {
        return *this;
      }
    }
  }
  return *this;
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator==(const INDEXITERATOR_TYPE &itr) const -> bool {
  if (page_ == nullptr || itr.page_ == nullptr) {
    return page_ == nullptr && itr.page_ == nullptr;
  }
  return page_->GetPageId() == itr.page_->GetPageId() && index_ == itr.index_;
}

INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator!=(const INDEXITERATOR_TYPE &itr) const -> bool { return !(*this == itr); }

template class IndexIterator<GenericKey<4>, RID, GenericComparator<4>>;

template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>>;

template class IndexIterator<GenericKey<16>, RID, GenericComparator<16>>;

template class IndexIterator<GenericKey<32>, RID, GenericComparator<32>>;

template class IndexIterator<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
