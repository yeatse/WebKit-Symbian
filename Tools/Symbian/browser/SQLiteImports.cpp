// The E32 converter fills pointers to imported functions in writable data
// from the image's own call slots. SQLite's table of system calls is such
// data, and nothing else in the image calls these two.
#include <sys/stat.h>
#include <unistd.h>

extern "C" [[gnu::used, gnu::retain]] int SQLiteImports(int file, mode_t mode)
{
    return fchmod(file, mode) + static_cast<int>(geteuid());
}
