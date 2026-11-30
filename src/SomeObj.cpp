#include "../include/SomeObj.h"
#include "../include/Utils.h" 
#include "../include/Repository.h"
#include "../include/ObjStore.h"   
#include "../include/Index.h"  
#include "../include/Refs.h" 
#include "../include/Commit.h"
#include "../include/Ignore.h"
#include<ctime>
#include<set>
#include<cstdio>
#include<queue>

SomeObj::SomeObj() {}
//通过revision，找到它所指代的完整idid
static std::string WholeCommit(const std::string& revision) {
    if (revision.empty()) return std::string();
    if ((revision.find('/') == std::string::npos) && (revision.find('\\') == std::string::npos) && !Refs::ReadTag(revision).empty()) return Refs::ReadTag(revision);
    if (revision.size() >40 || revision.find_first_not_of("0123456789abcdef") != std::string::npos) return std::string();
    std::vector<std::string> dirs;
    if (revision.size() >= 2) {
        dirs.push_back(revision.substr(0, 2));
    } else {
        const std::string s = "0123456789abcdef";
        for (auto c : s) {
            dirs.push_back(revision + c);
        }
    }
    std::string bestid;
    for (const auto& d : dirs) {
        for (const auto& tail : Utils::plainFilenamesIn(Repository::getGitliteDir() + "/objects/" + d)) {
            std::string id = d + tail;
            if (id.size() != 40 ) continue;
            std::string raw = Utils::readContentsAsString(ObjStore::GetPath(id));
            if (raw.compare(0, 7, "commit ") != 0) continue;
            if (id.compare(0, revision.size(), revision) != 0) continue;
            if (bestid.empty() || id < bestid) bestid = id;
        }
    }
    return bestid;
}
//处理快照，把快照拆分成各个有用的信息，比如时间戳，父提交id，message
static void ParseCommit(const std::string& payload, std::string& timestamp, std::vector<std::string>& parents, std::string& message) {
    timestamp.clear();
    parents.clear();
    message.clear();
    std::istringstream stream(payload);
    std::string line;
    bool inmsg = false;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) {
            inmsg = true;
            continue;
        }
        if (inmsg) {
            message += line + '\n';
            continue;
        }
        if (line.compare(0, 11, "timestamp: ") == 0) {
            timestamp = line.substr(11);
        } else if (line.compare(0, 8, "parent: ") == 0) {
            parents.push_back(line.substr(8));
        }
    }
}
//把commit打印出来
static std::vector<std::string> PrintCommit(const std::string& id) {
    std::string timestamp, message;
    std::vector<std::string> parents;
    ParseCommit(ObjStore::Read(id), timestamp, parents, message);
 
    std::cout << "===" << '\n';
    std::cout << "commit " << id << '\n';
    if (parents.size() == 2) {
        std::cout << "Merge: " << parents[0].substr(0, 7) << ' '
                  << parents[1].substr(0, 7) << '\n';
    }
    std::time_t t = std::stoll(timestamp);
    std::tm* lt = std::localtime(&t);
    char buf[64];
    std::strftime(buf, sizeof buf, "%a %b %d %H:%M:%S %Y %z", lt);
    std::cout << "Date: " << buf << '\n';
    Utils::message(message);
    return parents;
}
//找到revision代表的完整id，然后用这个id存的文件内容提取出快照，然后用快照里的文件替代目标文件
static void CoverFile(const std::string& revision, const std::string& filename) {
    std::string id = WholeCommit(revision);
    if (id.empty()) {
        Utils::exitWithMessage("No commit with that id exists.");
    }
    std::map<std::string, std::string> snapshot;
    snapshot = Commit::GetSnapshot(ObjStore::Read(id));
    if (!snapshot.count(filename)) {
        Utils::exitWithMessage("File does not exist in that commit.");
    }
    Utils::writeContents(filename, ObjStore::Read(snapshot[filename]));
}
//判断目前提交里的文件是不是没被跟踪
static bool CheckUntracked(const std::map<std::string, std::string>& cursnap, const std::map<std::string, std::string>& tarsnap) {
    for (const auto& kv : tarsnap) {
        const std::string name = kv.first;
        if (cursnap.count(name) || Index::added.count(name)) continue;
        if (!Utils::isFile(name)) continue;
        if (Ignore::Isignored(name)) continue;
        return false;
    }
    return true;
}
//把当前提交里的文件修改成目标提交里的文件，如果目标提交里面没有这个文件，就删除
static void TransSnapshot(const std::map<std::string, std::string>& cursnap, const std::map<std::string, std::string>& tarsnap) {
    for (const auto& kv :tarsnap) {
        const std::string name = kv.first;
        const std::string id = kv.second;
        Utils::writeContents(name, ObjStore::Read(id));
    }
    for (const auto& kv : cursnap) {
        if (Utils::isFile(kv.first) && !tarsnap.count(kv.first)) {
            Utils::restrictedDelete(kv.first);
        }
    }
}
//找到所有当前分支的祖先
static std::set<std::string> GetCurAncestors(const std::string& curid) {
    std::set<std::string> ancestors;
    std::vector<std::string> ids;
    ids.push_back(curid);
    while(!ids.empty()) {
        std::string id = ids.back();
        ids.pop_back();
        if (ancestors.count(id)) continue;
        ancestors.insert(id);
        std::string timestamp, message;
        std::vector<std::string> parents;
        ParseCommit(ObjStore::Read(id), timestamp, parents, message);
        for (const auto& p : parents) ids.push_back(p);
    }
    return ancestors;
}
//找到当前分支和目标分支的分割点，返回分割点的id
static std::string FindSplitPoint(const std::string& curid,const std::string& givenid) {
    std::set<std::string> curanc = GetCurAncestors(curid);
    std::queue<std::string> ids;
    std::set<std::string> vis;
    ids.push(givenid); 
    while (!ids.empty()) {
        std::string id = ids.front();
        ids.pop();
        if (curanc.count(id)) return id;
        if (vis.count(id)) continue;
        vis.insert(id);
        std::string timestamp, message;
        std::vector<std::string> parents;
        ParseCommit(ObjStore::Read(id), timestamp, parents, message);
        for (const auto& p : parents) ids.push(p);
    }
    return std::string();
}

