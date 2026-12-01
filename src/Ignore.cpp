#include "../include/Ignore.h"
#include "../include/Utils.h"
//用匹配规则看看可匹配上了
static bool Match(const std::string& rule, const std::string& filename) {
    size_t i = 0, j = 0;
    while (i < rule.size()) {
        char c = rule[i];
        if (c == '*') {
            for (size_t k = j; k <= filename.size(); k++) {
                if (Match(rule.substr(i + 1), filename.substr(k))) return true;
            }
            return false;
        } else if (j >= filename.size()) { //又不是*，filename还都配完了，rule还有，包错的
            return false;
        } else if (c == '\\' && i < rule.size() - 1) { // 转义转一波
            if (filename[j] != rule[i + 1]) return false;
            i += 2;
            j++;
        } else if (c == '?') {
            i++;
            j++;
        } else {
            if (filename[j] != rule[i]) return false;
            i++;
            j++;
        }
    }
    return j == filename.size(); //rule配完了，filename还没结束，包错的
}
//看看这个文件可是被忽略了
bool Ignore::Isignored (const std::string& filename) {
    const std::string path = ".gitliteignore";
    if (!Utils::isFile(path)) return false;
    std::istringstream stream(Utils::readContentsAsString(path));
    std::string line;
    bool isignored = false;
    while (std::getline(stream,line)) {
        if(!line.empty() && line.back() == '\r') line.pop_back();
        if(line.empty() || line[0] == '#') continue;
        bool invert = true;
        size_t i = 0;
        if (line[0] == '!') {
            invert = false;
            i = 1;
        }
        if (i < line.size() && line[i] == '/') i++;
        if (Match(line.substr(i), filename)) {
            isignored = invert;
        }
    }
    return isignored;
}
