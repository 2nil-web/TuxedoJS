#include "ui/Cli.h"
#include "core/Version.h"
#include "i18n/I18n.h"
#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <iostream>
#include <string>
#include <vector>

namespace tuxjs
{

static std::string helpText()
{
  std::string s;
  s += "TuxedoJS for PC " + std::string(sm::kVersion) + "\n\n";
  s += "Usage:\n";
  s += "  tuxjs                         Open script store\n";
  s += "  tuxjs <script-name>           Run a script from the store\n";
  s += "  tuxjs <path.js>               Run an external script file\n";
  s += "  tuxjs --run <name|path>       Run a script\n";
  s += "  tuxjs --debug <name|path>     Run with debug console\n";
  s += "  tuxjs --check <path.js>       Validate script (no window)\n";
  s += "  tuxjs --startup <fn> ...      Startup function (overrides script setting)\n";
  s += "  tuxjs --lang <en|fr|es>       UI language\n";
  s += "  tuxjs --json5                 Enable JSON5 parsing\n";
  s += "  tuxjs --help                  Show this help\n";
  s += "  tuxjs --version               Show version\n\n";
  s += "Notes:\n";
  s += "  - Store directory: %USERPROFILE%\\.config\\tuxjs (scripts.json, settings.json, keys/, scripts/)\n";
  s += "  - SSH keys are read from %USERPROFILE%\\.config\\tuxjs\\keys (keyId). No secret is exposed to JS.\n";
  s += "  - External scripts run with main() by default; use --startup to choose a function.\n";
  s += "  - SSH: tux.ssh.connect({host,port,user,keyId,password,strictHostKeyChecking|knownHost,timeoutMs}) returns a conn.\n";
  s += "    keyId refers to an imported key name in .config/tuxjs/keys. strictHostKeyChecking:false (or knownHost:'ignore') skips host key check. timeoutMs defaults to 15000 ms (range 1000..600000; aliases: timeout, timeOutMs).\n";
  return s;
}

void printHelpConsole()
{
  std::cout << helpText() << std::endl;
}

LaunchRequest parseCli(int argc, char **argv)
{
  LaunchRequest r;
  std::vector<std::string> args;
  for (int i = 1; i < argc; i++)
    args.emplace_back(argv[i] ? argv[i] : "");
  for (size_t i = 0; i < args.size(); i++)
  {
    const std::string &a = args[i];
    if (a == "--help" || a == "-h")
    {
      r.kind = LaunchRequest::Kind::Help;
      r.message = helpText();
      return r;
    }
    if (a == "--version" || a == "-v")
    {
      r.kind = LaunchRequest::Kind::Version;
      r.message = std::string("TuxedoJS ") + sm::kVersion;
      return r;
    }
    if (a == "--json5")
    {
      r.json5 = true;
      continue;
    }
    if (a == "--debug")
    {
      r.debug = true;
      continue;
    }
    if (a == "--check")
    {
      r.kind = LaunchRequest::Kind::RunScript; /* handled by main special */
      r.message = "check";
      continue;
    }
    if (a == "--run")
    {
      if (i + 1 >= args.size())
      {
        r.kind = LaunchRequest::Kind::Error;
        r.message = "Missing value for --run\n\n" + helpText();
        r.exitCode = 2;
        return r;
      }
      r.kind = LaunchRequest::Kind::RunScript;
      r.script = args[++i];
      continue;
    }
    if (a == "--startup")
    {
      if (i + 1 >= args.size())
      {
        r.kind = LaunchRequest::Kind::Error;
        r.message = "Missing value for --startup\n\n" + helpText();
        r.exitCode = 2;
        return r;
      }
      r.startup = args[++i];
      continue;
    }
    if (a == "--lang")
    {
      if (i + 1 >= args.size())
      {
        r.kind = LaunchRequest::Kind::Error;
        r.message = "Missing value for --lang\n\n" + helpText();
        r.exitCode = 2;
        return r;
      }
      r.lang = args[++i];
      continue;
    }
    if (!a.empty() && a[0] == '-')
    {
      r.kind = LaunchRequest::Kind::Error;
      r.message = "Unknown option: " + a + "\n\n" + helpText();
      r.exitCode = 2;
      return r;
    }
    // positional: script name/path
    if (r.script.empty())
    {
      r.script = a;
      r.kind = LaunchRequest::Kind::RunScript;
    }
    else
    {
      r.kind = LaunchRequest::Kind::Error;
      r.message = "Unexpected argument: " + a + "\n\n" + helpText();
      r.exitCode = 2;
      return r;
    }
  }
  if (r.kind == LaunchRequest::Kind::RunScript && r.message == "check")
  {
    // keep marker for main
  }
  return r;
}

} // namespace tuxjs