static std::string ConflictFile(const std::string& curid,const std::string& givenid) {
    std::string cur = curid.empty() ? "" : ObjStore::Read(curid);
    std::string given = givenid.empty() ? "" : ObjStore::Read(givenid);
    if (!cur.empty() && cur.back() != '\n') cur += '\n';
    if (!given.empty() && given.back() != '\n') given += '\n';
    std::string payload = "<<<<<<< HEAD\n" + cur + "=======\n" + given + ">>>>>>>\n";
    return ObjStore::Store("blob", payload);
}
//合并之后要提交一下
static std::string mergecommit(const std::string& par1, const std::string& par2, 
    const std::map<std::string, std::string>& snapshot, const std::string& message) {
    std::string payload;
    payload += "type: commit\n";
    payload += "timestamp: " + std::to_string(std::time(nullptr)) + '\n';
    payload += "parent: " + par1 + '\n';
    payload += "parent: " + par2 + '\n';
    for (const auto& kv : snapshot) {
        payload += "file: " + kv.second + " " + kv.first + '\n';
    }
    payload += '\n';
    payload += message + '\n';
    return ObjStore::Store("commit", payload);
}
// ---------------- Subtask 1：init / add / commit / rm ----------------

void SomeObj::init() {
    // TODO: 创建 .gitlite 目录、initial commit 与 master 分支
    if (Utils::exists(Repository::getGitliteDir())) {
        Utils::exitWithMessage("A Gitlite version-control system already exists in the current directory.");
    }

    Utils::createDirectories(Repository::getGitliteDir() + "/objects");
    Utils::createDirectories(Repository::getGitliteDir() + "/refs/heads");

    const std::string payload = "type: commit\ntimestamp: 0\n\ninitial commit\n";
    const std::string id = ObjStore::Store("commit", payload);
    
    Refs::WriteBranch("master", id);
    Refs::WriteHead("master");

    Index::Clear();
    Index::Save();
}

