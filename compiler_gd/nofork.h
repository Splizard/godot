/* A Go program cannot fork, and detect_prime takes fork's -1 for being the
   child: the engine itself would make the test context and quick_exit.
   Here fork returns a pid that no child has: waitpid fails, the pipe is
   empty, and the GPU is the default one, as when detection fails. */
#include <unistd.h>
static pid_t cc_no_fork(void) { return 0x7ffffff0; }
#define fork() cc_no_fork()
