#include <strings.h>
#define HAVE_STRNCASECMP 1
#define HAVE_LOCALTIME_R 1
#define HAVE_GMTIME_R 1
#define HAVE_POLL 1
#define HAVE_SO_REUSEADDR 1
#define HAVE_TCP_NODELAY 1
#define HAVE_SO_KEEPALIVE 1
#define FTPSRV_VERSION_STR "99253bdd-iz2s"
// FTP protocol engine; local filesystem and lifecycle are in mod_ftp*.c.
#define FTP_VFS_HEADER "mod_ftp_vfs.h"
#define FTP_SOCKET_HEADER "socket_unistd.h"
#define FTP_MAX_SESSIONS 4
#define FTP_PATHNAME_SIZE 1024
#define FTP_FILE_BUFFER_SIZE (256 * 1024)
#include "vendor/ftpsrv/ftpsrv.c"