void SomeObj::add(const std::string& filename) {
    // TODO: 将文件的当前内容加入暂存区
    if (!Utils::isFile(filename)) {
        Utils::exitWithMessage("File does not exist.");
    }

    std::string content = Utils::readContentsAsString(filename);
    std::string id = ObjStore::Store("blob", content);
    
    Index::Load();
    std::string curid = Refs::ReadBranch(Refs::ReadHead());
    if (!curid.empty() && ObjStore::Has(curid)) {
        std::map<std::string, std::string> snapshot = Commit::GetSnapshot(ObjStore::Read(curid));
        if (Ignore::Isignored(filename) && !snapshot.count(filename)  && !Index::added.count(filename) &&!Index::removed.count(filename)) {
            return ;
        }
        if (snapshot.count(filename) && id == snapshot[filename]) { 
            Index::added.erase(filename);
            Index::removed.erase(filename);
            Index::Save();
            return ;
        } 
    }
    Index::added[filename] = id;
    Index::removed.erase(filename);
    Index::Save();
}

void SomeObj::commit(const std::string& message) {
    // TODO: 将暂存区保存为新提交，并推进当前分支
    if (message.empty()) {
        Utils::exitWithMessage("Please enter a commit message.");
    }
    
    Index::Load();
    if (Index::added.empty() && Index::removed.empty()) {
        Utils::exitWithMessage("No changes added to the commit.");
    }

    std::string dadid = Refs::ReadBranch(Refs::ReadHead());
    std::map<std::string, std::string> dadsnap = Commit::GetSnapshot(ObjStore::Read(dadid));

    for (const auto& line : Index::added ) {
        dadsnap[line.first] = line.second;
    }
    for (const auto& name : Index::removed ) {
        dadsnap.erase(name);
    }

    std::string payload;
    payload += "type: commit\n";
    payload += "timestamp: " + std::to_string(std::time(nullptr)) + '\n';
    payload += "parent: " + dadid + '\n';
    for (const auto& kv : dadsnap) {
        payload += "file: " + kv.second + ' ' + kv.first + '\n';
    }
    payload += '\n';
    payload += message + '\n';

    std::string id = ObjStore::Store("commit", payload);
    Refs::WriteBranch(Refs::ReadHead(), id);
    Index::Clear();
    Index::Save();
}

void SomeObj::rm(const std::string& filename) {
    // TODO: 将文件取消暂存，或标记为待删除
    Index::Load();
    std::string curid = Refs::ReadBranch(Refs::ReadHead());
    std::map<std::string, std::string> snapshot;
    if (!curid.empty() && ObjStore::Has(curid)) {
        snapshot = Commit::GetSnapshot(ObjStore::Read(curid));
    }
    bool tracked = (snapshot.count(filename) > 0);
    if (tracked) {
        Index::added.erase(filename);
        Index::removed.insert(filename);
        Index::Save();
        if (Utils::isFile(filename)) {
            Utils::restrictedDelete(filename);
        }
        return ;
    }
    if (!tracked && (Index::added.count(filename) || Index::removed.count(filename))) {
        Index::added.erase(filename);
        Index::removed.erase(filename);
        Index::Save();
        return ;
    }
    Utils::exitWithMessage("No reason to remove the file.");
}

// ---------------- Subtask 2：log / global-log / tag ----------------

void SomeObj::log() {
    // TODO: 从当前提交沿第一个父提交打印日志
    std::string id = Refs::ReadBranch(Refs::ReadHead());

    while (!id.empty() && ObjStore::Has(id)) {
        std::vector<std::string> parents = PrintCommit(id);
        id = parents.empty() ? std::string() : parents[0];
    }
}

