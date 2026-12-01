# Gitlite 设计文档

本仓库位于 `C:\c++\gitlite-main`，实现了一个简化版 Git。本文档按“架构 → 实现原理 → 持久化”三个层次，逐行解释当前代码为什么这样写。

---

## 1. 总体架构与类的职责

### 1.1 文件组织

| 文件 | 作用 |
|---|---|
| `main.cpp` | 命令入口：参数校验、命令分派、错误消息优先级控制 |
| `include/SomeObj.h` + `src/SomeObj.cpp` | 全部命令的实现；`SomeObj.cpp` 内还有一批静态辅助函数 |
| `include/Utils.h` + `src/Utils.cpp` | SHA-1、文件读写、目录操作、路径拼接、打印与退出 |
| `include/Repository.h` + `src/Repository.cpp` | 只返回 `.gitlite` 目录名（`main.cpp` 的 `checkCWD` 依赖它） |
| `include/GitliteException.h` + `src/GitliteException.cpp` | 课程骨架自带的异常类（消息 + `what()`），当前项目未使用 |
| `include/ObjStore.h` + `src/ObjStore.cpp` | blob / commit 对象的存储、读取、路径计算、存在性判断；另有按任意远端路径读取对象的 `GetRemotePath` / `ReadRemote` |
| `include/Refs.h` + `src/Refs.cpp` | HEAD、分支、标签、远程配置与远程跟踪分支的读写与列举 |
| `include/Index.h` + `src/Index.cpp` | 暂存区：`added`（文件名 → blob id）和 `removed`（文件名集合） |
| `include/Commit.h` + `src/Commit.cpp` | 唯一接口 `GetSnapshot(payload)`：从 commit 载荷解析出快照表 |
| `include/Ignore.h` + `src/Ignore.cpp` | 读取 `.gitliteignore`，按“最后一条匹配规则”决定是否忽略 |

### 1.2 命令入口 `main.cpp`

`main.cpp` 是课程提供的骨架，**不可修改**。它只做三件事：

1. **无参数 / 非法命令名**：
   - 无参数 → `Please enter a command.`
   - 命令名不匹配任何分支 → `No command with that name exists.`
