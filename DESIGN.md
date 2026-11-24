# Gitlite 设计文档

SJTU CS1965-01 2026 Fall Project 3 · C++17 · 构建产物 `build/gitlite`

> 本文档按 README「设计文档」一节要求的三块组织：
> 1. 类的定义与变量作用　2. 类的工作原理与边界情况　3. 持久化实现（`.gitlite` 布局与序列化方式）
> 当前进度：第 1、3 节已定稿，第 2 节的状态模型、命令矩阵与检查顺序已定稿，
> 各命令的算法细节随实现阶段补写（见 2.5）。

---

## 1. 类的定义与变量作用

### 1.1 划分原则

`main.cpp` 与 `include/SomeObj.h` 是评测接口，签名一字不改。`SomeObj` 因此被压成**纯粹的编排层**：
每个方法只做「取参数 → 调下面各协作类 → 输出」，不含业务判断、不直接碰文件系统。
这样 `status` 的分段逻辑改了不必去找 `commit`，也满足规范「上层对象之间的交互避免使用底层操作」。

不建 `Blob` 类：blob 没有内部结构（它就是一段字节），做成类只会多一层空转发，
因此由 `ObjectStore` 提供一对 `storeBlob` / `readBlob` 方法即可。
骨架建议的 `Commit`、`Repository` 保留，其余可自由增删。

### 1.2 各类职责

| 类 | 主要变量 | 作用 |
|---|---|---|
| `SomeObj` | 无状态 | 命令门面，20 个命令各对应一个方法 |
| `Repository` | 静态：各子路径常量 | 仓库状态总入口；`getGitliteDir()` **必须保留**（`main.cpp` 的 `checkCWD` 依赖它） |
| `ObjectStore` | 静态方法族；无实例状态 | `pathOf(id)`（拆成前 2 位目录 + 后 38 位文件名）、blob/commit 存取、幂等写入、存在性判断 |
| `Refs` | 静态方法族 | `HEAD` 读写、分支头读写与列举、标签读写与列举、远程跟踪分支与远程配置读写；顶层命名空间互查（分支名 vs 远程名）在此实现 |
| `Index` | `std::map<std::string,std::string> added`；`std::set<std::string> removed` | 暂存区。两个容器都必须用有序版本（见 3.3）；负责自身持久化与 `clear()` |
| `Commit` | `id`、`timestamp`、`message`、`std::vector<std::string> parents`、`std::map<std::string,std::string> snapshot` | 提交的内存表示 + 序列化/解析；`parents` 必须是 `vector`（父顺序有语义），`snapshot` 必须是 `map` |
| `Worktree` | 无 | 工作目录根下的普通文件列表与读写；把「提交跟踪 / 暂存 / 工作区存在」三态判断集中成几个谓词 |
| `IgnoreRules` | `std::vector<Rule>`，按文件中出现顺序保留 | 解析 `.gitliteignore`；`isIgnored(name)` 取**最后一条**匹配规则的效果 |
| `RevisionResolver` | 静态方法族 | revision → 提交 id（标签优先 → 完整 id → 前缀，多命中取字典序最小）；分支名解析走 `Refs`，不复用此函数 |
| `LogFormat` | 静态方法族 | 单条提交日志的格式化 + Unix 秒 → `EEE MMM dd HH:mm:ss yyyy Z` 的本地时区转换；`log` / `global-log` / `show` 共用 |
| `MergeEngine` | 静态方法族 | 祖先集合、分割点 BFS、八条文件规则的决策表、冲突文本构造 |
| `DiffEngine` | 静态方法族（Bonus） | 整行 LCS、hunk 分组与格式化 |

### 1.3 失败路径的表示方式

骨架的 `main.cpp` 用 `Utils::exitWithMessage`（打印 + `exit(0)`）处理通用错误，命令内部失败也沿用同一条路径，
好处是与规范「打印错误消息并退出，不得更改任何其他内容」语义直接对应，没有析构与栈展开的不确定性。
代价是深层函数无法「返回错误给上层继续处理」，因此所有会写工作目录或引用的命令都必须遵守
**先做完全部检查、再开始全部写入**的两段式结构：检查阶段只读，一旦发现失败即调用 `exitWithMessage`，
此时尚未发生任何写入，「不得修改工作目录」自然成立。`GitliteException` 保留给这种「多层调用深处需要提前中止」
的场合，由 `SomeObj` 在最外层捕获后再打印退出。

