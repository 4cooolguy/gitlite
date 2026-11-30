#include "Refs.h"
#include "../include/Utils.h"
#include "../include/Repository.h"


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
    std::string branchPath = Repository::getGitliteDir() + "/refs/heads/" + branchname;
    if (!Utils::isFile(branchPath)) {
        return std::string();
    }
    return TreatedLine(Utils::readContentsAsString(branchPath));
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
