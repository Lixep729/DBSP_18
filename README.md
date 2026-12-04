# DBSP_18：Project 1 & Project 2

## 两次作业总结

Project 1 实现数据库缓冲池的基础组件，包括可扩展哈希表、LRU-K 页面替换器和缓冲池管理器。Project 2 在此基础上实现 B+ 树索引，并进一步加入并发页面保护和索引迭代器。

- **Project 1：** 管理内存中的数据库页面，负责页面查找、缓存、淘汰和刷盘。
- **Project 2：** 管理有序索引页面，支持 B+ 树查找、插入、删除、并发访问和范围遍历。

两个项目分别覆盖了数据库存储层中的缓冲池管理和索引结构，是从页面缓存到索引操作的连续实践。

## Project 1

### 作业概述

本仓库完成了Project 1。老师提供的初始作业代码提供了需要实现的头文件接口、成员变量和测试框架。本组在这份初始代码基础上完成三部分功能，并使用项目提供的测试程序进行验证。

Project 1 的主要目标是实现数据库缓冲池相关的关键数据结构：

- 使用可扩展哈希表维护页面标识符到缓冲池帧编号的映射。
- 使用 LRU-K Replacer 对可淘汰页面帧进行淘汰决策。
- 使用 Buffer Pool Manager Instance 协调页面获取、释放、刷盘和淘汰过程。

### 分工

- 李先铃负责 Extendible Hash Table（可扩展哈希表）和 LRU-K Replacer（LRU-K 页替换算法）。
- 郑杰负责 Buffer Pool Manager Instance（缓冲池管理器实例）。

三部分共同构成完整的缓冲池页面管理流程：缓冲池接收页面请求，哈希表查找或记录“页面号到帧编号”的映射，LRU-K 根据页面访问历史决定淘汰顺序。

### 我们完成的工作

#### 1. Extendible Hash Table

在老师提供的 `extendible_hash_table.h` 接口基础上，实现了 `extendible_hash_table.cpp` 中的核心功能：

- 实现根据哈希值查找键值。
- 实现键值插入，并在重复插入已有键时更新对应值，避免创建重复桶。
- 实现删除键值，并保持剩余目录项结构正确。
- 实现全局深度和局部深度的查询。
- 桶容量达到上限且局部深度小于全局深度时，对桶进行分裂，并重新分配桶中的键值。
- 桶的局部深度等于全局深度时，先将目录容量扩展两倍，再进行桶分裂。
- 分裂后更新目录中指向新旧桶的索引，使相同哈希前缀继续共享桶，不同哈希前缀指向对应桶。
- 使用互斥锁保护目录、桶和深度等共享数据结构，保证并发访问安全。

#### 2. LRU-K Replacer

在老师提供的接口基础上，修改了 `lru_k_replacer.h` 和 `lru_k_replacer.cpp`：

- 为每个帧记录最近最多 K 次访问的时间戳。
- 将帧分为可淘汰和不可淘汰两类，不可淘汰帧不会被淘汰。
- 实现页面或帧被 PIN 时的不可淘汰状态设置，以及 UNPIN 后的可淘汰状态设置。
- 实现淘汰候选帧的选择：
  - 访问次数不足 K 次的帧具有无穷大的 backward K-distance，优先淘汰。
  - 多个无穷距离候选帧按照最早访问时间选择。
  - 达到 K 次访问的帧比较第 K 近访问时间，第 K 近访问时间更早的帧更优先淘汰。
- 实现淘汰成功后的帧信息清理，以及可淘汰帧数量的维护。
- 实现移除指定帧并清除其访问历史。
- 使用互斥锁保护访问历史、淘汰状态和帧集合等共享数据，支持并发调用。

#### 3. Buffer Pool Manager Instance

在老师提供的接口基础上，完成了 `buffer_pool_manager_instance.cpp` 的主要功能：

- 接收页面号和页标识符，按需查找、加载或淘汰页面。
- 维护 Page ID 到 Frame ID 的映射，并与可扩展哈希表配合工作。
- 实现页面获取和释放，包括 PIN 和 UNPIN 状态更新。
- 实现脏页标记与刷盘逻辑。
- 实现指定页面的刷新到磁盘。
- 实现所有脏页刷新到磁盘。
- 实现新页面创建以及无空闲帧时的页面淘汰。
- 实现指定页面删除，并同步更新页表和替换器状态。
- 在需要淘汰时调用 LRU-K Replacer，并保证帧未被引用时才允许淘汰。

### 重要代码展示

#### 可扩展哈希表：目录扩展与桶分裂

目标桶的局部深度追上全局深度时，目录扩展为原来的两倍。随后使用新增的一位哈希值把原桶内容分配到两个新桶。

来源：[extendible_hash_table.cpp](Project1/src/container/hash/extendible_hash_table.cpp)

```cpp
if (target_bucket->GetDepth() == GetGlobalDepthInternal()) {
  global_depth_++;
  int capacity = dir_.size();
  dir_.resize(capacity << 1);
  for (int i = 0; i < capacity; i++) {
    dir_[i + capacity] = dir_[i];
  }
}

int mask = 1 << target_bucket->GetDepth();
```