---

## 2. 类的工作原理与边界情况

### 2.1 状态模型：跟踪是什么意思

「文件被跟踪」在本项目中就是一个查表动作：**当前提交的快照里含有该文件名**。
任意一个文件名在三个互相独立的位置上可能有也可能没有，`status` 的五个段落与多条错误消息
都只是这三个位置的组合判断，因此把它固化成显式谓词（`trackedByHead` / `stagedAsAdded` / `stagedAsRemoved` /
`existsInWorktree` / `sameAsHead`），而不是在各命令里散落重复的比较代码。

| 提交跟踪 | 暂存区 | 工作目录 | 归属 |
|---|---|---|---|
| 有 | — | 有，与提交内容相同 | 不出现 |
| 有 | — | 有，内容不同 | Modifications `(modified)` |
| 有 | — | 无 | Modifications `(deleted)` |
| 有 | `D` | 无 | Removed Files |
| 有 | `A` | 有，与暂存版本不同 | Staged Files **和** Modifications `(modified)` |
| 有 | `A` | 无 | Staged Files **和** Modifications `(deleted)` |
| 无 | `A` | 有 | Staged Files |
| 无 | — | 有 | Untracked Files（匹配 ignore 时隐藏） |
| 有 | `D` | 有（用户重建同名文件） | Removed Files **和** Untracked Files，**匹配 ignore 也不得隐藏** |

最后一行常被认为反直觉，其实不然：`rm` 只打待删除标记，当前提交**仍**跟踪该名字，
所以工作目录里重新出现的文件确实是个未跟踪文件，而 ignore 规则只用于隐藏未跟踪文件。

不变量：同一文件名在 `index` 中至多一条记录，`A` 与 `D` 互斥
（`add` 内容等于提交版本时两条全清；否则清 `D` 写 `A`）。

### 2.2 命令 × 状态矩阵

约定：`R` 读取，`W` 写入，`—` 不涉及，加粗项是规范明文禁止的行为。

| 命令 | 工作目录 | 暂存区 | objects | refs / HEAD |
|---|---|---|---|---|
| `init` | — | 建空 | W 初始提交 | W `HEAD` + `refs/heads/master` |
| `add f` | R `f` | W `f` | W blob | R（需与当前提交比较） |
| `commit m` | **禁止写；快照内容一律取自暂存区，不得取自工作目录** | 应用后清空 | W 新提交 | W 当前分支头 |
| `rm f` | W（跟踪时删除该文件） | W | — | R |
| `log` / `global-log` / `status` | R | R | R | R |
| `tag`（列出） | — | — | R | R |
| `tag t [rev]` | — | — | R | W `refs/tags/t`；**分支头/HEAD/暂存区/工作目录全不动** |
| `branch b` | — | — | R | W `refs/heads/b`（不切分支） |
| `rm-branch b` | — | — | **禁止删对象** | W（删 `refs/heads/b`） |
| `checkout -- f` / `checkout rev -- f` | W `f` | **不动** | R | R |
| `checkout b` | W（覆盖 + 删除） | W 清空 | R | W `HEAD`；**分支头本身不移动** |
| `reset rev` | W（覆盖 + 删除） | W 清空 | R | W 当前分支头；**`HEAD` 不动（不切分支）** |
| `merge b` | 仅 W 本次判定要改的路径 | W（合并结果自动暂存） | W 合并提交 | W 当前分支头（快进时前移） |
| `add-remote r p` | — | — | — | W `remotes/r`；**不检查路径是否存在** |
| `rm-remote r` | — | — | — | W（删 `remotes/r`） |
| `push r b` | 本地一律不动 | 不动 | 读本地全部，写远程 objects | 写远程 `refs/heads/b`；**不更新远程 HEAD/工作目录，也不更新本地 `refs/remotes/r/b`** |
| `fetch r b` | **不动** | **不动** | 写本地 objects | W `refs/remotes/r/b`；**不切分支** |
| `pull r b` | 同 `fetch` 后接 `merge` | 同 `merge` | 同 `merge` | 同 `fetch` + `merge` |

矩阵里三处加粗是最容易被「顺手复用代码」写错的：`commit` 若从工作目录取文件内容就违背了「提交的是执行
`add` 时保存的内容」；按文件检出的两个形式清空暂存区会丢用户的待提交改动；`push` 更新本地远程跟踪分支则会让后续
`global-log` 与 `pull` 的起点集合与规范不一致。

