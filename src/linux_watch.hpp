#pragma once
#include <string>
#include <vector>

#include "opened.hpp"

// Runs the command and looks at each delete and rename before it happens. Every call goes on as it is.
// Returns a message if that is not possible here.
std::string watchCommand(const std::vector<std::string>& command, Watched& out);
