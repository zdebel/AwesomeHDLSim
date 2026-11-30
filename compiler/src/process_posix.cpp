// POSIX implementation; a Windows port needs its own file with these functions.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "awesomehdlsim/error.h"
#include "internal.h"

extern char** environ;

namespace ahs::detail {

ProcessResult run_process(const std::vector<std::string>& command,
                          const std::filesystem::path& directory,
                          const std::function<void(const std::string&)>& on_line,
                          std::stop_token stop) {
  int fds[2];
  if (pipe2(fds, O_CLOEXEC) != 0) throw Error("cannot create a pipe");

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addchdir_np(&actions, directory.c_str());
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);
  // Its own process group, so that cancelling also stops what the tool started.
  posix_spawnattr_t attributes;
  posix_spawnattr_init(&attributes);
  posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&attributes, 0);

  std::vector<char*> argv;
  for (const std::string& a : command) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = 0;
  const int error =
      posix_spawnp(&pid, argv[0], &actions, &attributes, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attributes);
  close(fds[1]);
  if (error != 0) {
    close(fds[0]);
    throw Error("cannot run " + command.at(0) + ": " + std::strerror(error));
  }

  ProcessResult result;
  std::string pending;
  int status = 0;
  auto kill_group = [&] {
    result.cancelled = true;
    kill(-pid, SIGKILL);
  };
  try {
    for (;;) {
      if (stop.stop_requested() && !result.cancelled) kill_group();
      pollfd p{fds[0], POLLIN, 0};
      const int ready = poll(&p, 1, 50);
      if (ready < 0 && errno != EINTR) break;
      if (ready <= 0) continue;
      char buffer[4096];
      const ssize_t n = read(fds[0], buffer, sizeof buffer);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) break;  // every writer has closed the pipe
      pending.append(buffer, static_cast<std::size_t>(n));
      std::size_t start = 0;
      for (std::size_t end; (end = pending.find('\n', start)) != std::string::npos;
           start = end + 1)
        on_line(pending.substr(start, end - start));
      pending.erase(0, start);
    }
    if (!pending.empty()) on_line(pending);
  } catch (...) {
    kill_group();
    close(fds[0]);
    waitpid(pid, &status, 0);
    throw;
  }
  close(fds[0]);
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  if (WIFEXITED(status))
    result.exit_code = WEXITSTATUS(status);
  else if (WIFSIGNALED(status))
    result.exit_code = 128 + WTERMSIG(status);
  return result;
}

FileLock::FileLock(const std::filesystem::path& path) {
  fd_ = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
  if (fd_ < 0) throw Error("cannot open " + path.string());
  if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
    close(fd_);
    throw Error("another build is using the cache (" + path.string() + " is locked)");
  }
}

FileLock::~FileLock() { close(fd_); }

}  // namespace ahs::detail
