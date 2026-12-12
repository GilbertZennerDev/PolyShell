#include <iostream>
#include <vector>

int main() {
    std::vector<std::string> names = {"PolyShell", "C++", "Compiler"};
    std::cout << "Advanced Test:\n";
    for (const auto& name : names) {
        std::cout << "  - " << name << "\n";
    }
    return 0;
}