#### LRU-K：选择优先淘汰的页面帧

访问次数还没达到 K 次的帧具有无穷大的 backward K-distance，因此先于已达到 K 次的帧被淘汰。同一类候选再比较最早的相关访问时间。

来源：[lru_k_replacer.cpp](Project1/src/buffer/lru_k_replacer.cpp)

```cpp
const bool candidate_is_infinite = candidate_history.size() < k_;
const bool victim_is_infinite = victim_history.size() < k_;

if (candidate_is_infinite != victim_is_infinite) {
  if (candidate_is_infinite) {
    victim = it;
  }
  continue;
}
if (candidate_history.front() < victim_history.front()) {
  victim = it;
}
```

#### 缓冲池：命中页面时更新引用状态

页表命中时不需要重新读盘，但需要增加 pin count、记录访问历史，并暂时禁止替换器淘汰这个页面。

来源：[buffer_pool_manager_instance.cpp](Project1/src/buffer/buffer_pool_manager_instance.cpp)

```cpp
if (page_table_->Find(page_id, frame_id)) {
  pages_[frame_id].pin_count_++;
  replacer_->RecordAccess(frame_id);
  replacer_->SetEvictable(frame_id, false);
  return &pages_[frame_id];
}
```

### 并发与线程安全

本项目涉及多个线程同时访问可扩展哈希表、LRU-K 替换器和缓冲池内部状态，因此共享数据结构都受互斥锁保护。实现中使用 C++17 的标准互斥锁或 `std::scoped_lock`，避免多个线程同时修改桶、目录、帧状态、访问历史和页面映射等数据。

### 测试与验证

项目使用官方测试和并发测试验证实现，已通过：

- LRU-K Replacer：4/4 项测试通过。
- Extendible Hash Table：12/12 项测试通过。
- Buffer Pool Manager Instance：13/13 项测试通过。
- 格式检查和代码修改差异检查通过。

测试入口脚本为 `Project1/p1_test.sh`。构建并运行测试的命令为：

```bash
make format
make extendible_hash_table_test
make lru_k_replacer_test
make buffer_pool_manager_instance_test
./test/extendible_hash_table_test
./test/lru_k_replacer_test
./test/buffer_pool_manager_instance_test
```

脚本还会执行 Lint 检查 `make check-lint` 和 P1 静态检查 `make check-clang-tidy-p1`。

三组测试截图保存在 `Project1/screenshots/`：

- `lru_k_replacer_test.png`
- ![lru_k_replacer_test](Project1/screenshots/lru_k_replacer_test.png)
- `extendible_hash_table_test.png`
- ![extendible_hash_table_test](Project1/screenshots/extendible_hash_table_test.png)
- `buffer_pool_manager_instance_test.png`
- ![buffer_pool_manager_instance_test](Project1/screenshots/buffer_pool_manager_instance_test.png)

### 提交说明

`Project1/` 是完整的开发和测试工程，包含源码、测试、构建配置、第三方依赖、测试脚本和截图。

`project1-submission.zip` 是最终提交包，包含实验要求的 6 个代码文件和测试截图。

## Project 2

### 作业概述

Project 2 的目标是实现支持查找、插入、删除和范围扫描的 B+ 树索引。老师提供的初始代码包含页面和索引接口以及测试框架，本组在此基础上完成 B+ 树功能并验证并发操作。

### 分工

- 郑杰负责 Checkpoint 1，完成 B+ 树内部页、叶子页和基础树操作。
- 李先铃负责 Checkpoint 2，完成并发控制、索引迭代器及相关测试。

### 我们完成的工作

#### 1. B+ 树页面与基础操作

- 内部页保存分隔键和子页编号，叶子页保存键值对并通过链表连接。
- 实现键值查找、插入、删除，以及页面分裂、借位和合并。
- 插入或删除后更新相关页面和父页面中的分隔键。

#### 2. 并发控制

- 查找路径采用 latch crabbing：先锁住子页，再判断祖先页是否还需要保留锁。
- 使用根页锁保护根页编号的读取和更新，避免并发创建、分裂或收缩根页时读到过期状态。
- 删除前先锁住需要检查的兄弟页，保护后续借位或合并操作。
- 统一管理事务中持有页面的 latch 和 pin，操作结束时释放页面资源。

#### 3. 索引迭代器与规模测试

- 实现 `Begin()`、`Begin(key)` 和 `End()`，支持从最左侧叶子页或指定键开始扫描。
- 迭代器沿叶子页链表前进，并在页面变空时重新定位到上次读到的键之后。
- 迭代器复制、移动、析构和切换叶子页时正确管理页面的读锁和 pin。
- 额外添加 `b_plus_tree_sequential_scale_test`，这不是实验要求必须实现的功能。老师提供的原始 Project 2 代码没有对应的测试源文件，但 `p2_test.sh` 会构建并运行这个目标，因此补充了测试。它按升序插入 10,000 个键后再顺序扫描，用来检查连续分裂和叶子页链表是否正确。

### 重要代码展示

