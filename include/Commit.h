#ifndef COMMIT_H
#define COMMIT_H

#include<map>
#include<string>
// 建议类：抽象一次提交（消息、时间戳、父提交、文件快照），可自由设计或删除。
// tag 是指向提交的仓库引用，不属于 Commit 对象自身。
class Commit {
    public:
       static std::map<std::string, std::string> GetSnapshot(const std::string& payload);
};
#endif // COMMIT_H
