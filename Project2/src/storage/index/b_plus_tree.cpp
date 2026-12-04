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
auto BPLUSTREE_TYPE::FindLeaf(const KeyType &key) -> Page * {
  page_id_t cur_page_id = root_page_id_;
  Page *cur_page = buffer_pool_manager_->FetchPage(cur_page_id);
  auto *page = reinterpret_cast<BPlusTreePage *>(cur_page->GetData());
  while (!page->IsLeafPage()) {
    auto internal_page = reinterpret_cast<BPlusTreeInternalPage<KeyType, page_id_t, KeyComparator> *>(page);
    // 逐个比较
    int index = 1;
    while (index < internal_page->GetSize() && comparator_(internal_page->KeyAt(index), key) <= 0) {
      index++;
    }
    // value的序号比找到的key序号少1
    index--;

    page_id_t child_page_id = internal_page->ValueAt(index);
    Page *child_page = buffer_pool_manager_->FetchPage(child_page_id);
    // 释放当前页
    buffer_pool_manager_->UnpinPage(cur_page_id, false);

    cur_page_id = child_page_id;
    cur_page = child_page;
    page = reinterpret_cast<BPlusTreePage *>(cur_page->GetData());
  }
  // 返回叶子页面指针，调用此函数后要释放该页
  return cur_page;
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertIntoParent(page_id_t left_child_id, const KeyType &key, page_id_t right_child_id) {
  /*调用此函数时没有正在pin的页面*/
  // 1.若分裂发生在根，需要创建新根
  /*pin left_child_id*/
  Page *left_child_page = buffer_pool_manager_->FetchPage(left_child_id);
  auto *left_child = reinterpret_cast<BPlusTreePage *>(left_child_page->GetData());
  page_id_t parent_id = left_child->GetParentPageId();
  /*unpin left child_id*/
  buffer_pool_manager_->UnpinPage(left_child_id, false);
  if (parent_id == INVALID_PAGE_ID) {
    page_id_t new_root_id;
    /*pin new_root_id*/
    Page *new_root_page = buffer_pool_manager_->NewPage(&new_root_id);
    auto *root_page = reinterpret_cast<InternalPage *>(new_root_page->GetData());
    root_page->Init(new_root_id, INVALID_PAGE_ID, internal_max_size_);
    root_page->SetKeyAt(0, KeyType{});
    root_page->SetValueAt(0, left_child_id);
    root_page->SetKeyAt(1, key);
    root_page->SetValueAt(1, right_child_id);
    root_page->SetSize(2);
    // 更新左右节点的父指针
    /*pin left_child_id,right_child_id*/
    Page *l_child_page = buffer_pool_manager_->FetchPage(left_child_id);
    auto *l_child = reinterpret_cast<BPlusTreePage *>(l_child_page->GetData());
    l_child->SetParentPageId(new_root_id);
    // parent_id = l_child->GetParentPageId();
    buffer_pool_manager_->UnpinPage(left_child_id, true);
    Page *r_child_page = buffer_pool_manager_->FetchPage(right_child_id);
    auto *r_child = reinterpret_cast<BPlusTreePage *>(r_child_page->GetData());
    r_child->SetParentPageId(new_root_id);
    buffer_pool_manager_->UnpinPage(right_child_id, true);
    /*unpin left_child_id,right_child_id*/
    // 更新根节点id
    root_page_id_ = new_root_id;
    UpdateRootPageId(0);
    /*unpin new_root_id*/
    buffer_pool_manager_->UnpinPage(new_root_id, true);
    return;
  }
  // 2.直接向上插入
  /*pin parent_id*/
  Page *parent_page = buffer_pool_manager_->FetchPage(parent_id);
  auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());
  // 插入
  parent->insert(left_child_id, key, right_child_id);
  // 父节点溢出时继续分裂，递归向上
  if (parent->GetSize() > parent->GetMaxSize()) {
    page_id_t split_page_id;
    /*pin split_page_id*/
    Page *split_page = buffer_pool_manager_->NewPage(&split_page_id);
    auto *split_parent_page = reinterpret_cast<InternalPage *>(split_page->GetData());
    split_parent_page->Init(split_page_id, parent->GetParentPageId(), internal_max_size_);
    // 将一半的KV移动到新结点
    parent->DisplaceHalf(split_parent_page, buffer_pool_manager_);
    // 取新结点的第一个key以供向上提交，然后置为无效
    KeyType up_key = split_parent_page->KeyAt(0);
    split_parent_page->SetKeyAt(0, KeyType{});
    // 释放两个页面
    page_id_t parent_page_id = parent->GetPageId();
    buffer_pool_manager_->UnpinPage(parent_page_id, true);
    buffer_pool_manager_->UnpinPage(split_page_id, true);
    /*unpin parent_id,split_page_id*/
    // 将新结点的第1个KV向上移动
    InsertIntoParent(parent_page_id, up_key, split_page_id);
  } else {
    /*unpin parent_id*/
    buffer_pool_manager_->UnpinPage(parent_id, true);
  }
  /*此函数结束时没有处于pin的页面*/
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::RedistributeOrMerge(BPlusTreePage *node, Transaction *transaction) {
  /*此函数开始时node处于pin状态*/
  page_id_t node_id = node->GetPageId();
  // 递归调用时判断是否是根节点下溢,根节点只有一个KV对（Key无效的那一对）时降高
  if (node->IsRootPage() && !node->IsLeafPage() && node->GetSize() == 1) {
    auto *old_root = reinterpret_cast<InternalPage *>(node);
    page_id_t child_id = old_root->ValueAt(0);

    root_page_id_ = child_id;
    UpdateRootPageId(0);
    Page *child_page = buffer_pool_manager_->FetchPage(child_id);
    auto *child = reinterpret_cast<BPlusTreePage *>(child_page->GetData());
    child->SetParentPageId(INVALID_PAGE_ID);
    buffer_pool_manager_->UnpinPage(child_id, true);
    buffer_pool_manager_->UnpinPage(node_id, true);
    buffer_pool_manager_->DeletePage(node_id);

    return;
  }
  page_id_t parent_id = node->GetParentPageId();
  /*pin parent_id*/
  Page *parent_page = buffer_pool_manager_->FetchPage(parent_id);
  auto *parent = reinterpret_cast<InternalPage *>(parent_page->GetData());

  int index = parent->ValueIndex(node_id);
  // 找兄弟节点
  int sibling_index;
  if (index == 0) {
    sibling_index = 1;
  } else {
    sibling_index = index - 1;
  }
  page_id_t sibling_id = parent->ValueAt(sibling_index);
  /*pin sibling_id*/
  Page *sibling_page = buffer_pool_manager_->FetchPage(sibling_id);
  auto *sibling = reinterpret_cast<BPlusTreePage *>(sibling_page->GetData());
  // 1.兄弟节点可借
  if (sibling->GetSize() > sibling->GetMinSize()) {
    // redistribute
    Redistribute(node, sibling, parent, index, sibling_index);
    // 释放页面
    buffer_pool_manager_->UnpinPage(parent_id, true);
    buffer_pool_manager_->UnpinPage(sibling_id, true);
    buffer_pool_manager_->UnpinPage(node_id, true);
    /*unpin parent_id,sibling_id,node_id*/
  }
  // 2.兄弟节点不可借，需要合并
  else {
    /*unpin sibling_id,node_id*/
    buffer_pool_manager_->UnpinPage(sibling_id, false);
    buffer_pool_manager_->UnpinPage(node_id, true);
    // 不区分谁是兄弟节点，默认右向左合并
    int l = (index < sibling_index) ? index : sibling_index;
    /*pin right,left*/
    Page *l_page = buffer_pool_manager_->FetchPage(parent->ValueAt(l));
    Page *r_page = buffer_pool_manager_->FetchPage(parent->ValueAt(l + 1));
    auto *left = reinterpret_cast<BPlusTreePage *>(l_page->GetData());
    auto *right = reinterpret_cast<BPlusTreePage *>(r_page->GetData());
    // merge
    Merge(left, right, parent, l, transaction);
    /*unpin right,parent*/
    // buffer_pool_manager_->UnpinPage(parent_id, true);
    /*unpin left*/
    buffer_pool_manager_->UnpinPage(left->GetPageId(), true);
  }
  /*此函数结束时没有处于pin的页面*/
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Redistribute(BPlusTreePage *node, BPlusTreePage *sibling, InternalPage *parent, int index,
                                  int sibling_index) {
  if (node->IsLeafPage()) {
    // 对叶子节点的处理
    auto leaf_page = reinterpret_cast<LeafPage *>(node);
    auto leaf_sibling_page = reinterpret_cast<LeafPage *>(sibling);
    // 左借右，借第一个
    if (index < sibling_index) {
      leaf_sibling_page->DisplaceHead(leaf_page, parent, index + 1, comparator_);
    }
    // 右借左，借最后一个
    else {
      leaf_sibling_page->DisplaceTail(leaf_page, parent, index, comparator_);
    }
  } else {
    // 对内部节点的处理
    auto internal_page = reinterpret_cast<InternalPage *>(node);
    auto internal_sibling_page = reinterpret_cast<InternalPage *>(sibling);
    // 左借右，借第一个
    if (index < sibling_index) {
      internal_sibling_page->DisplaceHead(internal_page, parent, index + 1, buffer_pool_manager_);
    }
    // 右借左，借最后一个
    else {
      internal_sibling_page->DisplaceTail(internal_page, parent, index, buffer_pool_manager_);
    }
  }
}

INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Merge(BPlusTreePage *left_node, BPlusTreePage *right_node, InternalPage *parent, int left_index,
                           Transaction *transaction) {
  /*此函数调用时parent,left,right都处于pin状态*/
  if (left_node->IsLeafPage()) {
    // 叶子页面处理
    auto *left_leaf = reinterpret_cast<LeafPage *>(left_node);
    auto *right_leaf = reinterpret_cast<LeafPage *>(right_node);
    right_leaf->DisplaceAll(left_leaf);
  } else {
    // 内部页面处理
    auto *left_internal = reinterpret_cast<InternalPage *>(left_node);
    auto *right_internal = reinterpret_cast<InternalPage *>(right_node);
    // 注意参数：左节点、要下沉的父节点 Key 的下标（right 节点在父节点里的下标）、父节点本身、缓冲池
    right_internal->DisplaceAll(left_internal, left_index + 1, parent, buffer_pool_manager_);
  }
  // 删除父节点的对应KV对
  parent->RemoveAt(left_index + 1);
  // 释放并删除右节点
  page_id_t right_id = right_node->GetPageId();
  buffer_pool_manager_->UnpinPage(right_id, true);
  buffer_pool_manager_->DeletePage(right_id);
  // 父节点下溢则递归向上处理
  if (parent->GetSize() < parent->GetMinSize()) {
    RedistributeOrMerge(parent, transaction);
  } else {
    buffer_pool_manager_->UnpinPage(parent->GetPageId(), true);
  }
  /*此函数结束时left处于pin状态*/
}

/*
 * Helper function to decide whether current b+tree is empty
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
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
  if (IsEmpty()) {
    return false;
  }
  // 调用FindLeaf()递归查找，得到叶子页面
  Page *page = FindLeaf(key);
  auto leaf_page = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(page->GetData());
  // 在叶子结点中二分查找
  int index = leaf_page->BiSearch(key, comparator_);
  bool flag = false;

  if (index >= 0) {
    result->push_back(leaf_page->ValueAt(index));
    flag = true;
  }
  // 释放叶子页面
  buffer_pool_manager_->UnpinPage(leaf_page->GetPageId(), false);
  return flag;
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
  // 空树创建新结点
  if (IsEmpty()) {
    page_id_t new_page_id;
    Page *new_page = buffer_pool_manager_->NewPage(&new_page_id);
    auto *leaf_page = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(new_page->GetData());
    leaf_page->Init(new_page_id, INVALID_PAGE_ID, leaf_max_size_);
    leaf_page->insert(key, value, comparator_);
    root_page_id_ = new_page_id;
    UpdateRootPageId(1);
    buffer_pool_manager_->UnpinPage(new_page_id, true);
    return true;
  }
  Page *page = FindLeaf(key);
  auto leaf_page = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(page->GetData());
  int index = leaf_page->BiSearch(key, comparator_);
  // 找到返回false
  if (index >= 0) {
    buffer_pool_manager_->UnpinPage(leaf_page->GetPageId(), false);
    return false;
  }
  leaf_page->insert(key, value, comparator_);

  if (leaf_page->GetSize() > leaf_page->GetMaxSize()) {
    page_id_t split_page_id;
    Page *split_page = buffer_pool_manager_->NewPage(&split_page_id);
    auto *split_leaf_page = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(split_page->GetData());
    split_leaf_page->Init(split_page_id, leaf_page->GetParentPageId(), leaf_max_size_);
    // 将一半的KV移动到新结点
    leaf_page->DisplaceHalf(split_leaf_page);

    KeyType up_key = split_leaf_page->KeyAt(0);
    // 释放两个叶子页面
    page_id_t leaf_page_id = leaf_page->GetPageId();
    buffer_pool_manager_->UnpinPage(leaf_page_id, true);
    buffer_pool_manager_->UnpinPage(split_page_id, true);
    // 将新结点的第0个KV向上移动
    InsertIntoParent(leaf_page_id, up_key, split_page_id);
  } else {
    // 释放叶子页面
    buffer_pool_manager_->UnpinPage(leaf_page->GetPageId(), true);
  }
  return true;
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
  // 如果叶⼦结点中不存在对应的键，则删除失败，返回。
  if (IsEmpty()) {
    return;
  }
  Page *page = FindLeaf(key);
  auto leaf_page = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(page->GetData());
  int index = leaf_page->BiSearch(key, comparator_);
  if (index < 0) {
    buffer_pool_manager_->UnpinPage(leaf_page->GetPageId(), false);
    return;
  }
  // 找到后删除
  leaf_page->RemoveAt(index);
  // 删除后为空树，则清空树（即树只有一个叶子节点，且删除了唯一一个KV对）
  if (leaf_page->IsRootPage()) {
    page_id_t leaf_id = leaf_page->GetPageId();
    if (leaf_page->GetSize() == 0) {
      root_page_id_ = INVALID_PAGE_ID;
      UpdateRootPageId(0);
      buffer_pool_manager_->UnpinPage(leaf_id, true);
      buffer_pool_manager_->DeletePage(leaf_id);

    }
    // 叶子节点还有KV对则不清空树
    else {
      buffer_pool_manager_->UnpinPage(leaf_page->GetPageId(), true);
    }
    return;
  }
  // 处理重分配与合并逻辑
  if (leaf_page->GetSize() < leaf_page->GetMinSize()) {
    RedistributeOrMerge(leaf_page, transaction);
  } else {
    buffer_pool_manager_->UnpinPage(leaf_page->GetPageId(), true);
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
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

/*
 * Input parameter is low key, find the leaf page that contains the input key
 * first, then construct index iterator
 * @return : index iterator
 */
INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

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
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t { return root_page_id_; }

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
