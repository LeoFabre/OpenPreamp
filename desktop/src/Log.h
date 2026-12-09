// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/Log.h — the host's rotating file logger (story 7-10 AC 9).
//
// Everything the host says goes through log(). Before initFileLog() it prints to stderr; after it,
// to <root>/logs/openpreamp.log (2 MB × 3 files). initFileLog() ALSO redirects the process's own
// fd 1/2 into the log through a pipe, so ControlServer's fprintf(stderr, ...) lines land in the same
// file — and, because the bridge child inherits those descriptors (POSIX) or is handed the pipe
// handle (Windows, see logInheritableStdHandle), the child's stdout/stderr land there too
// (closes deferred-work.md:262-267). Never called from the audio thread.

#include <filesystem>
#include <string>

namespace nxdesk {

void log(const std::string& line);
void logf(const char* fmt, ...);

bool initFileLog(const std::filesystem::path& dir);
void shutdownFileLog();

#ifdef _WIN32
// An inheritable HANDLE on the log pipe's write end (or nullptr before initFileLog). Passed as the
// child's hStdOutput/hStdError so a GUI-subsystem parent still captures a console child's output.
void* logInheritableStdHandle();
#endif

} // namespace nxdesk