**待验证的空白点**：`rm-remote` 是否应连带删除 `refs/remotes/<r>/`。规范只说「删除与给定远程名关联的信息」，
真实 Git 不会自动删除远程跟踪分支。暂按「只删 `remotes/r`」实现，等 `Bonus-remote-*` 测试点来判定。

### 2.3 通用检查顺序（与所给 `main.cpp` 一致）

1. 无参数 → `Please enter a command.`；命令名不存在 → `No command with that name exists.`（这两步最优先）
2. `init`：先查操作数个数，再执行它自身的「已存在」检查
3. 其他已知命令：先 `checkCWD`（是否已初始化）→ 再查操作数数量/格式（含工作文件名不得含 `/` 或 `\`、
   分支/标签/远程名须匹配 `[A-Za-z0-9][A-Za-z0-9._-]*`）→ 最后执行该命令自身的失败检查
4. 某命令内部列出多个失败情况时，严格按该命令给出的顺序检查，报告第一个命中的
5. 所有错误消息以句点结尾；除规范要求的内容外不打印任何字符

### 2.4 从测试点反推出来的规范事实

`testing/samples/` 里的期望输出比正文更早暴露了几处规范没写明的语义，以下四条以测试点为准：

- **`HEAD` 可以指向远程跟踪分支。** `Bonus-remote-04` 中 `checkout R1/feature` 成功，随后 `status` 输出
  `*R1/feature`，说明当前分支名允许含 `/`，`checkout [branchname]` 的解析范围必须包含 `refs/remotes/`，
  且不因名字含 `/` 而报 `Incorrect operands.`（`main.cpp` 对该形式确实未调用 `checkSimpleName`）。
- **`status` 的 Branches 段把远程跟踪分支与本地分支混在同一列表里排序。** 同例中列出
  `*R1/feature`、`R1/master`、`master`，正是去掉星号后的纯字典序（大写字母 ASCII 小于小写）。
- **`push` 既不更新远程仓库的当前分支与工作目录，也不在本地新建远程跟踪分支。**
  `Bonus-remote-01` 里 `push R1 topic` 静默成功后，`status` 的分支列表仍只有 `R1/master` 与 `master`，
  没有 `R1/topic`，可见远程分支名的映射不回填本地 `refs/remotes/`。
- **`pull` 的 fetch 副作用先于 merge 的失败检查。** `Bonus-remote-03` 中带着已暂存文件执行 `pull R1 master`
  报 `You have uncommitted changes.`，但其后的 `status` 已列出 `R1/master`，说明 fetch 已完整落盘后才开始 merge 检查，
  因此不能把 pull 实现成「先校验再一次性执行」的合并流程。

另外 `Bonus-remote-01` 的 `global-log` 期望顺序提示：测试里相邻命令通常在同一秒内完成，提交时间戳相同，
此时顺序完全由**完整 id 的字典序**决定。阶段 4 实现排序时不能只按时间排，也不要用不稳定的比较器。

`rm-remote` 是否连带删除 `refs/remotes/<remote>/` 仍无测试点可判别：`Bonus-remote-04` 删除后重新添加并 fetch，
但结尾没有再列出分支。按真实 Git 语义选择不删，并在该处留注释标明这是未经测试覆盖的取舍。

### 2.5 以下要点随各阶段实现补写

- `add` 的「与当前提交相同则清除全部暂存状态」优先规则 → 阶段 3
- `commit` 的空消息优先于无变更 → 阶段 3
- `.gitliteignore` 的「最后一条匹配规则生效」与逐字符通配/转义算法 → 阶段 3
- `log` 第一父遍历 vs `global-log` 全父遍历 + 去重 + 双键排序 → 阶段 4
- revision 解析的标签优先与前缀字典序最小 → 阶段 2 已定，阶段 4 验证
- `checkout` 三形态与 `reset` 的公共「检出快照」函数及其返回的受影响路径集合 → 阶段 6
- `merge` 分割点的祖先集合 + 按父引用存储顺序入队的 BFS、八条规则的等价类划分、
  冲突块的换行构造规则 → 阶段 7
- Bonus 路线的 LCS 平局规则与 hunk 合并细节 → 阶段 9
## 3. 持久化实现

### 3.1 核心思想

Gitlite 只有四类持久化数据，全部落在工作目录根下的 `.gitlite/` 里：

| 数据 | 是什么 | 为什么这样存 |
|---|---|---|
| blob | 一个文件的内容，不含文件名 | 内容寻址：内容相同 → id 相同 → 自动去重；改名不改内容不产生新对象 |
| commit | 时间戳 + 消息 + 父列表 + 「文件名 → blob id」的快照表 | **记录快照而非差异**，所以 `log` 只要沿父链走、`merge` 只要比较三方版本、删掉的文件仍可从历史取回 |
| ref | 一个只写着一行 40 位 id 的文本文件 | 分支/标签只是指针，所以 `branch` 是 O(1)、`reset` 能找回提交、`rm-branch` 不删对象 |
| index | 下一次提交的草稿 | 每条命令都是新进程，跨命令状态必须落盘 |

本项目的工作文件结构是**扁平**的（只处理根目录普通文件，不递归子目录），因此不需要真实 Git 的 `tree` 对象这一层：
commit 里直接存一张 `文件名 → blob id` 的表即可，这是与 Git 的主要结构差异之一。

### 3.2 目录布局

```text
.gitlite/
├── HEAD                            # 一行：当前分支名（本项目不需要 detached HEAD，故不存 commit id）
├── index                           # 暂存区，可为空文件
├── objects/
│   └── <id 前 2 位>/<id 后 38 位>   # 未压缩的对象载荷；blob 与 commit 混存，靠前两位目录散列
├── refs/
│   ├── heads/<branch>              # 本地分支头提交 id（分支名不含 /，故此层永不嵌套）
│   ├── tags/<tag>                  # 标签目标提交 id（标签名不含 /，同上）
│   └── remotes/<remote>/<branch>   # 远程跟踪分支，唯一会出现 / 的地方，且只由程序生成
└── remotes/<remote>                # 一行：远程仓库路径，原样保存（相对路径不做绝对化）
```

**为什么这个布局不会让文件与目录物理冲突。** 用户可输入的分支名与标签名都受
`[A-Za-z0-9][A-Za-z0-9._-]*` 约束、不得含 `/`，因此 `refs/heads/` 与 `refs/tags/` 下永远只有平铺文件；
含 `/` 的 `origin/master` 只存在于 `refs/remotes/origin/` 这个独立子树里，与普通分支 `origin`
（位于 `refs/heads/origin`）分属不同父目录，不会互相遮挡。

**顶层命名空间仍需代码检查。** `origin` 不能同时是普通分支和远程，这是逻辑规则而非文件系统规则，
由 `branch` 与 `add-remote` 互查对方命名空间保证（详见 3.6 与各命令实现）。

### 3.3 对象 id 与序列化格式

对任意对象，令 *载荷* = 其在磁盘上存放的字节，则

```text
id = sha1( <type> + " " + <载荷字节数> + "\0" + <载荷> )
路径 = .gitlite/objects/<id[0..2]>/<id[3..39]>
```

`type` 取 `blob` 或 `commit`。带上 `type` 与长度前缀有两个作用：
一是同内容不同长度不会互撞，且 blob 与 commit 的 id 空间天然隔离（一个文件的内容即使
恰好等于某 commit 的序列化文本也不可能算出同一 id）；
二是使 blob 的算法与 Git 完全一致——`git hash-object <file>` 可以直接交叉验证我们的 sha1 实现。

**blob 载荷**：工作文件的原始字节，逐字节保留，**不做任何规范化**（不加末尾换行、不裁剪 `\r`）。
这是与 `git hash-object` 一致的前提，也是 Bonus `diff` 要求「按原始字节比较、只有 `\n` 算行结束符」能自然成立的基础。

**commit 载荷**：行式文本，字段顺序固定，便于人工 `cat` 排错。

```text
type: commit
timestamp: <Unix 秒>
parent: <第一父 id>
parent: <第二父 id>
file: <blob id> <文件名>
file: <blob id> <文件名>

