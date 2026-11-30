#ifndef INDEX_H
#define INDEX_H

#include <string>
#include <map>
#include <set>

class Index {
    public:
        static std::map<std::string, std::string> added;
        static std::set<std::string> removed; 
        
        static void Load();
        static void Save();
        static void Clear();
};
#endif // INDEX_H