void SomeObj::globalLog() {
    // TODO: 从所有本地分支、远程跟踪分支和标签出发，输出全部可达提交并按规范排序
    std::vector<std::string> ids;
    std::map<std::string, long long> when;
    std::vector<std::string> branchnames, tags;
    branchnames = Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/heads");
    for (auto name : branchnames) {
        if(!Refs::ReadBranch(name).empty())
        ids.push_back(Refs::ReadBranch(name));
    }
    tags = Refs::ListTag();
    for (auto tag : tags) {
        if(!Refs::ReadTag(tag).empty())
        ids.push_back(Refs::ReadTag(tag));
    }
    std::set<std::string> vis;
    while(!ids.empty()) {
        auto id = ids.back();
        ids.pop_back();
        if (vis.count(id)) continue;
        vis.insert(id);
        std::string timestamp, message;
        std::vector<std::string> parents;
        ParseCommit(ObjStore::Read(id), timestamp, parents, message);
        when[id] = std::stoll(timestamp);
        for (const auto& p : parents) ids.push_back(p);
    }
    std::vector<std::string> order(vis.begin(), vis.end());
    std::sort(order.begin(), order.end(), [&when](const std::string& a, const std::string& b){
        if(when[a] != when[b]) return when[a] > when[b];
        return a < b;
    });
    for (auto id : order) PrintCommit(id);
}

void SomeObj::listTags() {
    // TODO: 按字典序打印所有标签及其目标提交 id
    std::vector<std::string> tags = Refs::ListTag();
    for (auto tag : tags) {
        std::cout << tag << " " <<Refs::ReadTag(tag) << '\n';
    }
}
//tag主函数已经帮我判断规范性了，那我就不写了
void SomeObj::tag(const std::string& tagname) {
    if (!Refs::ReadTag(tagname).empty()) {
        Utils::exitWithMessage("A tag with that name already exists.");
    }
    std::string id = Refs::ReadBranch(Refs::ReadHead());
    Refs::WriteTag(tagname, id);
    // TODO: 为当前提交创建轻量标签
}

void SomeObj::tag(const std::string& tagname, const std::string& revision) {
    // TODO: 为指定提交或标签所指提交创建轻量标签
    if (!Refs::ReadTag(tagname).empty()) {
        Utils::exitWithMessage("A tag with that name already exists.");
    }
    std::string id = WholeCommit(revision);
    if (id.empty()) {
        Utils::exitWithMessage("No commit with that id exists.");
    }
    Refs::WriteTag(tagname, id);
}

// ---------------- Subtask 3：status / branch / rm-branch ----------------

void SomeObj::status() {
    Index::Load();
    std::string id = Refs::ReadBranch(Refs::ReadHead());
    std::map<std::string, std::string> snapshot;
    if (!id.empty() && ObjStore::Has(id)) 
        snapshot = Commit::GetSnapshot(ObjStore::Read(id));
    
    std::cout << "=== Branches ===" << '\n';
    std::vector<std::string> branchnames;
    branchnames = Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/heads");
    for (const auto name : branchnames) {
        if(name == Refs::ReadHead()) std::cout << "*";
        std::cout << name << '\n';
    }
    std::cout << '\n';
    std::cout << "=== Staged Files ===" << '\n';
    for (const auto kv : Index::added) {
        std::cout << kv.first << '\n';
    }
    std::cout << '\n';
    std::cout << "=== Removed Files ===" << '\n';
    for (const auto name : Index::removed) {
        std::cout << name << '\n';
    }
    std::cout << '\n';
    std::cout << "=== Modifications Not Staged For Commit ===" << '\n';
    std::map<std::string, std::string> modi;
    for (const auto& kv : snapshot) {
        const auto& name = kv.first;
        const auto& id = kv.second;
        if (Index::added.count(name) || Index::removed.count(name)) continue;
        if (!Utils::isFile(name)) {
            modi[name] = "deleted";
        } else if (Utils::readContentsAsString(name) != ObjStore::Read(id)) {
            modi[name] = "modified";
        }
    }
    for (const auto& kv : Index::added) {
        const auto& name = kv.first;
        const auto& id = kv.second;
        if(!Utils::isFile(name)) {
            modi[name] = "deleted";
        } else if (Utils::readContentsAsString(name) != ObjStore::Read(id)) {
            modi[name] = "modified";
        }
    }
    for (const auto& kv : modi) {
        std::cout << kv.first << " (" << kv.second << ")" << '\n'; 
    }
    std::cout << '\n';
    std::cout << "=== Untracked Files ===" << '\n';
    for (const auto& name : Utils::plainFilenamesIn(".")) {
        if (Index::added.count(name)) continue;
        if (snapshot.count(name) && Index::removed.count(name)) {
            std::cout << name << '\n';
            continue;
        }
        if (snapshot.count(name)) continue;
        if (Ignore::Isignored(name)) continue;
        std::cout << name << '\n';
    }
}
//branchname已经帮我判断规范性了，那我不写了
void SomeObj::branch(const std::string& name) {
    if(!Refs::ReadBranch(name).empty()) {
        Utils::exitWithMessage("A branch with that name already exists.");
    }
    Refs::WriteBranch(name, Refs::ReadBranch(Refs::ReadHead()));
}

