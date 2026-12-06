#pragma once
#include <string>

#include "Direction.h"

std::string translateLine(const std::string& line, Direction dir);
std::string arrowToPipe(const std::string& s);

bool bashInputIncomplete(const std::string& text);
std::string joinBashBlock(const std::string& text);
