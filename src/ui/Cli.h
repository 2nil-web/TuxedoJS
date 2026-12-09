#pragma once
#include "data/ScriptStore.h"
#include <string>
#include <vector>

namespace tuxjs {

struct LaunchRequest {
    enum class Kind { Gui, RunScript, Help, Version, Error } kind = Kind::Gui;
    std::string script;      // name or path
    std::string startup;     // override
    bool debug = false;
    bool json5 = false;
    std::string lang;        // system/en/fr/es
    std::string message;     // for help/error
    int exitCode = 0;
};

LaunchRequest parseCli(int argc, char** argv);
void printHelpConsole();

} // namespace tuxjs
