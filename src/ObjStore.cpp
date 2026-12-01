#include "../include/ObjStore.h"
#include "../include/Utils.h"
#include "../include/Repository.h"

//通过id找到路径，id就是文件夹+文件名
std::string ObjStore::GetPath(const std::string& id) {
    return Repository::getGitliteDir() + "/objects/" + id.substr(0, 2) + "/" + id.substr(2);
}

//和GetPath一样，只是把.gitlite换成远程仓库的路径
std::string ObjStore::GetRemotePath(const std::string& remotepath, const std::string& id) {
    return remotepath + "/objects/" + id.substr(0, 2) + "/" + id.substr(2);
}
//判断id是否存在，也就是判断文件内容是不是存在
bool  ObjStore::Has(const std::string& id) {
    return Utils::isFile(GetPath(id));
}
//将内容算成id，然后把文件内容写进id表示路径的文件里
std::string ObjStore::Store(const std::string& type, const std::string& payload) {
    std::string header = type + " " + std::to_string(payload.size()) + '\0';
    std::string id = Utils::sha1(header + payload);
    if (!Has(id)) {
        Utils::writeContents(GetPath(id), header + payload);
    }
    return id;
}
//通过id找到文件，然后把信头去了读内容
std::string ObjStore::Read(const std::string& id) {
    std::string payload = Utils::readContentsAsString(GetPath(id));
    size_t pos = payload.find('\0');
    if (pos == std::string::npos) {
        return std::string();
    }
    return payload.substr(pos + 1);
}

//和Read一样，只是从远程仓库的对象目录里读
std::string ObjStore::ReadRemote(const std::string& remotepath, const std::string& id) {
    std::string payload = Utils::readContentsAsString(GetRemotePath(remotepath, id));
    size_t pos = payload.find('\0');
    if (pos == std::string::npos) {
        return std::string();
    }
    return payload.substr(pos + 1);
}