#### B+ 树内部页：插入分隔键

内部页先找到左侧子页的位置，再向后移动后续项目，为分裂产生的新键和新子页指针腾出位置。

来源：[b_plus_tree_internal_page.cpp](Project2/src/storage/page/b_plus_tree_internal_page.cpp)

```cpp
int i = ValueIndex(value);
int j = GetSize() - 1;
for (; j > i; j--) {
  array_[j + 1] = array_[j];
}
array_[i + 1].first = split_key;
array_[i + 1].second = split_value;
IncreaseSize(1);
```

#### B+ 树叶子页：分裂并维护链表

叶子页分裂时把后半部分键值对复制到新页，再调整两页大小和后继指针，保持叶子页链表顺序。

来源：[b_plus_tree_leaf_page.cpp](Project2/src/storage/page/b_plus_tree_leaf_page.cpp)

```cpp
int mid = GetSize() / 2;
int n = GetSize() - mid;
for (int i = 0; i < n; i++) {
  four_page->array_[i] = array_[mid + i];
}
four_page->SetSize(n);
SetSize(mid);
four_page->SetNextPageId(GetNextPageId());
SetNextPageId(four_page->GetPageId());
```

#### 并发查找：确认子页安全后释放祖先页

写操作根据当前子页是否可能继续分裂或下溢来判断安全性。子页安全后，祖先页不再影响这次结构调整，可以释放祖先页的 latch 和 pin。

来源：[b_plus_tree.cpp](Project2/src/storage/index/b_plus_tree.cpp)

```cpp
bool child_is_safe = !write;
if (write) {
  child_is_safe = for_insert ? child_tree_page->GetSize() < child_tree_page->GetMaxSize()
                             : child_tree_page->GetSize() > child_tree_page->GetMinSize();
}
if (child_is_safe) {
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
```

#### 索引迭代器：跨叶子页继续扫描

当前叶子页读完后，迭代器沿叶子页链表切换到下一页。如果下一页已经变空，则从上次读到的键之后重新定位。

来源：[index_iterator.cpp](Project2/src/storage/index/index_iterator.cpp)

```cpp
KeyType last_key = leaf->KeyAt(leaf->GetSize() - 1);
page_id_t next_page_id = leaf->GetNextPageId();
Page *next_page = buffer_pool_manager_->FetchPage(next_page_id);

ReleasePage();
next_page->RLatch();
auto *next_leaf = reinterpret_cast<B_PLUS_TREE_LEAF_PAGE_TYPE *>(next_page->GetData());
if (next_leaf->GetSize() > 0) {
  page_ = next_page;
  index_ = 0;
  return *this;
}
```

### 并发与线程安全

并发操作使用页面读写 latch 保护树中的共享页面。查找时按从根到叶的顺序逐层加锁，只有确认子页足够安全后才释放祖先页，减少锁的持有时间。删除操作提前保护可能参与重分配的兄弟页，避免容量检查与实际修改之间页面被其他线程改变。迭代器持有当前叶子页的读锁，并在离开页面时释放 latch 和 pin。

### 测试与验证

Project 2 的测试入口为 [p2_test.sh](Project2/p2_test.sh)，保留老师提供的原脚本。已验证以下测试：

- `b_plus_tree_insert_test` 插入测试通过。
- `b_plus_tree_sequential_scale_test` 完成 10,000 个递增键的插入与顺序扫描。
- `b_plus_tree_concurrent_test` 并发测试通过。
- `b_plus_tree_delete_test` 测试通过。   有一个小tips：删除测试的两个用例默认带有 `DISABLED_` 前缀，直接运行会显示 0 个测试。使用 `--gtest_also_run_disabled_tests` 显式运行后，两个用例均通过。

构建并运行测试的命令为：

```bash
make format
make b_plus_tree_insert_test
make b_plus_tree_sequential_scale_test
make b_plus_tree_delete_test
make b_plus_tree_concurrent_test
./test/b_plus_tree_insert_test
./test/b_plus_tree_sequential_scale_test
./test/b_plus_tree_delete_test
./test/b_plus_tree_concurrent_test
```
脚本还会执行 Lint 检查 `make check-lint` 和 P2 静态检查 `make check-clang-tidy-p2`。

测试截图保存在 `Project2/screenshots/`：

- `b_plus_tree_insert_test.png`
  ![B+ 树插入测试](Project2/screenshots/b_plus_tree_insert_test.png)
- `b_plus_tree_sequential_scale_test.png`
  ![B+ 树顺序规模测试](Project2/screenshots/b_plus_tree_sequential_scale_test.png)
- `b_plus_tree_delete_test.png`
  ![B+ 树删除测试](Project2/screenshots/b_plus_tree_delete_test.png)
- `b_plus_tree_concurrent_test.png`
  ![B+ 树并发测试](Project2/screenshots/b_plus_tree_concurrent_test.png)

### 提交说明

`Project2/` 保存本次作业的源码、测试、构建配置、老师提供的测试脚本和运行截图。

`project2-submission.zip` 包含交付源码和四张测试截图，截图位于压缩包内的 `screenshots/` 目录。

