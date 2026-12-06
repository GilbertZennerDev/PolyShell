#pragma once
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace tools {

std::string lorem(int words, const std::string& firstLetters, std::mt19937& rng);

std::string charset(const std::string& name);
double entropyBits(size_t charsetSize, int length);
std::string password(const std::string& chars, int length);

enum class Kind { OnlyInA, OnlyInB, SizeDiffers, ContentDiffers, TypeDiffers,
                  Unreadable, ChangedDuringScan, CaseCollision, LinkNotFollowed };
enum class Verdict { Identical, Different, Inconclusive };

struct Item {
    Kind kind;
    std::string path;
    std::string detail;
    bool isDifference() const { return kind <= Kind::TypeDiffers; }
};

struct CompareResult {
    std::vector<Item> items;
    size_t filesCompared = 0, filesIdentical = 0, foldersCompared = 0;
    Verdict verdict() const;
};

CompareResult compareFolders(const std::string& a, const std::string& b);
std::string formatSize(uint64_t n);
std::string compareReport(const std::string& a, const std::string& b, const CompareResult& r);

std::vector<std::string> findNodeModules(const std::string& root);
size_t removeFolders(const std::vector<std::string>& dirs, std::vector<std::string>& failed);

}