2. **通用前置检查**（除 `init` 外）：
   - `checkCWD()`：当前目录下没有 `.gitlite` 目录时退出 `Not in an initialized Gitlite directory.`
   - `checkArgsNum()`：参数个数不对时退出 `Incorrect operands.`
   - `checkSimpleName()`：分支名、标签名、远程名须满足 `[A-Za-z0-9][A-Za-z0-9._-]*`
   - `checkWorkFilename()`：工作文件名不得为空，不得含 `/` 或 `\`
3. **构造 `SomeObj bloop` 并调用对应方法**。`SomeObj` 本身无状态，只是命令门面。

这种“先全部检查、再执行命令”的结构，保证了错误发生时**工作目录和 `.gitlite` 都还没被修改**，符合规范里“不得更改任何其他内容”的要求。

### 1.3 各类职责与状态变量

| 类            | 状态变量                                                                                    | 职责                                                                   |
| ------------ | --------------------------------------------------------------------------------------- | -------------------------------------------------------------------- |
| `SomeObj`    | 无                                                                                       | 20 个命令的实现入口                                                          |
| `Utils`      | 无                                                                                       | 纯工具函数：SHA-1、文件读写、目录遍历、路径拼接、打印退出、路径判断                                 |
| `Repository` | 无                                                                                       | `getGitliteDir()` 返回 `.gitlite`                                      |
| `ObjStore`   | 无                                                                                       | 把对象按 `objects/<前两位>/<后38位>` 落盘；`Store` 幂等，`Read` 去掉 `type len\0` 信头；`ReadRemote` 按远端路径直接读对象（不复制） |
| `Refs`       | 无                                                                                       | 读写 `HEAD`、`refs/heads/*`、`refs/tags/*`、远程配置 `remotes/<name>` 与远程跟踪分支 `refs/remotes/*`；这些文件都是单行 40 位 id（远程配置是路径） |
| `Index`      | `static std::map<std::string,std::string> added`；`static std::set<std::string> removed` | 暂存区；负责 `Load` / `Save` / `Clear`                                     |
| `Commit`     | 无                                                                                       | 只有 `GetSnapshot(payload)`，把 commit 载荷里的 `file:` 行解析成 `文件名 → blob id` |
| `Ignore`     | 无                                                                                       | 每次调用都重新读取 `.gitliteignore`                                           |

**整个项目里真正的“全局状态”只有 `Index::added` 和 `Index::removed` 这两个静态变量**。每条命令以独立进程运行，因此它们在命令开始时被 `Index::Load()` 从磁盘读入，命令结束时由 `Index::Save()` 写回磁盘。

---

## 2. 核心类与命令实现原理

### 2.1 状态模型：tracked / staged

在本项目里，一个文件名的状态由三个独立位置共同决定：

1. **当前提交（HEAD）的快照**：`Commit::GetSnapshot(ObjStore::Read(curid))`
2. **暂存区**：`Index::added` / `Index::removed`
3. **工作目录**：`Utils::plainFilenamesIn(".")` + `Utils::isFile(name)` + `Utils::readContentsAsString(name)`

所谓 **“文件被跟踪”**，就是**当前提交快照里存在这个文件名**。

| HEAD 快照 | 暂存区 | 工作目录 | `status` 里的表现 |
|---|---|---|---|
| 有 | — | 有，且内容与 HEAD 相同 | 不出现 |
| 有 | — | 有，内容不同 | `Modifications Not Staged For Commit (modified)` |
| 有 | — | 无 | `Modifications Not Staged For Commit (deleted)` |
| 有 | `D` | 无 | `Removed Files` |
| 有 | `A` | 有，内容与暂存不同 | `Staged Files` + `Modifications (modified)` |
| 有 | `A` | 无 | `Staged Files` + `Modifications (deleted)` |
| 无 | `A` | 有 | `Staged Files` |
| 无 | — | 有 | `Untracked Files`（被 ignore 则隐藏） |
| 有 | `D` | 有（用户重建同名文件） | `Removed Files` + `Untracked Files`，**此时 ignore 也不隐藏** |

最后一行看似奇怪，其实符合定义：`rm` 只是打删除标记，HEAD 仍然跟踪这个“名字”；工作目录里重新出现的同名文件确实是未跟踪文件，而 ignore 规则只用于隐藏未跟踪文件。

### 2.2 `SomeObj.cpp` 里的公共辅助函数


#### `WholeCommit(revision)`

把revision 解析成 40 位 commit id：

1. 若 `revision` 不含 `/` 和 `\`，且 `Refs::ReadTag(revision)` 非空 → 返回该标签指向的 id。
2. 若 `revision` 长度超过 40，或含非十六进制字符 → 返回空串（表示非法）。
3. 按 `revision` 的前两位（若不足两位则枚举 16 种可能）扫描 `objects/` 下对应目录。
4. 对每个候选文件，先读对象信头，只保留类型为 `commit` 的对象；再检查 id 是否以 `revision` 开头；最后取字典序最小的完整 id。

**边界**：它解析标签和 commit id 缩写，但**不解析分支名**。`reset` 和 `checkout [revision] -- file` 因此只能接受标签或 id。

#### `ParseCommit(payload, ...)`

解析 commit 载荷：

- 空行之前是元数据行，提取 `timestamp:` 和若干 `parent:`。
- 空行之后全部属于 message，每行末尾补 `\n`。
- 返回 parents 向量，**顺序与磁盘上 parent 行的顺序一致**

#### `PrintCommit(id)`

打印一条日志：

```text
===
commit <id>
Merge: <父1前7位> <父2前7位>   # 仅合并提交输出
Date: <本地时区格式>
<message>
```

#### `CoverFile(revision, filename)`

用于 `checkout -- file` 和 `checkout rev -- file`：

1. `WholeCommit(revision)` 解析出 commit id。
2. 从该 commit 快照里取 `filename` 对应的 blob id。
3. 把 blob 内容写回 `filename`。

#### `CheckUntracked(cursnap, tarsnap)`

在切换分支、reset、merge 前检查“是否有未跟踪文件挡路”：

- 遍历 `tarsnap` 里的每个文件名。
- 若该名已存在于 `cursnap` 或 `Index::added` → 跳过（不是未跟踪）。
- 若该文件在工作目录不存在 → 跳过。
- 若该文件被 ignore → 跳过。
- 否则说明有一个未跟踪文件会被覆盖，返回 `false`。

#### `TransSnapshot(cursnap, tarsnap)`

把当前工作目录从 `cursnap` 切换到 `tarsnap`：

1. 对 `tarsnap` 里的每个文件，把对应 blob 内容写回工作目录。
2. 对 `cursnap` 里有、但 `tarsnap` 里没有的文件，若工作目录仍存在，则 `Utils::restrictedDelete` 删除。

**注意**：调用前先调 `CheckUntracked`。

### 2.3 Subtask 1：`init` / `add` / `commit` / `rm`

#### `init`

- 若 `.gitlite` 已存在 → `A Gitlite version-control system already exists...`
- 创建 `.gitlite/objects` 和 `.gitlite/refs/heads`。
- 构造初始提交载荷：
  ```text
  type: commit
  timestamp: 0

  initial commit
  ```
  时间戳固定为 0、快照为空，因此所有仓库的初始提交 id 都相同。
- `ObjStore::Store("commit", payload)` 写入对象。
- `Refs::WriteBranch("master", id)` 和 `Refs::WriteHead("master")`。
- 清空并保存 index。

#### `add`

- 若文件不存在 → `File does not exist.`
- 读文件内容，存为 blob，得到 blob id。
- 加载 index。
- 若文件被 ignore，且 HEAD 不跟踪、之前也未暂存 → **静默返回**，什么也不做。
- 若文件内容恰好等于 HEAD 快照中的 blob id → 从 `added` 和 `removed` 中同时删除该文件名（相当于取消暂存），保存 index。
- 否则写入 `Index::added[filename] = blobid`，从 `removed` 中删除，保存 index。

**边界**：ignore 规则只在“文件未被跟踪且未暂存”时生效；如果文件已经被跟踪，用户可以正常 `add` 它的修改。

#### `commit`

- 空消息 → `Please enter a commit message.`（优先级高于“无变更”）。
- 加载 index；若 `added` 和 `removed` 都空 → `No changes added to the commit.`
- 以 HEAD 快照为基础，叠加 `added`、删除 `removed`，得到新快照。
- 构造 commit 载荷：
  ```text
  type: commit
  timestamp: <当前 Unix 秒>
  parent: <HEAD 提交 id>
  file: <blobid> <name>
  ...

  <message>
  ```
- 推进当前分支头到新 commit id，清空并保存 index。

**关键**：`commit` 的快照**只来自暂存区**，绝不从工作目录直接读取。

#### `rm`

- 若文件被 HEAD 跟踪：
  - 从 `added` 中删除，插入 `removed`，保存 index。
  - 若工作目录中存在该文件，用 `restrictedDelete` 删除。
- 若文件不被跟踪，但已被暂存（在 `added` 或 `removed` 中）：
  - 从 `added` / `removed` 中删除，保存 index。
- 否则 → `No reason to remove the file.`

### 2.4 Subtask 2：`log` / `global-log` / `tag`

#### `log`

从 `HEAD` 指向的 commit 开始，沿**第一个 parent** 向后遍历，直到没有 parent。每个 commit 调用 `PrintCommit`。

#### `global-log`

- 收集起点：所有本地分支头（`refs/heads/*`）、所有远程跟踪分支（`refs/remotes/<remote>/*`，遍历 `remotes/` 下的配置文件逐个枚举）和所有标签指向的 commit。
- 用 DFS + `vis` 集合遍历全部可达 commit，记录每个 commit 的时间戳。
- 按 **时间戳降序、时间相同则 id 字典序升序** 排序，逐个打印。

**边界**：`Utils::plainFilenamesIn` 只收集普通文件（`DT_REG`），而 `refs/remotes/` 下面全是目录，所以不能直接列举它；改为枚举 `remotes/` 下的配置文件（每个文件是一个远程名），再进入 `refs/remotes/<remote>/` 列举分支。

#### `tag` / `listTags`

- 列出时：读取 `refs/tags/` 下所有文件名（`Utils::plainFilenamesIn` 已按字典序返回），每行输出 `tag id`。
- 创建标签：
  - 无 revision 参数 → 指向当前 HEAD commit。
  - 有 revision 参数 → 通过 `WholeCommit` 解析。
  - 若标签已存在 → `A tag with that name already exists.`
  - 若 revision 解析失败 → `No commit with that id exists.`

### 2.5 Subtask 3：`status` / `branch` / `rm-branch`

#### `status`

输出分为五段：

1. **Branches**：本地分支（`refs/heads/`）与远程跟踪分支（显示为 `<remote>/<branch>`）合并成一个列表，**统一按字典序排序后**再输出，当前分支（`name == ReadHead()`）前加 `*`。
2. **Staged Files**：打印 `Index::added` 的键（按 `std::map` 自动字典序）。
3. **Removed Files**：打印 `Index::removed`（按 `std::set` 自动字典序）。
4. **Modifications Not Staged For Commit**：
   - 对 HEAD 快照中每个文件，若未被暂存：
     - 工作目录不存在 → `deleted`
     - 工作目录内容与 HEAD blob 不同 → `modified`
   - 对 `Index::added` 中每个文件：
     - 工作目录不存在 → `deleted`
     - 工作目录内容与暂存 blob 不同 → `modified`
5. **Untracked Files**：遍历工作目录普通文件：
   - 跳过已暂存添加的文件。
   - 若文件被 HEAD 跟踪且同时被暂存删除 → 打印（这是“删除后重建”的特殊情况）。
   - 跳过被 HEAD 跟踪的文件。
   - 跳过被 ignore 的文件。
   - 其余打印。

#### `branch`

- 若同名分支或同名远程已存在 → `A branch with that name already exists.`（本地分支与远程共享同一顶层命名空间）
- 否则以当前 HEAD commit id 创建新分支引用，**不切换 HEAD**。

#### `rmBranch`

- 若分支不存在 → `A branch with that name does not exist.`
- 若是当前分支 → `Cannot remove the current branch.`
- 否则直接用 `std::remove` 删除 `refs/heads/<name>` 文件，**不删除任何对象**。

### 2.6 Subtask 4：`checkout` / `reset`

#### `checkoutBranch(branchname)`

- 分支不存在 → `No such branch exists.`
- 是当前分支 → `No need to checkout the current branch.`
- `CheckUntracked(cursnap, tarsnap)` 检查未跟踪文件。
- `TransSnapshot` 切换工作目录。
- `Refs::WriteHead(branchname)` 切换 HEAD。
- 清空暂存区。

**边界**：`checkout R1/master` 不需要任何额外分支——`Refs::ReadBranch` 在 `refs/heads/` 找不到时会回退读 `refs/remotes/<全名>`，于是远程跟踪分支天然可作为 checkout / merge 的目标；而 `WriteHead` 写入的就是 `R1/master` 这整个字符串，对 `ReadBranch` 的回退查找依然成立。

#### `checkoutFile(filename)` / `checkoutFileInCommit(revision, filename)`

这两个命令**不修改暂存区**，只调用 `CoverFile` 用指定 commit（或 HEAD）中的 blob 覆盖工作文件。

#### `reset(revision)`

- `WholeCommit` 解析 revision；失败 → `No commit with that id exists.`
- `CheckUntracked` + `TransSnapshot` 切换工作目录。
- `Refs::WriteBranch(HEAD, id)` 移动当前分支头，**HEAD 本身不变**。
- 清空暂存区。

### 2.7 Subtask 5：`merge`

#### 步骤 1：前置检查

1. 若暂存区非空 → `You have uncommitted changes.`
2. 若给定分支就是当前分支 → `Cannot merge a branch with itself.`
3. 若给定分支不存在 → `A branch with that name does not exist.`（`ReadBranch` 的回退使 `merge R1/master` 直接可用，错误消息仍按“分支”措辞）

**边界**：merge 只会写入当前分支头 `curname`，从不回写给定的远程跟踪分支；消息文本为 `Merged <给定分支全名> into <当前分支>.`。

#### 步骤 2：找分割点

```cpp
std::set<std::string> curanc = GetCurAncestors(curid);
std::string splitid = FindSplitPoint(curid, givenid);
```

- `GetCurAncestors(curid)`：从当前分支头出发，沿所有 parent 递归收集祖先集合（DFS，顺序不重要）。
- `FindSplitPoint`：从给定分支头出发做 **BFS**（保证找到“最近”公共祖先），第一个落在 `curanc` 里的 commit 就是分割点。

#### 步骤 3：两种平凡情况

- **给定分支是祖先**：`splitid == givenid` → 打印 `Given branch is an ancestor of the current branch.` 并返回。
- **当前分支是祖先（快进）**：`splitid == curid` → 直接快进：
  - `CheckUntracked(cursnap, givensnap)`
  - `TransSnapshot(cursnap, givensnap)`
  - 把当前分支头移到 `givenid`
  - 清空暂存区
  - 打印 `Current branch fast-forwarded.`

#### 步骤 4：普通合并的三方决策

对 `split`、当前、给定三方快照中出现的所有文件名，分别取 blob id `s`、`c`、`g`（若某方没有该文件，则用空串 `""` 表示）：

| 条件 | 决策 | 含义 |
|---|---|---|
| `c == s` | 选 `g` | 当前相对分割点没变，采纳给定分支的修改 |
| `g == s` | 选 `c` | 给定相对分割点没变，保持当前版本 |
| `c == g` | 选 `c` | 双方都改成同一版本，无冲突 |
| 其他 | 冲突 | 生成冲突文件 |

冲突文件由 `ConflictFile(curid, givenid)` 生成：

```text
<<<<<<< HEAD
<当前文件内容>
=======
<给定文件内容>
>>>>>>>
```

- 若某一方被删除（id 为空），对应侧内容为空串。
- 若非空内容末尾不是 `\n`，先补一个 `\n`，确保冲突块结构正确。
- 该文本作为 blob 存入 `ObjStore`，返回 blob id 作为合并结果。

**重要**：只有决策结果 `m` 非空时才写入 `mergedsnap[name] = m`。若文件在三方合并后应当被删除，则直接不插入，而不是插入空串。

#### 步骤 5：未跟踪文件检查（普通合并）

只对 `mergedsnap` 中**新增到当前分支**的文件（即 `cursnap` 里没有的名字）检查：

- 若该文件已存在于工作目录，且未被暂存添加，且未被 ignore → 说明未跟踪文件会被覆盖，退出。
- 若文件不存在、或已暂存、或被 ignore、或当前分支本来就有这个名字 → 不报错。

#### 步骤 6：写入工作目录

1. 对 `mergedsnap` 中每个文件，若其 blob id 与 `cursnap` 中相同则跳过；否则把 blob 内容写回工作目录。
2. 对 `cursnap` 中有但 `mergedsnap` 中没有的文件，若工作目录仍存在，则用 `restrictedDelete` 删除。

#### 步骤 7：创建合并提交

- 若存在冲突 → 打印 `Encountered a merge conflict.`
- 用 `mergecommit(curid, givenid, mergedsnap, "Merged ... into ....")` 创建有两个 parent 的 commit。
- 把当前分支头移到新 commit id，清空并保存 index。

### 2.8 Bonus：remote（`add-remote` / `rm-remote` / `push` / `fetch` / `pull`）

#### 设计模型

“远程仓库”就是磁盘上另一个完整的 `.gitlite` 仓库目录。本地只保存三类数据：

| 数据     | 位置                                        | 含义                          |
| ------ | ----------------------------------------- | --------------------------- |
| 远程配置   | `.gitlite/remotes/<name>`                 | 一行：远程仓库根目录的原始路径             |
| 远程跟踪分支 | `.gitlite/refs/remotes/<remote>/<branch>` | 上一次 fetch / pull 取回的远程分支 id |
| 远程实体分支 | `<remotePath>/refs/heads/<branch>`        | 远程仓库自己的分支文件                 |

三处的写入方互不重叠：配置由 `add-remote` 写，跟踪分支由 `fetch` 写，实体分支由 `push` 写。

#### `ReadBranch` 回退是整套设计的枢纽

`Refs::ReadBranch(name)` 先在 `refs/heads/<name>` 找，找不到再读 `refs/remotes/<name>`（`name` 允许含 `/`）。于是 `R1/master` 对上层命令来说“就是一个分支名”：checkout、merge 都无需任何远程特判。但写入严格分家：`WriteBranch` 只写 `refs/heads/`，`WriteRemoteBranch` 只写 `refs/remotes/`


#### `addRemote` / `rmRemote`

- `addRemote`：若同名远程已存在（`ReadRemote` 非空）或同名本地分支已存在（`ReadBranch` 非空）→ `A remote with that name already exists.`；否则原样保存路径。**不检查该路径是否真实存在**——那个检查推迟到真正使用远程的 push / fetch / pull。
- `rmRemote`：不存在 → `A remote with that name does not exist.`；否则 `Refs::RemoveRemote`：删配置文件，逐个删跟踪分支文件并 `rmdir` 目录。这里用 `std::remove` 而不是 `restrictedDelete`——后者校验 `<parentDir>/.gitlite`，对 `refs/` 下的路径永远不成立，会直接抛异常。

#### `copyfile(curdir, givendir, id)`——对象复制原语

给定对象 id，若 `givendir/objects/<前2>/<后38>` 已存在则跳过，否则把 `curdir` 下同名对象文件按字节原样写出。内容寻址保证“同一 id 必同一内容”，所以“跳过已存在”天然幂等，无需比较内容。

#### `push(remote, branch)` 五步

1. 读远程该分支的**当前实体 ref** `<remotePath>/refs/heads/<branch>`（`ReadRemoteBranchId`，同时负责“远程目录不存在”检查）；分支文件不存在时返回空串。
2. 读本地当前分支头 `curid`。
3. 若远程分支已存在且 `curid` 的祖先集合（`GetCurAncestors`，含自身）不含它 → `Please pull down remote changes before pushing.`（拒绝非快进）。
4. 遍历 `GetCurAncestors(curid)`，对每个 commit 及其快照里的每个 blob 调 `copyfile` 复制到远程。
5. 把 `<remotePath>/refs/heads/<branch>` 写为 `curid + "\n"`。

**边界**：push 不写本地跟踪分支（它只反映 fetch 结果），也不碰远程的 HEAD、工作目录和 index。注意第 1 步必须读远程实体 ref 而非本地跟踪 ref，否则本地跟踪可能过期，快进判断会用陈旧 id。

#### `fetch(remote, branch)` 四步

1. `ReadRemoteBranchId` 得到远程实体分支 id；空 → `That remote does not have that branch.`。
2. `GetRemoteAncestors(remotepath, remoteid)`：与 `GetCurAncestors` 同形的 DFS，但用 `ObjStore::ReadRemote(remotepath, id)` 直接从**远程仓库**读 commit 载荷——不能“先复制再在本地走”，因为那样无法判断哪些对象还没复制。
3. 对每个祖先复制 commit 与 blob。
4. `WriteRemoteBranch(remote, branch, remoteid)` 更新跟踪分支。

**边界**：fetch 不改 HEAD、index、工作目录；工作区要不要动由后续 merge / checkout 决定。

#### `pull(remote, branch)`

先 `fetch(remote, branch)`，再 `merge(remote + "/" + branch)`。顺序固定：先取回对象与跟踪 ref，再合并；若 merge 因未提交改动或未跟踪文件失败，fetch 的副作用（新对象、新跟踪 ref）**保留**，这是规范要求的行为。

#### 错误消息

| 场景 | 消息 |
|---|---|
| 远程名已存在（或与本地分支同名） | `A remote with that name already exists.` |
| 远程名不存在（rm-remote） | `A remote with that name does not exist.` |
| 远程目录不可用（含配置不存在/路径不是目录） | `Remote directory not found.` |
| fetch 的分支在远程不存在 | `That remote does not have that branch.` |
| push 非快进 | `Please pull down remote changes before pushing.` |
| pull 中合并失败 | 沿用 merge 自己的消息 |

---

## 3. 持久化设计

### 3.1 核心思想

所有状态都保存在工作目录根下的 `.gitlite/` 里，分为四类：

| 数据     | 是什么                  | 为什么这样存                        |
| ------ | -------------------- | ----------------------------- |
| blob   | 文件原始内容               | 内容寻址：内容相同则 id 相同，自动去重         |
| commit | 时间戳 + 消息 + 父列表 + 快照表 | 记录**快照**，`log`、`merge` 能直接查历史 |
| ref    | 单行 40 位 id 文本文件      | 分支/标签只是指针，删除分支不会丢对象           |
| index  | 下一次提交的草稿             | 每条命令独立进程，状态必须落盘               |


### 3.2 目录布局

```text
.gitlite/
├── HEAD                            # 一行：当前分支名
├── index                           # 暂存区
├── objects/
│   └── <id 前 2 位>/<id 后 38 位>   # blob / commit 对象载荷
├── remotes/
│   └── <remote>                    # 一行：远程仓库根目录路径
└── refs/
    ├── heads/<branch>              # 本地分支头
    ├── tags/<tag>                  # 标签目标
    └── remotes/<remote>/<branch>   # 远程跟踪分支（最近一次 fetch 的 id）
```

**为什么对象要分两层目录？** 仿照Git，减轻objects存太多文件搜索的压力

### 3.3 对象 id 与序列化格式

对任意对象，令“载荷”为磁盘上存放的字节，则

```text
id = sha1( type + " " + len(payload) + "\0" + payload )
路径 = .gitlite/objects/<id[0..1]>/<id[2..39]>
```

`type` 为 `blob` 或 `commit`。带上 type 和长度前缀有两个作用：

1. 同内容不同长度不会相撞；blob 和 commit 的 id 空间天然隔离。

#### blob 载荷

就是工作文件的原始字节，**不做任何规范化**（不添加末尾换行、不裁剪 `\r`）。

#### commit 载荷

行式文本，字段顺序固定：

```text
type: commit
timestamp: <Unix 秒>
parent: <第一父 id>
parent: <第二父 id>
file: <blob id> <文件名>
file: <blob id> <文件名>

<message 原文>
```

设计要点：

- `file:` 行先写 id、后写文件名。因为文件名中允许空格，把可变长字段放在行尾后，解析时取前 40 个字符为 id、剩余部分整体作为文件名即可。
- `message` 放在空行之后的全部剩余内容。提交消息可能含换行，放在末尾不会被误解析成字段。
- `parent:` 行出现 0 / 1 / 2 次：初始提交 0 个，普通提交 1 个，合并提交 2 个。**行的先后顺序即父引用顺序**，`log` 的 `Merge:` 行与合并提交的两个 parent 都依赖它。
- `file:` 行按文件名字典序写出，来源于 `std::map` 的迭代序。
- 载荷末尾补足恰好一个 `\n`，保证同一逻辑提交只对应唯一字节序列。

### 3.4 引用与暂存区格式

| 文件 | 内容 |
|---|---|
| `HEAD` | 一行当前分支名，如 `master` |
| `refs/heads/<b>` | 一行 40 位 commit id |
| `refs/tags/<t>` | 一行 40 位 commit id |
| `refs/remotes/<r>/<b>` | 一行 40 位 commit id（最近一次 fetch 时的远程分支） |
| `remotes/<r>` | 一行远程仓库根目录路径，存原文、不规范化 |
| `index` | 每行一条，按文件名字典序；`A <blob id> <文件名>` 表示待添加，`D <文件名>` 表示待删除 |

对这些单行文件，读出时统一 `TreatedLine`：截到第一个 `\n`、去掉行尾 `\r`。

**读写方向规则**：`ReadBranch` 会跨命名空间回退（先 `refs/heads/`，再 `refs/remotes/` 全名匹配），所以 `R1/master` 可以被 checkout / merge 直接当分支名使用；但所有写操作只落在自己所属的目录（`WriteBranch` → `refs/heads/`，`WriteRemoteBranch` → `refs/remotes/`），绝不“写回退”。

`index` 只需这两种状态即可覆盖全部规范要求：`add` 写 `A`、`rm` 写 `D`，二者可相互抵消（内容与 HEAD 相同时两条都清除），`commit` 后清空。

### 3.5 写入与复制规则

- **幂等写入**：`ObjStore::Store` 先 `Has(id)` 检查，已存在则跳过。同一 id 必对应同一内容，因此 `push` / `fetch` 中“不覆盖已有对象”自然成立。
- **删除只删引用**：`rm-branch` 只删除 `refs/heads/` 下的文件，绝不碰 `objects/`；`rm-remote` 同理只删配置与跟踪 ref。
- **远程只读**：`ObjStore::GetRemotePath` / `ReadRemote` 对远程仓库只读不写；对远程目录的写入只有 `push` 的两件事——复制对象文件和覆写 `<remotePath>/refs/heads/<branch>`。

---

## 4. 实现上的关键取舍

1. **进程模型**：每条命令是一个独立进程，所以所有跨命令状态必须显式落盘。`Index` 的静态变量在命令启动时 `Load`、结束时 `Save`。
2. **快照用 `std::map`**：保证 commit 载荷中 `file:` 行的稳定顺序，从而保证 id 可复现。
3. **错误优先**：所有命令都先完成全部只读检查，再开始写入；失败时工作目录保持原样。
4. **merge 的 BFS 分割点**：确保找到“最近”公共祖先，而不是任意公共祖先。
5. **merge 冲突块**：非空侧末尾强制补 `\n`，空侧直接为空，避免 `>>>>>>>` 前多出一个空行或少一个换行。
6. **远程跟踪分支单独命名空间**：`refs/remotes/` 与 `refs/heads/` 分开存，再由 `ReadBranch` 回退统一访问——checkout / merge / status 全都不用改，只有写操作需要区分。
7. **fetch 直接读远程载荷**：用 `ObjStore::ReadRemote` 在远程目录里解析历史，再决定复制哪些对象，避免“先全量复制再遍历”的低效与边界问题。
8. **push 以远程实体 ref 为准**：本地跟踪 ref 可能过期，快进判断必须读 `<remotePath>/refs/heads/<branch>`。
9. **pull 顺序固定 fetch → merge**：fetch 的副作用（对象与跟踪 ref）先落盘；merge 失败时它们保留，符合规范。
