#ifndef REFS_H
#define REFS_H

#include <string>
#include<vector>

class Refs {
public:
    static std::string ReadHead();
    static std::string ReadBranch(const std::string& branchname);
    static void WriteBranch(const std::string& branchname, const std::string& id);
    static void WriteHead(const std::string& headname);

    static std::string ReadTag(const std::string& tagname);
    static void WriteTag(const std::string& tagname, const std::string& id);
    static std::vector<std::string> ListTag();
};

#endif // REFS_H