<message 原文>
```

- 行式而非二进制的取舍：本项目只要求命令行为正确，不要求与 Git 的磁盘格式一致，
  可读性带来的调试收益远大于紧凑性；体积问题不构成本项目的评测维度。
- **`file:` 行先写 id、后写文件名**，因为文件名中允许出现空格，把可变长且字符集不受限的字段放在行尾，
  解析时取前 40 个字符为 id、其后的部分整体作为文件名即可，无需任何转义规则。
- **`message` 放在空行之后的全部剩余内容**。提交消息可能含换行（用户可用引号传入多行参数），
  若把 message 当普通字段放在中间，其换行会被误解析成新字段；置于末尾后整段原样保留。
- `parent:` 出现 0 / 1 / 2 次：初始提交 0 个，普通提交 1 个，合并提交 2 个。
  **行的先后顺序即父引用顺序**，`log` 的 `Merge:` 行与 `merge` 的广度优先遍历都依赖它，
  因此存取过程必须严格保序，不得用集合类型承载。
- `file:` 行按文件名字典序写出，来源于 `std::map` 的迭代序。
- 载荷末尾补足恰好一个 `\n`，使同一逻辑提交只对应唯一字节序列。
- 已知限制：文件名本身含换行的文件不在规范讨论范围内，本格式不为其提供转义。

**为什么必须用 `std::map` 而不能用 `std::unordered_map`。** 提交 id 由其序列化字节算出，
而 `unordered_map` 的迭代顺序不保证稳定，同一份快照可能写出不同顺序的 `file:` 行，
进而使语义完全相同的提交得到不同 id。这会让「同一仓库同一内容」失去可复现性，
也会直接破坏初始提交跨仓库同 id 这一要求。

### 3.4 各引用与暂存区的格式

| 文件 | 内容 |
|---|---|
| `HEAD` | 一行，当前分支名，如 `master` |
| `refs/heads/<b>`、`refs/tags/<t>`、`refs/remotes/<r>/<b>` | 一行，40 位提交 id |
| `remotes/<r>` | 一行，用户提供的远程路径，原样保存 |
| `index` | 每行一条，按名字典序写出；`A <blob id> <文件名>` 为待添加，`D <文件名>` 为待删除；空文件表示暂存区为空 |

`index` 只需这两份状态即可覆盖全部规范要求：`add` 写入 `A`、`rm` 写入 `D`，
二者可相互抵消（内容与当前提交相同时两条都清除），`commit` 应用后清空。

### 3.5 一个完整示例（id 为真实计算值）

`a.txt` 内容为 `This is a wug.\n`（14 个字符加末尾换行，共 15 字节）：

```text
$ gitlite init
.gitlite/HEAD                              -> "master\n"
.gitlite/refs/heads/master                 -> "fc2453b117080a583bd170e86d91549ed59d5402\n"
.gitlite/objects/fc/2453b117080a583bd170e86d91549ed59d5402
    载荷: "type: commit\ntimestamp: 0\n\ninitial commit\n"