void SomeObj::rmBranch(const std::string& name) {
    if(Refs::ReadBranch(name).empty()) {
        Utils::exitWithMessage("A branch with that name does not exist.");
    }
    if (name == Refs::ReadHead()) {
        Utils::exitWithMessage("Cannot remove the current branch.");
    }
    std::remove((Repository::getGitliteDir() + "/refs/heads/" + name).c_str());
}

// ---------------- Subtask 4：checkout / reset ----------------

void SomeObj::checkoutBranch(const std::string& branchname) {
    // TODO: 切换到指定分支
    if (Refs::ReadBranch(branchname).empty()) {
        Utils::exitWithMessage("No such branch exists.");
    } 
    if (branchname == Refs::ReadHead()) {
        Utils::exitWithMessage("No need to checkout the current branch.");
    }
    Index::Load();
    const std::string curid = Refs::ReadBranch(Refs::ReadHead());
    const std::map<std::string, std::string> cursnap = Commit::GetSnapshot(ObjStore::Read(curid));
    const std::map<std::string, std::string> tarsnap = Commit::GetSnapshot(ObjStore::Read(Refs::ReadBranch(branchname)));
    if (!CheckUntracked(cursnap, tarsnap)) {
        Utils::exitWithMessage("There is an untracked file in the way; delete it, or add and commit it first.");
    } 
    TransSnapshot(cursnap, tarsnap);
    Refs::WriteHead(branchname);
    Index::Clear();
    Index::Save();
}

void SomeObj::checkoutFile(const std::string& filename) {
    // TODO: 用当前提交中的版本覆盖工作目录中的文件
    std::string headid = Refs::ReadBranch(Refs::ReadHead());
    CoverFile(headid, filename);
}

void SomeObj::checkoutFileInCommit(const std::string& revision, const std::string& filename) {
    // TODO: 用指定 revision 的版本覆盖工作文件，支持标签与 id 缩写
    CoverFile(revision, filename);
}

void SomeObj::reset(const std::string& revision) {
    // TODO: 解析 revision，检出指定提交并移动当前分支头
    const std::string id = WholeCommit(revision);
    if (id.empty()) {
        Utils::exitWithMessage("No commit with that id exists.");
    }
    Index::Load();
    const std::string curid = Refs::ReadBranch(Refs::ReadHead());
    const std::map<std::string, std::string> cursnap = Commit::GetSnapshot(ObjStore::Read(curid));
    const std::map<std::string, std::string> tarsnap = Commit::GetSnapshot(ObjStore::Read(id));
    if (!CheckUntracked(cursnap, tarsnap)) {
        Utils::exitWithMessage("There is an untracked file in the way; delete it, or add and commit it first.");
    } 
    TransSnapshot(cursnap, tarsnap);
    Refs::WriteBranch(Refs::ReadHead(), id);
    Index::Clear();
    Index::Save();
}

// ---------------- Subtask 5：merge ----------------

