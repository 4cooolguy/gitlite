#include "Refs.h"
#include "../include/Utils.h"
#include "../include/Repository.h"
#include <cstdio>


//把line简单处理一下，去掉\n和\r，使line可以放心食用
static std::string TreatedLine(std::string line) {
    size_t pos = line.find('\n');
    if (pos != std::string::npos) {
        line = line.substr(0, pos);
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line;
}
//让我们把当前在哪个分支给读出来，读出来分支名
std::string Refs::ReadHead() {
    std::string head = Utils::readContentsAsString(Repository::getGitliteDir() + "/HEAD");
    return TreatedLine(head);
}
//让我们把这个分支存的id给读出来
std::string Refs::ReadBranch(const std::string& branchname) {
    std::string branchpath = Repository::getGitliteDir() + "/refs/heads/" + branchname;
    if (!Utils::isFile(branchpath)) {
        std::string rbranchpath = Repository::getGitliteDir() + "/refs/remotes/" + branchname;
        if (!Utils::isFile(rbranchpath)) {
            return std::string();
        }
        return TreatedLine(Utils::readContentsAsString(rbranchpath));
    }
    return TreatedLine(Utils::readContentsAsString(branchpath));
}
//把id写到分支的文件里面，即让分支作为指针指向该id
void Refs::WriteBranch(const std::string& branchname, const std::string& id) {
    Utils::writeContents(Repository::getGitliteDir() + "/refs/heads/" + branchname, id + "\n");
}
//把当前的分支名字写到HEAD里面
void Refs::WriteHead(const std::string& headname) {
    Utils::writeContents(Repository::getGitliteDir() + "/HEAD", headname + '\n');
}
//让我们把这个tag存的id给读出来
std::string Refs::ReadTag(const std::string& tagname) {
    std::string tagpath = Repository::getGitliteDir() + "/refs/tags/" + tagname;
    if (!Utils::isFile(tagpath)) {
        return std::string();
    }
    return TreatedLine(Utils::readContentsAsString(tagpath));
}
//把id写到tag的文件里面，即让tag作为指针指向该id
void Refs::WriteTag(const std::string& tagname, const std::string& id) {
    Utils::writeContents(Repository::getGitliteDir() + "/refs/tags/" + tagname, id + "\n");
}
//把tags文件夹里面的tag的名字都列出来
std::vector<std::string> Refs::ListTag() {
    if (!Utils::isDirectory(Repository::getGitliteDir() + "/refs/tags")) return std::vector<std::string>{};
    return Utils::plainFilenamesIn(Repository::getGitliteDir() + "/refs/tags");
}
//读出remote仓库的真实路径
std::string Refs::ReadRemote(const std::string& remotename) {
    std::string remotepath = Repository::getGitliteDir() + "/remotes/" + remotename;
    if (!Utils::isFile(remotepath)) {
        return std::string();
    }
    return TreatedLine(Utils::readContentsAsString(remotepath));
}
//读出远程跟踪分支的id，也就是上一次fetch/pull之后记下的快照
std::string Refs::ReadRemoteBranch(const std::string& remotename, const std::string& branchname) {
    std::string branchpath = Repository::getGitliteDir() + "/refs/remotes/" + remotename + "/" + branchname;
    if(!Utils::isFile(branchpath)) {
        return std::string();
    }
    return TreatedLine(Utils::readContentsAsString(branchpath));
}
//将remote仓库真实路径写入
void Refs::WriteRemote(const std::string& remotename, const std::string& remotepath) {
    Utils::writeContents(Repository::getGitliteDir() + "/remotes/" + remotename, remotepath + "\n");
}
//把fetch回来的远程分支id记到跟踪分支文件里
void Refs::WriteRemoteBranch(const std::string& remotename, const std::string& branchname, const std::string& id) {
    Utils::writeContents(Repository::getGitliteDir() + "/refs/remotes/" + remotename + "/" + branchname, id + "\n");
}
//删掉远程配置和refs/remotes下它的整个跟踪目录
void Refs::RemoveRemote(const std::string& remotename) {
    std::remove((Repository::getGitliteDir() + "/remotes/" + remotename).c_str());
    std::string dir = Repository::getGitliteDir() + "/refs/remotes/" + remotename;
    for (const auto& branchname : Utils::plainFilenamesIn(dir)) {
        std::remove((dir + "/" + branchname).c_str());
    }
    rmdir(dir.c_str());
}
//读远程仓库里那个分支的真实id：远程目录不在就报错，分支文件不存在返回空串
std::string Refs::ReadRemoteBranchId(const std::string& remotename, const std::string& branchname) {
    const std::string remotepath = Refs::ReadRemote(remotename);
    if (remotepath.empty() || !Utils::isDirectory(remotepath)) {
        Utils::exitWithMessage("Remote directory not found.");
    }
    const std::string remotebranchpath = remotepath + "/refs/heads/" + branchname;
    if (!Utils::isFile(remotebranchpath)) {
        return std::string();
    }
    return TreatedLine(Utils::readContentsAsString(remotebranchpath));
}
