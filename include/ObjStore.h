#ifndef OBJSTORE_H
#define OBJSTORE_H

#include <string>

class ObjStore {
public:
    static std::string Store(const std::string& type, const std::string& payload);
    static std::string GetPath(const std::string& id);
    static bool Has(const std::string& id);
    static std::string Read(const std::string& id);

    static std::string GetRemotePath(const std::string& remotepath, const std::string& id);
    static std::string ReadRemote(const std::string& remotepath, const std::string& id);
};

#endif // OBJSTORE_H
