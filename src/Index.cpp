#include "../include/Index.h"
#include "../include/Utils.h"
#include "../include/Repository.h"

#include<sstream>

std::map<std::string, std::string> Index::added;
std::set<std::string> Index::removed;

//把暂存区内容通通清空！
void Index::Clear() {
    added.clear();
    removed.clear();
}
//把暂存区的内容一条条拆出来，保存到added和removed里面
//每次要调用暂存区的时候，就重载一下
void Index::Load() {
    Clear();
    std::string path = Repository::getGitliteDir() + "/index";
    if (!Utils::isFile(path)) return ; 
    std::string content = Utils::readContentsAsString(path);
    std::string line;
    std::istringstream stream(content);
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) continue;
        if (line[0] == 'A') {
            if (line.size() < 43) continue;
            std::string id = line.substr(2, 40);
            std::string filename = line.substr(43);
            added[filename] = id;
        } else if (line[0] == 'D') {
            if (line.size() < 3) continue;
            std::string filename = line.substr(2);
            removed.insert(filename);
        }
    }
}
//把added和removed里面存的东西吐出来，按照字典序拼好好
//每次命令搞结束了，就给暂存区保存一下结个尾
void Index::Save() {
    std::set<std::string> names;
    for (const auto& addeds : added) names.insert(addeds.first);
    for (const auto& name : removed) names.insert(name);
    std::string text;
    for (const auto& name : names) {
        auto it = added.find(name);
        if (it != added.end()) {
            text += "A " + it->second + " " + name + '\n';
        } else {
            text += "D " + name + '\n';
        }
    }
    Utils::writeContents(Repository::getGitliteDir() + "/index", text);
}
