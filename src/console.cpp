#include "console.h"

#include "log.h"
#include "tspe_api.h"

namespace sl::console {

bool available() { return tspe::console && tspe::console->available(); }

int execute(const char* line, bool quiet)
{
    if (!line || !available()) {
        log::line("console: '%s' - not run, console not available", line ? line : "");
        return kFailed;
    }
    const int r = tspe::console->execute(tspe::self, line);
    const int result = r == TSPE_CONSOLE_ACCEPTED ? kAccepted : r == TSPE_CONSOLE_UNKNOWN ? kUnknown : kFailed;
    if (!quiet || result != kAccepted)
        log::line("console: '%s' -> %s", line, result == kAccepted ? "ok" : result == kUnknown ? "unknown command" : "FAILED");
    return result;
}

} // namespace sl::console
