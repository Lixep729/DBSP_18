//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree_sequential_scale_test.cpp
//
//===----------------------------------------------------------------------===//

#include <cstdint>
#include <cstdio>

#include "buffer/buffer_pool_manager_instance.h"
#include "gtest/gtest.h"
#include "storage/index/b_plus_tree.h"
#include "test_util.h"  // NOLINT

namespace bustub {

TEST(BPlusTreeSequentialScaleTest, InsertAscendingAndScan) {
  auto key_schema = ParseCreateStatement("a bigint");
  GenericComparator<8> comparator(key_schema.get());

  auto *disk_manager = new DiskManager("test.db");
  auto *bpm = new BufferPoolManagerInstance(5, disk_manager);
  BPlusTree<GenericKey<8>, RID, GenericComparator<8>> tree("foo_pk", bpm, comparator);
  auto *transaction = new Transaction(0);

  page_id_t page_id;
  auto header_page = bpm->NewPage(&page_id);
  if (header_page == nullptr) {
    ADD_FAILURE() << "Failed to allocate the header page";
    delete transaction;
    delete bpm;
    delete disk_manager;
    return;
  }
  constexpr int64_t scale = 10000;
  GenericKey<8> index_key;
  RID rid;

  // 按升序插入会反复填满最右侧叶子页，可以检查连续分裂是否正常
  for (int64_t key = 1; key <= scale; key++) {
    index_key.SetFromInteger(key);
    rid.Set(0, static_cast<uint32_t>(key));
    EXPECT_TRUE(tree.Insert(index_key, rid, transaction));
  }

  // 从头扫描所有叶子页，确认分裂后链表仍按键的顺序连接
  int64_t expected_key = 1;
  for (auto iterator = tree.Begin(); iterator != tree.End(); ++iterator) {
    if (expected_key > scale) {
      ADD_FAILURE() << "The index contains more entries than expected";
      break;
    }
    const auto &location = (*iterator).second;
    EXPECT_EQ(location.GetPageId(), 0);
    EXPECT_EQ(location.GetSlotNum(), expected_key);
    expected_key++;
  }
  EXPECT_EQ(expected_key, scale + 1);

  bpm->UnpinPage(HEADER_PAGE_ID, true);
  delete transaction;
  delete disk_manager;
  delete bpm;
  remove("test.db");
  remove("test.log");
}

}  // namespace bustub