$ echo "This is a wug." > a.txt
$ gitlite add a.txt
.gitlite/objects/86/53052605ddf1d788dbe0499999ecf52fa7ed92   # 载荷 = a.txt 原始字节
    id 与 `git hash-object a.txt` 一致: 8653052605ddf1d788dbe0499999ecf52fa7ed92
.gitlite/index -> "A 8653052605ddf1d788dbe0499999ecf52fa7ed92 a.txt\n"

$ gitlite commit "First"
.gitlite/objects/21/89a396fa4239470561f92e0bbdcd3bfb6831f1
    载荷: "type: commit\ntimestamp: 1763000000\nparent: fc2453...\nfile: 8653052605... a.txt\n\nFirst\n"
.gitlite/refs/heads/master                 -> "2189a396fa4239470561f92e0bbdcd3bfb6831f1\n"
.gitlite/index                             -> 清空
工作目录 a.txt 未被改动（commit 不得修改 .gitlite 以外的文件）
```

初始提交的载荷不含任何运行时信息（时间戳固定为 0、快照为空、无父、消息为 `initial commit`），
因此其 id 在所有仓库中必然相同，满足规范「每个仓库都能追溯到同一初始提交」的要求。

### 3.6 对象写入与复制规则

- 写对象前先判断是否已存在，存在即跳过：**同一 id 必对应同一内容**，幂等写入既避免无谓 IO，
  也直接满足 `push` / `fetch` 中「不覆盖对方已有对象」的要求。
- 删除分支与标签只删引用文件，绝不触碰 `objects/`（`rm-branch` 明确不得删除提交与 blob 对象）。
- 本项目不做 zlib 压缩、不做对象打包（pack），与真实 Git 的 `objects/pack/` 无关，属于有意简化。

---

