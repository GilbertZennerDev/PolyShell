#pragma once
#include <string>

enum class UpdateState { Unknown, UpToDate, NeedsBuild, NeedsPull };

UpdateState decideUpdate(const std::string& built, const std::string& local, const std::string& remote);

std::string updateMessage(UpdateState state);

UpdateState checkForUpdate(const std::string& sourceDir, const std::string& builtCommit);
