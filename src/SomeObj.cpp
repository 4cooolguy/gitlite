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
//把revision变成完整的id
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
//找到所有当前分支的祖先,并保存其id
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
//找出远程分支的全部祖先，提交内容直接去远程仓库里读
static std::set<std::string> GetRemoteAncestors(const std::string& remotepath, const std::string& remoteid) {
    std::set<std::string> ancestors;
    std::vector<std::string> ids;
    ids.push_back(remoteid);
    while(!ids.empty()) {
        std::string id = ids.back();
        ids.pop_back();
        if (ancestors.count(id)) continue;
        ancestors.insert(id);
        std::string timestamp, message;
        std::vector<std::string> parents;
        ParseCommit(ObjStore::ReadRemote(remotepath, id), timestamp, parents, message);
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

//把当前和给定两版内容拼成冲突文件，存成blob并返回id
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

//把一个文件id从curdir原样复制到givendir，已经有就跳过
static void copyfile(const std::string& curdir, const std::string& givendir, const std::string& id) {
    const std::string curpath = curdir + "/objects/" + id.substr(0, 2) + "/" + id.substr(2);
    const std::string givenpath = givendir + "/objects/" + id.substr(0, 2) + "/" + id.substr(2);
    if (Utils::isFile(givenpath)) return;
    Utils::writeContents(givenpath, Utils::readContentsAsString(curpath));
}

//这个后面偷懒，注释交给AI罢！

// ---------------- Subtask 1：init / add / commit / rm ----------------

//初始化仓库：建目录、写初始提交、让master指向它
void SomeObj::init() {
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

//把文件内容存成blob并放进暂存区；和HEAD里一样就取消暂存；被忽略的新文件直接静默跳过
void SomeObj::add(const std::string& filename) {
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

//把暂存区叠加到HEAD快照上写成新提交，并推进当前分支
void SomeObj::commit(const std::string& message) {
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

//跟踪的文件：删工作文件并记D；只暂存过的：撤销暂存；都不是就报错
void SomeObj::rm(const std::string& filename) {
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

//从HEAD开始沿第一个parent一路打印
void SomeObj::log() {
    std::string id = Refs::ReadBranch(Refs::ReadHead());

    while (!id.empty() && ObjStore::Has(id)) {
        std::vector<std::string> parents = PrintCommit(id);
        id = parents.empty() ? std::string() : parents[0];
    }
}

//收集本地分支、远程跟踪分支和标签，DFS全部可达提交，按时间戳降序、id升序打印
void SomeObj::globalLog() {
    std::vector<std::string> ids;
    std::map<std::string, long long> when;
    std::vector<std::string> branchnames, remotes, tags;
    branchnames = Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/heads");
    remotes = Utils::plainFilenamesIn(Repository::getGitliteDir() + "/remotes/");
    for (const auto& name : branchnames) {
        if(!Refs::ReadBranch(name).empty())
        ids.push_back(Refs::ReadBranch(name));
    }
    for (const auto& remotename : remotes) {
        std::vector<std::string> rbranchnames = Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/remotes/" + remotename);
        for (const auto& name : rbranchnames) {
            if(!Refs::ReadRemoteBranch(remotename, name).empty())
            ids.push_back(Refs::ReadRemoteBranch(remotename, name));
        }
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

//按字典序列出所有标签和它们指向的id
void SomeObj::listTags() {
    std::vector<std::string> tags = Refs::ListTag();
    for (auto tag : tags) {
        std::cout << tag << " " <<Refs::ReadTag(tag) << '\n';
    }
}
//给当前HEAD提交打标签；名字规范性main.cpp已经帮我查过了
void SomeObj::tag(const std::string& tagname) {
    if (!Refs::ReadTag(tagname).empty()) {
        Utils::exitWithMessage("A tag with that name already exists.");
    }
    std::string id = Refs::ReadBranch(Refs::ReadHead());
    Refs::WriteTag(tagname, id);
}

//给revision指向的提交打标签；revision先解析成完整id，解析不到就报错
void SomeObj::tag(const std::string& tagname, const std::string& revision) {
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

//打印五段：分支、已暂存、已删除、未暂存的修改、未跟踪文件
void SomeObj::status() {
    Index::Load();
    std::string id = Refs::ReadBranch(Refs::ReadHead());
    std::map<std::string, std::string> snapshot;
    if (!id.empty() && ObjStore::Has(id))
        snapshot = Commit::GetSnapshot(ObjStore::Read(id));

    std::cout << "=== Branches ===" << '\n';
    std::vector<std::string> branchnames;
    branchnames = Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/heads");
    for (const auto& remote : Utils::plainFilenamesIn(Repository::getGitliteDir() + "/remotes")) {
        for (const auto& name : Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/remotes/" + remote)) {
            branchnames.push_back(remote + "/" + name);
        }
    }
    std::sort(branchnames.begin(), branchnames.end());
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
//以当前HEAD创建新分支；名字规范性main.cpp已经帮我查过了
void SomeObj::branch(const std::string& name) {
    if(!Refs::ReadBranch(name).empty() || !Refs::ReadRemote(name).empty()) {
        Utils::exitWithMessage("A branch with that name already exists.");
    }
    Refs::WriteBranch(name, Refs::ReadBranch(Refs::ReadHead()));
}

//删除分支引用；不存在的不能删，当前分支也不能删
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

//切换分支：先查未跟踪文件，整体换工作区，再改HEAD并清空暂存区
void SomeObj::checkoutBranch(const std::string& branchname) {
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

//用HEAD里的版本覆盖工作区文件，暂存区不动
void SomeObj::checkoutFile(const std::string& filename) {
    std::string headid = Refs::ReadBranch(Refs::ReadHead());
    CoverFile(headid, filename);
}

//用指定revision里的版本覆盖工作区文件，暂存区不动
void SomeObj::checkoutFileInCommit(const std::string& revision, const std::string& filename) {
    CoverFile(revision, filename);
}

//把当前分支头移到指定提交，工作区整体切过去，HEAD本身不变
void SomeObj::reset(const std::string& revision) {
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

//把给定分支合并进当前分支：能快进就快进，否则三方合并，冲突就写冲突文件
void SomeObj::merge(const std::string& branchname) {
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

//登记一个远程仓库；远程名和本地分支名共用一个命名空间
void SomeObj::addRemote(const std::string& remotename, const std::string& remotepath) {
    if (!Refs::ReadRemote(remotename).empty() || !Refs::ReadBranch(remotename).empty()) {
        Utils::exitWithMessage("A remote with that name already exists.");
    }
    Refs::WriteRemote(remotename, remotepath);
}

//删除远程配置和它的远程跟踪分支
void SomeObj::rmRemote(const std::string& remotename) {
    if (Refs::ReadRemote(remotename).empty()) {
        Utils::exitWithMessage("A remote with that name does not exist.");
    }
    Refs::RemoveRemote(remotename);
}

//把当前分支推到远程分支：先确认能快进，再复制对象，最后写远程引用
void SomeObj::push(const std::string& remotename, const std::string& branchname) {
    const std::string remoteid = Refs::ReadRemoteBranchId(remotename, branchname);
    const std::string curname = Refs::ReadHead(), curid = Refs::ReadBranch(curname);
    const std::string remotepath = Refs::ReadRemote(remotename);
    if (!remoteid.empty() && !GetCurAncestors(curid).count(remoteid)) {
        Utils::exitWithMessage("Please pull down remote changes before pushing.");
    }
    for (const auto& ancid : GetCurAncestors(curid)) {
        copyfile(Repository::getGitliteDir(), remotepath, ancid);
        for (const auto& kv : Commit::GetSnapshot(ObjStore::Read(ancid))) {
            copyfile(Repository::getGitliteDir(), remotepath, kv.second);
        }
    }
    const std::string refpath = remotepath + "/refs/heads/" + branchname;
    Utils::writeContents(refpath, curid + "\n");
}

//把远程分支的对象取回本地并更新跟踪分支，不动HEAD、暂存区和工作区
void SomeObj::fetch(const std::string& remotename, const std::string& branchname) {
    const std::string remoteid = Refs::ReadRemoteBranchId(remotename, branchname);
    const std::string remotepath = Refs::ReadRemote(remotename);
    if (remoteid.empty()) {
        Utils::exitWithMessage("That remote does not have that branch.");
    }
    for (const auto& ancid : GetRemoteAncestors(remotepath, remoteid)) {
        copyfile(remotepath, Repository::getGitliteDir(), ancid);
        for (const auto& kv : Commit::GetSnapshot(ObjStore::ReadRemote(remotepath, ancid))) {
            copyfile(remotepath, Repository::getGitliteDir(), kv.second);
        }
    }
    Refs::WriteRemoteBranch(remotename, branchname, remoteid);
}

//先fetch，再把取回的分支merge进当前分支
void SomeObj::pull(const std::string& remotename, const std::string& branchname) {
    fetch(remotename, branchname);
    merge(remotename + "/" + branchname);
}

// ---------------- Bonus-2：diff / show ----------------

void SomeObj::diff() {
}

void SomeObj::diffWithCommit(const std::string&) {
}

void SomeObj::diffBetween(const std::string&, const std::string&) {
}

void SomeObj::show() {
}

void SomeObj::show(const std::string&) {
}
