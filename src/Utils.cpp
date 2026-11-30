#include "../include/Utils.h"
#include <cstdlib>
#include <iostream>
#include <sys/stat.h>
#include <cstring>

/** 通用工具函数集合（课程提供，只改了注释，代码不变）。
 *
 * 需要"算哈希 / 读写文件 / 判断文件是否存在 / 建目录 / 列目录 /
 * 打印并退出"时，都从这里找现成的函数，不要自己重写。
 */

// ===== SHA-1 的实现（课程提供）。外部只需用下面的 Utils::sha1 系列。 =====
namespace SHA1 {
    // 把 A~E 五个寄存器恢复成 SHA-1 的初始常量，每次计算前都要调用。
    void SHA::reset() {
        A = 0x67452301;
        B = 0xEFCDAB89;
        C = 0x98BADCFE;
        D = 0x10325476;
        E = 0xC3D2E1F0;
    }
    
    // 补位（padding）：末尾先放一个 0x80 字节，再补 0 直到长度是 64 的倍数，
    // 最后 8 个字节写入原始消息的比特数（大端序）。
    std::string SHA::padding(std::string message) {
        int originalLength = message.length();
        int newLength = ((originalLength + 8) + 63) / 64 * 64;
        std::string newMessage = message;
        newMessage.resize(newLength, 0);
        newMessage[originalLength] = static_cast<char>(0x80);
        int bitLength = originalLength * 8;
        for(int i = newLength - 1; i >= newLength - 8; i--) {
            newMessage[i] = bitLength % 256;
            bitLength /= 256;
        }
        return newMessage;
    }
    
    // 把一个 char 当成"无符号字节"转成 32 位字（先转 uint8_t，防止负数符号扩展）。
    SHA::WORD SHA::charToWord(char ch) {
        return (BYTE)ch;
    }
    
    // 循环左移 n 位（名字叫左移，实际是 rotate left：移出的高位补回低位）。
    SHA::WORD SHA::shiftLeft(WORD x, int n) {
        return (x >> (32 - n)) | (x << n);
    }
    
    // 从当前 64 字节块读出前 16 个字（大端），再扩展出第 16~79 个字。
    void SHA::getWord(std::string& message, int index) {
        for(int i = 0; i < 16; i++) {
            Word[i] = (charToWord(message[index + 4*i]) << 24) + 
                     (charToWord(message[index + 4*i + 1]) << 16) + 
                     (charToWord(message[index + 4*i + 2]) << 8) + 
                     charToWord(message[index + 4*i + 3]);
        }
        for(int i = 16; i < 80; i++) {
            Word[i] = shiftLeft(Word[i-3] ^ Word[i-8] ^ Word[i-14] ^ Word[i-16], 1);
        }
    }
    
    // 构造：先给 80 个扩展字分配空间，并重置寄存器。
    SHA::SHA() : Word(80) {
        reset();
    }
    
    // 第 t 轮使用的常量 K（共 80 轮，每 20 轮换一个常量）。
    SHA::WORD SHA::kt(int t) {
        if (t < 20)
            return 0x5a827999;
        else if (t < 40)
            return 0x6ed9eba1;
        else if (t < 60)
            return 0x8f1bbcdc;
        else
            return 0xca62c1d6;
    }
    
    // 第 t 轮使用的逻辑函数 f（共 80 轮，每 20 轮换一个公式）。
    SHA::WORD SHA::ft(int t, WORD B, WORD C, WORD D) {
        if (t < 20)
            return (B & C) | ((~B) & D);
        else if (t < 40)
            return B ^ C ^ D;
        else if (t < 60)
            return (B & C) | (B & D) | (C & D);
        else
            return B ^ C ^ D;
    }
    
