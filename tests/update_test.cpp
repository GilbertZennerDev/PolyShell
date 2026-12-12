#include <iostream>

#include "UpdateCheck.h"

int main() {
    struct { const char *built, *local, *remote; UpdateState want; } cases[] = {
        {"a", "a", "a", UpdateState::UpToDate},
        {"a", "a", "", UpdateState::UpToDate},
        {"a", "b", "b", UpdateState::NeedsBuild},
        {"a", "b", "", UpdateState::NeedsBuild},
        {"a", "a", "c", UpdateState::NeedsPull},
        {"a", "b", "c", UpdateState::NeedsPull},
        {"unknown", "b", "c", UpdateState::Unknown},
        {"", "b", "c", UpdateState::Unknown},
        {"a", "", "c", UpdateState::Unknown},
    };
    int failed = 0;
    for (const auto& c : cases)
        if (decideUpdate(c.built, c.local, c.remote) != c.want) {
            ++failed;
            std::cout << "FAIL decideUpdate(" << c.built << "," << c.local << "," << c.remote << ")\n";
        }
    if (updateMessage(UpdateState::UpToDate) != "" || updateMessage(UpdateState::NeedsBuild).empty()) ++failed;
    std::cout << (failed ? "FAILED\n" : "update_test: all passed\n");
    return failed ? 1 : 0;
}