void SomeObj::merge(const std::string& branchname) {
    // TODO: 将指定分支合并到当前分支
    Index::Load();
    if (!Index::added.empty() || !Index::removed.empty()) {
        Utils::exitWithMessage("You have uncommitted changes.");
    }    
    const std::string curname = Refs::ReadHead();
    if (curname == branchname) {
        Utils::exitWithMessage("Cannot merge a branch with itself.");
    }
    const std::string curid = Refs::ReadBranch(curname);
    const std::string givenid = Refs::ReadBranch(branchname);
    if (givenid.empty()) {
        Utils::exitWithMessage("A branch with that name does not exist.");
    }
    const std::string splitid = FindSplitPoint(curid, givenid);
    if (splitid == givenid) {
        Utils::message("Given branch is an ancestor of the current branch.");
        return ;
    }
    std::map<std::string, std::string> cursnap = Commit::GetSnapshot(ObjStore::Read(curid));
    std::map<std::string, std::string> givensnap = Commit::GetSnapshot(ObjStore::Read(Refs::ReadBranch(branchname)));
    if (splitid == curid) {
        if (!CheckUntracked(cursnap, givensnap)) {
            Utils::exitWithMessage("There is an untracked file in the way; delete it, or add and commit it first.");
        } 
        TransSnapshot(cursnap, givensnap);
        Refs::WriteBranch(curname, givenid);
        Index::Clear();
        Index::Save();
        Utils::message("Current branch fast-forwarded.");
        return ;
    }
    std::map<std::string, std::string> splitsnap = Commit::GetSnapshot(ObjStore::Read(splitid));
    std::map<std::string, std::string> mergedsnap;
    bool conflict = false;
    std::set<std::string> names;
    for (const auto& kv :splitsnap) names.insert(kv.first);
    for (const auto& kv :cursnap) names.insert(kv.first);
    for (const auto& kv :givensnap) names.insert(kv.first);
    for (const auto& name : names) {
        std::string c = cursnap.count(name) ? cursnap[name] : "";
        std::string g = givensnap.count(name) ? givensnap[name] : "";
        std::string s = splitsnap.count(name) ? splitsnap[name] : "";
        std::string m;
        if (c == s) m = g;
        else if (g == s) m = c;
        else if (c == g) m = c;
        else {
            m = ConflictFile(c, g);
            conflict = true;
        }
        
        if (!m.empty()) mergedsnap[name] = m;
    }
    
    for (const auto& kv : mergedsnap) {
        const std::string name = kv.first;
        if(cursnap.count(name)) continue;
        if(!Utils::isFile(name)) continue;
        if(Index::added.count(name)) continue;
        if(Ignore::Isignored(name)) continue;
        Utils::exitWithMessage("There is an untracked file in the way; delete it, or add and commit it first.");
    }
    
    for (const auto& kv : mergedsnap) {
        const std::string name = kv.first;
        const std::string id = kv.second;
        if(cursnap.count(name) && cursnap[name] == id) continue;
        Utils::writeContents(name, ObjStore::Read(id));
    }
    
    for (const auto& kv : cursnap) {
        if (!mergedsnap.count(kv.first) && Utils::isFile(kv.first)) Utils::restrictedDelete(kv.first);
    }
    if (conflict) {
        Utils::message("Encountered a merge conflict.");
    }
    std::string message = "Merged " + branchname + " into " + curname + ".";
    std::string mergedid = mergecommit(curid, givenid, mergedsnap, message);
    Refs::WriteBranch(curname, mergedid);
    Index::Clear();
    Index::Save();
}

// ---------------- Bonus-1：add-remote / rm-remote / push / fetch / pull ----------------

void SomeObj::addRemote(const std::string&, const std::string&) {
    // TODO: 保存远程仓库地址
}

void SomeObj::rmRemote(const std::string&) {
    // TODO: 删除远程仓库信息
}

void SomeObj::push(const std::string&, const std::string&) {
    // TODO: 将当前分支的提交推送到远程分支
}

void SomeObj::fetch(const std::string&, const std::string&) {
    // TODO: 将远程分支的提交与 blob 复制到本地
}

void SomeObj::pull(const std::string&, const std::string&) {
    // TODO: fetch 后将取回的分支合并到当前分支
}

// ---------------- Bonus-2：diff / show ----------------

void SomeObj::diff() {
    // TODO: 比较当前提交与工作目录并输出差异，无差异时不输出
}

void SomeObj::diffWithCommit(const std::string&) {
    // TODO: 解析 revision，比较指定提交与工作目录，无差异时不输出
}

void SomeObj::diffBetween(const std::string&, const std::string&) {
    // TODO: 解析两个 revision 并比较对应提交，无差异时不输出
}

void SomeObj::show() {
    // TODO: 显示当前提交及其相对第一父提交的差异
}

void SomeObj::show(const std::string&) {
    // TODO: 显示指定提交或标签及其相对第一父提交的差异
}