    // 主流程：补位 → 每 64 字节做 80 轮压缩 → 把 A~E 拼成 40 位小写十六进制。
    std::string SHA::sha(std::string message) {
        reset();
        message = padding(message);
        int byteLength = message.length();
        for(int i = 0; i < byteLength; i += 64) {
            getWord(message, i);
            WORD a = A, b = B, c = C, d = D, e = E;
            for(int j = 0; j < 80; j++) {
                WORD temp = shiftLeft(a, 5) + ft(j, b, c, d) + e + kt(j) + Word[j];
                e = d;
                d = c;
                c = shiftLeft(b, 30);
                b = a;
                a = temp;
            }
            A += a;
            B += b;
            C += c;
            D += d;
            E += e;
        }
        std::stringstream ss;
        ss << std::hex;
        ss << std::setw(8) << std::setfill('0') << A;
        ss << std::setw(8) << std::setfill('0') << B;
        ss << std::setw(8) << std::setfill('0') << C;
        ss << std::setw(8) << std::setfill('0') << D;
        ss << std::setw(8) << std::setfill('0') << E;
        return ss.str();
    }
    
    // 全局唯一的 SHA 实例；sha() 开头会 reset，所以可以反复调用。
    SHA sha;
    
    // 对单个字符串求 SHA-1。
    std::string sha1(std::string message) {
        return sha.sha(message);
    }
    
    // 两段先拼接再求 SHA-1（std::string 拼接是二进制安全的，'\0' 会保留）。
    std::string sha1(std::string s1, std::string s2) {
        return sha1(s1 + s2);
    }
    
    // 四段先拼接再求 SHA-1。
    std::string sha1(std::string s1, std::string s2, std::string s3, std::string s4) {
        return sha1(s1 + s2 + s3 + s4);
    }
}

/* ===== SHA-1 哈希值 ===== */

/** 返回 s1 的 SHA-1，形式为 40 位小写十六进制。
 *  二进制安全：s1 里即使含 '\0' 也会全部参与计算。 */
std::string Utils::sha1(const std::string& s1) {
    return SHA1::sha1(s1);
}

/** 返回 s1+s2 拼接后的 SHA-1。 */
std::string Utils::sha1(const std::string& s1, const std::string& s2) {
    return SHA1::sha1(s1, s2);
}

/** 返回 s1+s2+s3+s4 拼接后的 SHA-1。 */
std::string Utils::sha1(const std::string& s1, const std::string& s2, 
                       const std::string& s3, const std::string& s4) {
    return SHA1::sha1(s1, s2, s3, s4);
}

/** 返回字节数组 data 全部内容拼接后的 SHA-1（二进制安全）。 */
std::string Utils::sha1(const std::vector<unsigned char>& data) {
    std::string str(data.begin(), data.end());
    return SHA1::sha1(str);
}

/* ===== 删除文件 ===== */

/** 删除 filepath 指向的文件，仅当它是普通文件。
 *  安全限制：如果它所在目录里没有 .gitlite，则拒绝删除并抛异常，
 *  防止误删仓库外的文件。
 *  真删掉了返回 true；文件不存在或不是普通文件返回 false。 */
bool Utils::restrictedDelete(const std::string& filepath) {
    // 找出父目录
    size_t pos = filepath.find_last_of("/\\");
    std::string parentDir = (pos == std::string::npos) ? "." : filepath.substr(0, pos);
    std::string gitliteDir = parentDir + "/.gitlite";

    if (!isDirectory(gitliteDir)) {
        throw std::invalid_argument("not .gitlite working directory");
    }
    
    if (isFile(filepath)) {
        return remove(filepath.c_str()) == 0;
    }
    return false;
}

 /* ===== 读写文件内容 ===== */

/** 把 filepath 的全部内容读成字节数组（二进制方式，不做换行转换）。
 *  不是普通文件或打不开时抛异常。 */
std::vector<unsigned char> Utils::readContents(const std::string& filepath) {
    if (!isFile(filepath)) {
        throw std::invalid_argument("must be a normal file");
    }
    
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        throw std::invalid_argument("cannot open file");
    }
    
    file.seekg(0, std::ios::end);
    size_t size = file.tellg();
    file.seekg(0, std::ios::beg);
    
    std::vector<unsigned char> contents(size);
    file.read(reinterpret_cast<char*>(contents.data()), size);
    
    return contents;
}

/** 把 filepath 的内容读成 std::string（同样是二进制读取，'\0' 不会被截断）。 */
std::string Utils::readContentsAsString(const std::string& filepath) {
    auto contents = readContents(filepath);
    return std::string(contents.begin(), contents.end());
}

