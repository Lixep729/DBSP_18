#include <algorithm>
#include <stdexcept>
#include <string>

#include "common/exception.h"
#include "common/logger.h"
#include "common/rid.h"
#include "storage/index/b_plus_tree.h"
#include "storage/page/header_page.h"

namespace bustub {
INDEX_TEMPLATE_ARGUMENTS
BPLUSTREE_TYPE::BPlusTree(std::string name, BufferPoolManager *buffer_pool_manager, const KeyComparator &comparator,
                          int leaf_max_size, int internal_max_size)
    : index_name_(std::move(name)),
      root_page_id_(INVALID_PAGE_ID),
      buffer_pool_manager_(buffer_pool_manager),
      comparator_(comparator),
      leaf_max_size_(leaf_max_size),
      internal_max_size_(internal_max_size) {}
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::FindLeaf(const KeyType &key, Transaction *transaction, bool write, bool for_insert) -> Page * {
  auto page_set = transaction->GetPageSet();
  page_set->clear();

  // 先锁住当前页，再去锁子页，避免另一个线程在查找过程中改动这条路径
  // 如果当前子页已经足够安全，后面的插入或删除不会让它继续分裂或变得太空，就可以释放更上层的锁
  while (true) {
    page_id_t root_id;
    {
      // 每轮重新读取根页，因为上一次尝试期间树的根可能已经改变
      std::lock_guard<std::mutex> guard(root_latch_);
      root_id = root_page_id_;
    }
    if (root_id == INVALID_PAGE_ID) {
      return nullptr;
    }

    Page *page = buffer_pool_manager_->FetchPage(root_id);
    if (page == nullptr) {
      throw std::runtime_error("Failed to fetch the B+ tree root page");
    }
    if (write) {
      page->WLatch();
    } else {
      page->RLatch();
    }

    bool root_is_current;
    {
      std::lock_guard<std::mutex> guard(root_latch_);
      root_is_current = root_page_id_ == root_id;
    }
    if (!root_is_current) {
      // 读到的根页已经过期了，先释放它，再从最新根页重新查找
      if (write) {
        page->WUnlatch();
      } else {
        page->RUnlatch();
      }
      buffer_pool_manager_->UnpinPage(root_id, false);
      continue;
    }
    transaction->AddIntoPageSet(page);

    auto *tree_page = reinterpret_cast<BPlusTreePage *>(page->GetData());
    while (!tree_page->IsLeafPage()) {
      auto *internal = reinterpret_cast<InternalPage *>(tree_page);
      int child_index = 0;
      while (child_index + 1 < internal->GetSize() && comparator_(key, internal->KeyAt(child_index + 1)) >= 0) {
        child_index++;
      }
      page_id_t child_id = internal->ValueAt(child_index);
      Page *child_page = buffer_pool_manager_->FetchPage(child_id);
      if (child_page == nullptr) {
        ReleasePageSet(transaction, write, false);
        throw std::runtime_error("Failed to fetch a B+ tree child page");
      }
      if (write) {
        child_page->WLatch();
      } else {
        child_page->RLatch();
      }
      transaction->AddIntoPageSet(child_page);

      auto *child_tree_page = reinterpret_cast<BPlusTreePage *>(child_page->GetData());
      bool child_is_safe = !write;
      if (write) {
        child_is_safe = for_insert ? child_tree_page->GetSize() < child_tree_page->GetMaxSize()
                                   : child_tree_page->GetSize() > child_tree_page->GetMinSize();
      }
      if (child_is_safe) {
        // 子页已经满足安全条件，祖先页不会再参与这次结构调整，所以可以先释放它们
        for (size_t i = 0; i + 1 < page_set->size(); i++) {
          Page *ancestor = page_set->at(i);
          if (write) {
            ancestor->WUnlatch();
          } else {
            ancestor->RUnlatch();
          }
          buffer_pool_manager_->UnpinPage(ancestor->GetPageId(), false);
        }
        page_set->clear();
        transaction->AddIntoPageSet(child_page);
      }
      page = child_page;
      tree_page = child_tree_page;
    }
    return page;
  }
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ReleasePageSet(Transaction *transaction, bool write, bool is_dirty) {
  auto page_set = transaction->GetPageSet();
  // PageSet 里保存了当前操作还在使用的页面
  // 这里统一释放这些页面的 latch 和 pin，避免操作结束后仍占用页面资源
  for (Page *page : *page_set) {
    if (page == nullptr) {
      continue;
    }
    if (write) {
      page->WUnlatch();
    } else {
      page->RUnlatch();
    }
    buffer_pool_manager_->UnpinPage(page->GetPageId(), is_dirty);
  }
  page_set->clear();
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Redistribute(BPlusTreePage *node, BPlusTreePage *sibling, InternalPage *parent, int index,
                                  int sibling_index, Transaction *transaction) {
  if (node->IsLeafPage()) {
    // 叶子页里存放真正的键值对，所以重分配时移动的是完整的键值对
    auto leaf_page = reinterpret_cast<LeafPage *>(node);
    auto leaf_sibling_page = reinterpret_cast<LeafPage *>(sibling);
    // 当前页在左边时，从右兄弟页取第一个键值对补到当前页
    if (index < sibling_index) {
      leaf_sibling_page->DisplaceHead(leaf_page, parent, index + 1, comparator_);
    }
    // 当前页在右边时，从左兄弟页取最后一个键值对补到当前页
    else {
      leaf_sibling_page->DisplaceTail(leaf_page, parent, index, comparator_);
    }
  } else {
    // 内部页存放的是子页指针和分隔键，借位时还要一起更新父页中的分隔键
    auto internal_page = reinterpret_cast<InternalPage *>(node);
    auto internal_sibling_page = reinterpret_cast<InternalPage *>(sibling);
    // 当前页在左边时，从右兄弟页借最左侧的子页指针
    if (index < sibling_index) {
      internal_sibling_page->DisplaceHead(internal_page, parent, index + 1, buffer_pool_manager_,
                                          transaction->GetPageSet().get());
    }
    // 当前页在右边时，从左兄弟页借最右侧的子页指针
    else {
      internal_sibling_page->DisplaceTail(internal_page, parent, index, buffer_pool_manager_,
                                          transaction->GetPageSet().get());
    }
  }
}

/*
 * Helper function to decide whether current b+tree is empty
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
  std::lock_guard<std::mutex> guard(root_latch_);
  if (root_page_id_ == INVALID_PAGE_ID) {
    return true;
  }
  return false;
}
/*****************************************************************************
 * SEARCH
 *****************************************************************************/
/*
 * Return the only value that associated with input key
 * This method is used for point query
 * @return : true means key exists
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result, Transaction *transaction) -> bool {
  Transaction local_transaction(0);
  Transaction *txn = transaction == nullptr ? &local_transaction : transaction;
  Page *page = FindLeaf(key, txn, false, false);
  if (page == nullptr) {
    return false;
  }
  auto *leaf_page = reinterpret_cast<LeafPage *>(page->GetData());
  int index = leaf_page->BiSearch(key, comparator_);
  bool found = index >= 0;
  if (found) {
    result->push_back(leaf_page->ValueAt(index));
  }
  ReleasePageSet(txn, false, false);
  return found;
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
/*
 * Insert constant key & value pair into b+ tree
 * if current tree is empty, start new tree, update root page id and insert
 * entry, otherwise insert into leaf page.
 * @return: since we only support unique key, if user try to insert duplicate
 * keys return false, otherwise return true.
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value, Transaction *transaction) -> bool {
  Transaction local_transaction(0);
  Transaction *txn = transaction == nullptr ? &local_transaction : transaction;
  auto page_set = txn->GetPageSet();
  page_set->clear();

  while (true) {
    bool created_root = false;
    {
      std::lock_guard<std::mutex> guard(root_latch_);
      if (root_page_id_ == INVALID_PAGE_ID) {
        // 根锁保证并发插入时只有一个线程负责创建第一张叶子页
        page_id_t new_page_id;
        Page *new_page = buffer_pool_manager_->NewPage(&new_page_id);
        if (new_page == nullptr) {
          throw std::runtime_error("Failed to allocate the first B+ tree leaf page");
        }
        new_page->WLatch();
        auto *leaf_page = reinterpret_cast<LeafPage *>(new_page->GetData());
        leaf_page->Init(new_page_id, INVALID_PAGE_ID, leaf_max_size_);
        leaf_page->insert(key, value, comparator_);
        root_page_id_ = new_page_id;
        UpdateRootPageId(1);
        new_page->WUnlatch();
        buffer_pool_manager_->UnpinPage(new_page_id, true);
        created_root = true;
      }
    }
    if (created_root) {
      return true;
    }

    Page *page = FindLeaf(key, txn, true, true);
    if (page == nullptr) {
      continue;
    }
    auto *leaf_page = reinterpret_cast<LeafPage *>(page->GetData());
    int index = leaf_page->BiSearch(key, comparator_);
    if (index >= 0) {
      ReleasePageSet(txn, true, false);
      return false;
    }

    leaf_page->insert(key, value, comparator_);
    if (leaf_page->GetSize() <= leaf_page->GetMaxSize()) {
      ReleasePageSet(txn, true, true);
      return true;
    }

    page_id_t right_page_id;
    Page *right_page = buffer_pool_manager_->NewPage(&right_page_id);
    if (right_page == nullptr) {
      ReleasePageSet(txn, true, true);
      throw std::runtime_error("Failed to allocate a B+ tree leaf page during split");
    }
    auto *right_leaf = reinterpret_cast<LeafPage *>(right_page->GetData());
    right_leaf->Init(right_page_id, leaf_page->GetParentPageId(), leaf_max_size_);
    // 插入后叶子页超过容量时，把右半部分搬到新页
    // 新页的第一个键会作为父页的分隔键，后续查找会用它选择左右子页
    leaf_page->DisplaceHalf(right_leaf);
    KeyType separator = right_leaf->KeyAt(0);

    Page *left_page = page;
    size_t node_index = page_set->size() - 1;
    while (true) {
      if (node_index == 0) {
        page_id_t new_root_id;
        Page *new_root_page = buffer_pool_manager_->NewPage(&new_root_id);
        if (new_root_page == nullptr) {
          ReleasePageSet(txn, true, true);
          buffer_pool_manager_->UnpinPage(right_page_id, true);
          throw std::runtime_error("Failed to allocate a B+ tree root page during split");
        }
        auto *new_root = reinterpret_cast<InternalPage *>(new_root_page->GetData());
        new_root->Init(new_root_id, INVALID_PAGE_ID, internal_max_size_);
        new_root->SetKeyAt(0, KeyType{});
        new_root->SetValueAt(0, left_page->GetPageId());
        new_root->SetKeyAt(1, separator);
        new_root->SetValueAt(1, right_page_id);
        new_root->SetSize(2);
        auto *left_tree_page = reinterpret_cast<BPlusTreePage *>(left_page->GetData());
        left_tree_page->SetParentPageId(new_root_id);
        auto *right_tree_page = reinterpret_cast<BPlusTreePage *>(right_page->GetData());
        right_tree_page->SetParentPageId(new_root_id);
        {
          // 新根准备好后再加锁发布编号，避免其他线程读到中间状态
          std::lock_guard<std::mutex> guard(root_latch_);
          root_page_id_ = new_root_id;
          UpdateRootPageId(0);
        }
        buffer_pool_manager_->UnpinPage(right_page_id, true);
        buffer_pool_manager_->UnpinPage(new_root_id, true);
        ReleasePageSet(txn, true, true);
        break;
      }

      Page *parent_page = page_set->at(node_index - 1);
      auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());
      parent->insert(left_page->GetPageId(), separator, right_page_id);
      buffer_pool_manager_->UnpinPage(right_page_id, true);

      if (parent->GetSize() <= parent->GetMaxSize()) {
        ReleasePageSet(txn, true, true);
        break;
      }

      page_id_t split_page_id;
      Page *split_page = buffer_pool_manager_->NewPage(&split_page_id);
      if (split_page == nullptr) {
        ReleasePageSet(txn, true, true);
        throw std::runtime_error("Failed to allocate a B+ tree internal page during split");
      }
      auto *split_internal = reinterpret_cast<InternalPage *>(split_page->GetData());
      split_internal->Init(split_page_id, parent->GetParentPageId(), internal_max_size_);
      parent->DisplaceHalf(split_internal, buffer_pool_manager_, page_set.get());
      separator = split_internal->KeyAt(0);
      split_internal->SetKeyAt(0, KeyType{});

      left_page = parent_page;
      right_page = split_page;
      right_page_id = split_page_id;
      node_index--;
    }
    return true;
  }
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
/*
 * Delete key & value pair associated with input key
 * If current tree is empty, return immediately.
 * If not, User needs to first find the right leaf page as deletion target, then
 * delete entry from leaf page. Remember to deal with redistribute or merge if
 * necessary.
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key, Transaction *transaction) {
  Transaction local_transaction(0);
  Transaction *txn = transaction == nullptr ? &local_transaction : transaction;
  auto page_set = txn->GetPageSet();
  page_set->clear();

  // 先记录沿途需要检查的兄弟页，等确认哪些页面会变空后再执行调整
  struct SiblingStep {
    size_t node_index;
    int node_child_index;
    int sibling_child_index;
    Page *sibling_page;
  };

  while (true) {
    Page *page = FindLeaf(key, txn, true, false);
    if (page == nullptr) {
      return;
    }
    auto *leaf_page = reinterpret_cast<LeafPage *>(page->GetData());
    int key_index = leaf_page->BiSearch(key, comparator_);
    if (key_index < 0) {
      ReleasePageSet(txn, true, false);
      return;
    }

    std::vector<SiblingStep> steps;
    size_t node_index = page_set->size() - 1;
    BPlusTreePage *node = leaf_page;
    bool node_will_underflow = !node->IsRootPage() && node->GetSize() - 1 < node->GetMinSize();
    while (node_will_underflow) {
      if (node_index == 0) {
        break;
      }
      auto *parent = reinterpret_cast<InternalPage *>(page_set->at(node_index - 1)->GetData());
      int child_index = parent->ValueIndex(node->GetPageId());
      int sibling_index = child_index == 0 ? 1 : child_index - 1;
      page_id_t sibling_id = parent->ValueAt(sibling_index);
      Page *sibling_page = buffer_pool_manager_->FetchPage(sibling_id);
      if (sibling_page == nullptr) {
        for (const auto &step : steps) {
          step.sibling_page->WUnlatch();
          buffer_pool_manager_->UnpinPage(step.sibling_page->GetPageId(), false);
        }
        ReleasePageSet(txn, true, false);
        throw std::runtime_error("Failed to fetch a B+ tree sibling page");
      }
      //先锁住兄弟页，确保检查容量以及后续借位或合并时不会被其他线程同时修改
      sibling_page->WLatch();
      steps.push_back({node_index, child_index, sibling_index, sibling_page});

      auto *sibling = reinterpret_cast<BPlusTreePage *>(sibling_page->GetData());
      if (sibling->GetSize() > sibling->GetMinSize()) {
        break;
      }

      node = parent;
      node_index--;
      if (node->IsRootPage() || node->GetSize() - 1 >= node->GetMinSize()) {
        break;
      }
      node_will_underflow = true;
    }

    leaf_page->RemoveAt(key_index);
    if (leaf_page->IsRootPage()) {
      page_id_t leaf_id = leaf_page->GetPageId();
      if (leaf_page->GetSize() == 0) {
        {
          std::lock_guard<std::mutex> guard(root_latch_);
          root_page_id_ = INVALID_PAGE_ID;
          UpdateRootPageId(0);
        }
        ReleasePageSet(txn, true, true);
        buffer_pool_manager_->DeletePage(leaf_id);
      } else {
        ReleasePageSet(txn, true, true);
      }
      return;
    }

    for (const auto &step : steps) {
      auto *current = reinterpret_cast<BPlusTreePage *>(page_set->at(step.node_index)->GetData());
      auto *parent = reinterpret_cast<InternalPage *>(page_set->at(step.node_index - 1)->GetData());
      auto *sibling = reinterpret_cast<BPlusTreePage *>(step.sibling_page->GetData());
      if (sibling->GetSize() > sibling->GetMinSize()) {
        Redistribute(current, sibling, parent, step.node_child_index, step.sibling_child_index, txn);
        step.sibling_page->WUnlatch();
        buffer_pool_manager_->UnpinPage(step.sibling_page->GetPageId(), true);
        break;
      }

      BPlusTreePage *left = step.node_child_index < step.sibling_child_index ? current : sibling;
      BPlusTreePage *right = step.node_child_index < step.sibling_child_index ? sibling : current;
      int right_child_index = std::max(step.node_child_index, step.sibling_child_index);
      if (left->IsLeafPage()) {
        reinterpret_cast<LeafPage *>(right)->DisplaceAll(reinterpret_cast<LeafPage *>(left));
      } else {
        reinterpret_cast<InternalPage *>(right)->DisplaceAll(reinterpret_cast<InternalPage *>(left), right_child_index,
                                                             parent, buffer_pool_manager_, page_set.get());
      }
      parent->RemoveAt(right_child_index);

      page_id_t right_id = right->GetPageId();
      Page *right_buffer_page = nullptr;
      // 右页可能也在页面集合中，先从集合移除，避免结束时重复释放
      for (size_t i = 0; i < page_set->size(); i++) {
        if (page_set->at(i) != nullptr && page_set->at(i)->GetPageId() == right_id) {
          right_buffer_page = page_set->at(i);
          page_set->at(i) = nullptr;
          break;
        }
      }
      if (right_buffer_page == nullptr) {
        right_buffer_page = step.sibling_page;
      }
      right_buffer_page->WUnlatch();
      buffer_pool_manager_->UnpinPage(right_id, true);
      txn->AddIntoDeletedPageSet(right_id);
      buffer_pool_manager_->DeletePage(right_id);

      Page *external_left_page = nullptr;
      if (left == sibling) {
        external_left_page = step.sibling_page;
      }

      if (parent->IsRootPage() && parent->GetSize() == 1) {
        page_id_t new_root_id = parent->ValueAt(0);
        left->SetParentPageId(INVALID_PAGE_ID);
        {
          std::lock_guard<std::mutex> guard(root_latch_);
          root_page_id_ = new_root_id;
          UpdateRootPageId(0);
        }
        Page *old_root_page = page_set->at(step.node_index - 1);
        page_set->at(step.node_index - 1) = nullptr;
        old_root_page->WUnlatch();
        buffer_pool_manager_->UnpinPage(old_root_page->GetPageId(), true);
        txn->AddIntoDeletedPageSet(old_root_page->GetPageId());
        buffer_pool_manager_->DeletePage(old_root_page->GetPageId());
        if (external_left_page != nullptr) {
          external_left_page->WUnlatch();
          buffer_pool_manager_->UnpinPage(external_left_page->GetPageId(), true);
        }
        break;
      }

      if (external_left_page != nullptr) {
        external_left_page->WUnlatch();
        buffer_pool_manager_->UnpinPage(external_left_page->GetPageId(), true);
      }
      if (parent->GetSize() >= parent->GetMinSize()) {
        break;
      }
    }
    ReleasePageSet(txn, true, true);
    return;
  }
}

/*****************************************************************************
 * INDEX ITERATOR
 *****************************************************************************/
/*
 * Input parameter is void, find the leftmost leaf page first, then construct
 * index iterator
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE {
  auto restart_function = [this](const KeyType &resume_key, bool exclusive) {
    return GetIteratorPosition(resume_key, exclusive);
  };
  page_id_t root_id;
  {
    std::lock_guard<std::mutex> guard(root_latch_);
    root_id = root_page_id_;
  }
  while (root_id != INVALID_PAGE_ID) {
    Page *page = buffer_pool_manager_->FetchPage(root_id);
    if (page == nullptr) {
      throw std::runtime_error("Failed to fetch the B+ tree root page for an iterator");
    }
    page->RLatch();
    bool is_current_root;
    {
      //加锁后重新确认根页没有被并发操作替换
      std::lock_guard<std::mutex> guard(root_latch_);
      is_current_root = root_page_id_ == root_id;
      if (!is_current_root) {
        root_id = root_page_id_;
      }
    }
    if (!is_current_root) {
      page->RUnlatch();
      buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
      continue;
    }
    auto *tree_page = reinterpret_cast<BPlusTreePage *>(page->GetData());
    while (!tree_page->IsLeafPage()) {
      auto *internal = reinterpret_cast<InternalPage *>(tree_page);
      // 沿每个内部页最左边的孩子向下走，找到第一张叶子页
      Page *child = buffer_pool_manager_->FetchPage(internal->ValueAt(0));
      if (child == nullptr) {
        page->RUnlatch();
        buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
        throw std::runtime_error("Failed to fetch a B+ tree child page for an iterator");
      }
      child->RLatch();
      page->RUnlatch();
      buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
      page = child;
      tree_page = reinterpret_cast<BPlusTreePage *>(page->GetData());
    }
    auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
    if (leaf->GetSize() == 0) {
      page->RUnlatch();
      buffer_pool_manager_->UnpinPage(page->GetPageId(), false);
      return End();
    }
    return INDEXITERATOR_TYPE(page, 0, buffer_pool_manager_, restart_function);
  }
  return End();
}

/*
 * Input parameter is low key, find the leaf page that contains the input key
 * first, then construct index iterator
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE {
  auto restart_function = [this](const KeyType &resume_key, bool exclusive) {
    return GetIteratorPosition(resume_key, exclusive);
  };
  Transaction transaction(0);
  Page *page = FindLeaf(key, &transaction, false, false);
  if (page == nullptr) {
    return End();
  }
  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  int index = 0;
  while (index < leaf->GetSize() && comparator_(leaf->KeyAt(index), key) < 0) {
    index++;
  }
  //迭代器会继续使用这个叶子页，所以这里把它交给迭代器管理
  transaction.GetPageSet()->clear();
  if (index < leaf->GetSize()) {
    return INDEXITERATOR_TYPE(page, index, buffer_pool_manager_, restart_function);
  }
  INDEXITERATOR_TYPE iterator(page, index, buffer_pool_manager_, restart_function);
  ++iterator;
  return iterator;
}

INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetIteratorPosition(const KeyType &key, bool exclusive) -> std::pair<Page *, int> {
  Transaction transaction(0);
  Page *page = FindLeaf(key, &transaction, false, false);
  if (page == nullptr) {
    return {nullptr, 0};
  }
  auto *leaf = reinterpret_cast<LeafPage *>(page->GetData());
  int index = 0;
  // exclusive 为 true时跳过相同的键，用于从上次读到的位置之后继续扫描
  while (index < leaf->GetSize()) {
    int comparison = comparator_(leaf->KeyAt(index), key);
    if (comparison > 0 || (!exclusive && comparison == 0)) {
      break;
    }
    index++;
  }
  // 这个页面由迭代器继续持有
  transaction.GetPageSet()->clear();
  return {page, index};
}

/*
 * Input parameter is void, construct an index iterator representing the end
 * of the key/value pair in the leaf node
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

/**
 * @return Page id of the root of this tree
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t {
  std::lock_guard<std::mutex> guard(root_latch_);
  return root_page_id_;
}

/*****************************************************************************
 * UTILITIES AND DEBUG
 *****************************************************************************/
/*
 * Update/Insert root page id in header page(where page_id = 0, header_page is
 * defined under include/page/header_page.h)
 * Call this method everytime root page id is changed.
 * @parameter: insert_record      default value is false. When set to true,
 * insert a record <index_name, root_page_id> into header page instead of
 * updating it.
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::UpdateRootPageId(int insert_record) {
  auto *header_page = static_cast<HeaderPage *>(buffer_pool_manager_->FetchPage(HEADER_PAGE_ID));
  if (insert_record != 0) {
    // create a new record<index_name + root_page_id> in header_page
    header_page->InsertRecord(index_name_, root_page_id_);
  } else {
    // update root_page_id in header_page
    header_page->UpdateRecord(index_name_, root_page_id_);
  }
  buffer_pool_manager_->UnpinPage(HEADER_PAGE_ID, true);
}

/*
 * This method is used for test only
 * Read data from file and insert one by one
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertFromFile(const std::string &file_name, Transaction *transaction) {
  int64_t key;
  std::ifstream input(file_name);
  while (input) {
    input >> key;

    KeyType index_key;
    index_key.SetFromInteger(key);
    RID rid(key);
    Insert(index_key, rid, transaction);
  }
}
/*
 * This method is used for test only
 * Read data from file and remove one by one
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::RemoveFromFile(const std::string &file_name, Transaction *transaction) {
  int64_t key;
  std::ifstream input(file_name);
  while (input) {
    input >> key;
    KeyType index_key;
    index_key.SetFromInteger(key);
    Remove(index_key, transaction);
  }
}

/**
 * This method is used for debug only, You don't need to modify
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Draw(BufferPoolManager *bpm, const std::string &outf) {
  if (IsEmpty()) {
    LOG_WARN("Draw an empty tree");
    return;
  }
  std::ofstream out(outf);
  out << "digraph G {" << std::endl;
  ToGraph(reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(root_page_id_)->GetData()), bpm, out);
  out << "}" << std::endl;
  out.flush();
  out.close();
}

/**
 * This method is used for debug only, You don't need to modify
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Print(BufferPoolManager *bpm) {
  if (IsEmpty()) {
    LOG_WARN("Print an empty tree");
    return;
  }
  ToString(reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(root_page_id_)->GetData()), bpm);
}

/**
 * This method is used for debug only, You don't need to modify
 * @tparam KeyType
 * @tparam ValueType
 * @tparam KeyComparator
 * @param page
 * @param bpm
 * @param out
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ToGraph(BPlusTreePage *page, BufferPoolManager *bpm, std::ofstream &out) const {
  std::string leaf_prefix("LEAF_");
  std::string internal_prefix("INT_");
  if (page->IsLeafPage()) {
    auto *leaf = reinterpret_cast<LeafPage *>(page);
    // Print node name
    out << leaf_prefix << leaf->GetPageId();
    // Print node properties
    out << "[shape=plain color=green ";
    // Print data of the node
    out << "label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" CELLPADDING=\"4\">\n";
    // Print data
    out << "<TR><TD COLSPAN=\"" << leaf->GetSize() << "\">P=" << leaf->GetPageId() << "</TD></TR>\n";
    out << "<TR><TD COLSPAN=\"" << leaf->GetSize() << "\">"
        << "max_size=" << leaf->GetMaxSize() << ",min_size=" << leaf->GetMinSize() << ",size=" << leaf->GetSize()
        << "</TD></TR>\n";
    out << "<TR>";
    for (int i = 0; i < leaf->GetSize(); i++) {
      out << "<TD>" << leaf->KeyAt(i) << "</TD>\n";
    }
    out << "</TR>";
    // Print table end
    out << "</TABLE>>];\n";
    // Print Leaf node link if there is a next page
    if (leaf->GetNextPageId() != INVALID_PAGE_ID) {
      out << leaf_prefix << leaf->GetPageId() << " -> " << leaf_prefix << leaf->GetNextPageId() << ";\n";
      out << "{rank=same " << leaf_prefix << leaf->GetPageId() << " " << leaf_prefix << leaf->GetNextPageId() << "};\n";
    }

    // Print parent links if there is a parent
    if (leaf->GetParentPageId() != INVALID_PAGE_ID) {
      out << internal_prefix << leaf->GetParentPageId() << ":p" << leaf->GetPageId() << " -> " << leaf_prefix
          << leaf->GetPageId() << ";\n";
    }
  } else {
    auto *inner = reinterpret_cast<InternalPage *>(page);
    // Print node name
    out << internal_prefix << inner->GetPageId();
    // Print node properties
    out << "[shape=plain color=pink ";  // why not?
    // Print data of the node
    out << "label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" CELLPADDING=\"4\">\n";
    // Print data
    out << "<TR><TD COLSPAN=\"" << inner->GetSize() << "\">P=" << inner->GetPageId() << "</TD></TR>\n";
    out << "<TR><TD COLSPAN=\"" << inner->GetSize() << "\">"
        << "max_size=" << inner->GetMaxSize() << ",min_size=" << inner->GetMinSize() << ",size=" << inner->GetSize()
        << "</TD></TR>\n";
    out << "<TR>";
    for (int i = 0; i < inner->GetSize(); i++) {
      out << "<TD PORT=\"p" << inner->ValueAt(i) << "\">";
      if (i > 0) {
        out << inner->KeyAt(i);
      } else {
        out << " ";
      }
      out << "</TD>\n";
    }
    out << "</TR>";
    // Print table end
    out << "</TABLE>>];\n";
    // Print Parent link
    if (inner->GetParentPageId() != INVALID_PAGE_ID) {
      out << internal_prefix << inner->GetParentPageId() << ":p" << inner->GetPageId() << " -> " << internal_prefix
          << inner->GetPageId() << ";\n";
    }
    // Print leaves
    for (int i = 0; i < inner->GetSize(); i++) {
      auto child_page = reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(inner->ValueAt(i))->GetData());
      ToGraph(child_page, bpm, out);
      if (i > 0) {
        auto sibling_page = reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(inner->ValueAt(i - 1))->GetData());
        if (!sibling_page->IsLeafPage() && !child_page->IsLeafPage()) {
          out << "{rank=same " << internal_prefix << sibling_page->GetPageId() << " " << internal_prefix
              << child_page->GetPageId() << "};\n";
        }
        bpm->UnpinPage(sibling_page->GetPageId(), false);
      }
    }
  }
  bpm->UnpinPage(page->GetPageId(), false);
}

/**
 * This function is for debug only, you don't need to modify
 * @tparam KeyType
 * @tparam ValueType
 * @tparam KeyComparator
 * @param page
 * @param bpm
 */
INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ToString(BPlusTreePage *page, BufferPoolManager *bpm) const {
  if (page->IsLeafPage()) {
    auto *leaf = reinterpret_cast<LeafPage *>(page);
    std::cout << "Leaf Page: " << leaf->GetPageId() << " parent: " << leaf->GetParentPageId()
              << " next: " << leaf->GetNextPageId() << std::endl;
    for (int i = 0; i < leaf->GetSize(); i++) {
      std::cout << leaf->KeyAt(i) << ",";
    }
    std::cout << std::endl;
    std::cout << std::endl;
  } else {
    auto *internal = reinterpret_cast<InternalPage *>(page);
    std::cout << "Internal Page: " << internal->GetPageId() << " parent: " << internal->GetParentPageId() << std::endl;
    for (int i = 0; i < internal->GetSize(); i++) {
      std::cout << internal->KeyAt(i) << ": " << internal->ValueAt(i) << ",";
    }
    std::cout << std::endl;
    std::cout << std::endl;
    for (int i = 0; i < internal->GetSize(); i++) {
      ToString(reinterpret_cast<BPlusTreePage *>(bpm->FetchPage(internal->ValueAt(i))->GetData()), bpm);
    }
  }
  bpm->UnpinPage(page->GetPageId(), false);
}

template class BPlusTree<GenericKey<4>, RID, GenericComparator<4>>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTree<GenericKey<16>, RID, GenericComparator<16>>;
template class BPlusTree<GenericKey<32>, RID, GenericComparator<32>>;
template class BPlusTree<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
