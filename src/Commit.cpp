#include "../include/Commit.h"

#include<sstream>
//从内容里获取快照
std::map<std::string, std::string> Commit::GetSnapshot(const std::string& payload) {
    std::map<std::string, std::string> snapshot;
    std::istringstream stream(payload);
    std::string line;
    while(std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) break; //空行之后是提交力
        if (line.rfind("file:", 0) != 0) continue; //只要file：，其他跳
        if (line.size() < 47) continue; //bad line! skip
        std::string id = line.substr(6, 40);
        std::string name = line.substr(47);
        snapshot[name] = id;
    }
    return snapshot;
}
// 建议类 Commit 的实现文件，可按需使用或删除。