/** 把 content 写入 filepath：不存在就新建，存在就整个覆盖。
 *  父目录不存在会自动创建；按 content.size() 写入，'\0' 也会写进去。
 *  打不开文件时抛异常。 */
void Utils::writeContents(const std::string& filepath, const std::string& content) {
    // 父目录不存在就先建出来
    size_t pos = filepath.find_last_of("/\\");
    if (pos != std::string::npos) {
        std::string parentDir = filepath.substr(0, pos);
        createDirectories(parentDir);
    }
    
    std::ofstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        throw std::invalid_argument("cannot create file");
    }
    
    file.write(content.c_str(), content.size());
}

/** 同上，只是内容以字节数组给出。 */
void Utils::writeContents(const std::string& filepath, const std::vector<unsigned char>& content) {
    // 父目录不存在就先建出来
    size_t pos = filepath.find_last_of("/\\");
    if (pos != std::string::npos) {
        std::string parentDir = filepath.substr(0, pos);
        createDirectories(parentDir);
    }
    
    std::ofstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        throw std::invalid_argument("cannot create file");
    }
    
    file.write(reinterpret_cast<const char*>(content.data()), content.size());
}

/** 列出目录 dirPath 下所有"普通文件"的名字：不含子目录，不含 . 和 ..，
 *  并按字典序排好。目录不存在或打不开时返回空列表（不抛异常）。 */
std::vector<std::string> Utils::plainFilenamesIn(const std::string& dirPath) {
    std::vector<std::string> files;
    
    DIR* dir = opendir(dirPath.c_str());
    if (dir == nullptr) {
        return files;
    }
    
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (entry->d_type == DT_REG) { // 只收普通文件
            files.push_back(std::string(entry->d_name));
        }
    }
    
    closedir(dir);
    std::sort(files.begin(), files.end());
    return files;
}

/* ===== 其它文件工具 ===== */

/** 把 first、second 拼成一条路径：自动跳过空串、避免重复斜杠，
 *  不会拼出 "a//b"。 */
std::string Utils::join(const std::string& first, const std::string& second) {
    if (first.empty()) return second;
    if (second.empty()) return first;
    
    if (first.back() == '/' || first.back() == '\\') {
        return first + second;
    }
    return first + "/" + second;
}

/** 三段版本的 join。 */
std::string Utils::join(const std::string& first, const std::string& second, const std::string& third) {
    return join(join(first, second), third);
}

/** 把 std::string 原样转成字节数组（内容不变，只是换个类型）。 */
std::vector<unsigned char> Utils::serialize(const std::string& obj) {
    return std::vector<unsigned char>(obj.begin(), obj.end());
}

/** 打印一行（自带换行并刷新输出）。 */
void Utils::message(const std::string& msg) {
    std::cout << msg << std::endl;
}

/** 打印 msg，然后立刻结束程序——注意退出码是 0（这是测试期望的行为）。 */
void Utils::exitWithMessage(const std::string& msg) {
    message(msg);
    std::exit(0);
}

/** 路径存在就返回 true（文件或目录都算）。 */
bool Utils::exists(const std::string& path) {
    struct stat buffer;
    return (stat(path.c_str(), &buffer) == 0);
}

/** 存在且是普通文件才返回 true（目录返回 false）。 */
bool Utils::isFile(const std::string& path) {
    struct stat buffer;
    if (stat(path.c_str(), &buffer) != 0) {
        return false;
    }
    return S_ISREG(buffer.st_mode);
}

/** 存在且是目录才返回 true（普通文件返回 false）。 */
bool Utils::isDirectory(const std::string& path) {
    struct stat buffer;
    if (stat(path.c_str(), &buffer) != 0) {
        return false;
    }
    return S_ISDIR(buffer.st_mode);
}

/** 递归创建整条路径：父目录不存在会先建父目录。
 *  全部创建成功或本来就有，返回 true。 */
bool Utils::createDirectories(const std::string& path) {
    if (path.empty()) return true;
    if (isDirectory(path)) return true;
    
    size_t pos = path.find_last_of("/\\");
    if (pos != std::string::npos) {
        std::string parent = path.substr(0, pos);
        if (!createDirectories(parent)) {
            return false;
        }
    }
    
    return mkdir(path.c_str(), 0755) == 0 || isDirectory(path);
}
