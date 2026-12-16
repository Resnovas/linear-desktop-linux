// Linux implementation of Linear's @linear/desktop-peer-signature module.
//
// Linear's Windows build doesn't include this module, and its macOS and
// Windows builds use code signatures to check the local coding worker. On
// Linux, Linear checks the worker by user instead (workerCheck "sameUser"):
// it connects to the worker's Unix socket, reads the peer's user ID and only
// trusts a worker run by the same user. It then hands the connected socket to
// a utility process over a second Unix socket (SCM_RIGHTS).
//
// The Linux calls Linear makes (out/main/chunks/SocketHandoff-*.js):
//
//   connectSocket(path)            -> fd     connected AF_UNIX stream socket
//   peerUserId(fd)                 -> uid    from SO_PEERCRED
//   peerProcessId(fd)              -> pid    from SO_PEERCRED
//   sendDescriptor(sock, fd, tag)            sends fd and a 32-bit tag
//   receiveDescriptor(sock)        -> {fd, tag}
//
// Errors are thrown with a numeric `errno`; Linear maps it to `code` (ENOENT
// and ECONNREFUSED mean "not running"). Nothing here trusts a peer by itself:
// Linear compares the returned user ID with its own and rejects any other or
// any error. No network access, no files other than the socket path given.
//
// Built against Node-API only, so one binary works with every Electron.

#define NAPI_VERSION 8
#include <node_api.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#define CHECK(call)                                                   \
  do {                                                                \
    if ((call) != napi_ok) {                                          \
      napi_throw_error(env, NULL, "peer-signature: Node-API failure"); \
      return NULL;                                                    \
    }                                                                 \
  } while (0)

// Throws an Error whose `errno` and `syscall` match Node's own errors.
static napi_value throw_errno(napi_env env, int err, const char *syscall) {
  napi_value message, error, value;
  char text[160];
  snprintf(text, sizeof text, "%s failed: %s", syscall, strerror(err));
  if (napi_create_string_utf8(env, text, NAPI_AUTO_LENGTH, &message) != napi_ok ||
      napi_create_error(env, NULL, message, &error) != napi_ok) {
    napi_throw_error(env, NULL, text);
    return NULL;
  }
  if (napi_create_int32(env, err, &value) == napi_ok) napi_set_named_property(env, error, "errno", value);
  if (napi_create_string_utf8(env, syscall, NAPI_AUTO_LENGTH, &value) == napi_ok) {
    napi_set_named_property(env, error, "syscall", value);
  }
  napi_throw(env, error);
  return NULL;
}

// Reads argument `index` as a file descriptor (a non-negative int32).
static int fd_arg(napi_env env, napi_value *args, size_t argc, size_t index, int *fd) {
  napi_valuetype type;
  double value;
  if (index >= argc || napi_typeof(env, args[index], &type) != napi_ok || type != napi_number ||
      napi_get_value_double(env, args[index], &value) != napi_ok || value != (double)(int32_t)value ||
      value < 0) {
    napi_throw_type_error(env, NULL, "Expected a file descriptor");
    return 0;
  }
  *fd = (int)value;
  return 1;
}

static int peer_credentials(napi_env env, napi_value *args, size_t argc, struct ucred *cred) {
  int fd;
  if (!fd_arg(env, args, argc, 0, &fd)) return 0;
  socklen_t length = sizeof *cred;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, cred, &length) != 0) {
    throw_errno(env, errno, "getsockopt");
    return 0;
  }
  if (length != sizeof *cred || cred->pid <= 0) {
    throw_errno(env, ENOTCONN, "getsockopt");
    return 0;
  }
  return 1;
}

static napi_value connect_socket(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value args[1], result;
  CHECK(napi_get_cb_info(env, info, &argc, args, NULL, NULL));
  struct sockaddr_un address = {.sun_family = AF_UNIX};
  size_t length = 0;
  napi_valuetype type;
  if (argc < 1 || napi_typeof(env, args[0], &type) != napi_ok || type != napi_string) {
    napi_throw_type_error(env, NULL, "Expected a socket path");
    return NULL;
  }
  CHECK(napi_get_value_string_utf8(env, args[0], NULL, 0, &length));
  if (length == 0) {
    napi_throw_type_error(env, NULL, "Expected a socket path");
    return NULL;
  }
  if (length >= sizeof address.sun_path) return throw_errno(env, ENAMETOOLONG, "connect");
  CHECK(napi_get_value_string_utf8(env, args[0], address.sun_path, sizeof address.sun_path, &length));
  if (strlen(address.sun_path) != length) {
    napi_throw_type_error(env, NULL, "The socket path contains a NUL character");
    return NULL;
  }

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return throw_errno(env, errno, "socket");
  int status;
  do {
    status = connect(fd, (struct sockaddr *)&address, sizeof address);
  } while (status != 0 && errno == EINTR);
  if (status != 0) {
    int err = errno;
    close(fd);
    return throw_errno(env, err, "connect");
  }
  CHECK(napi_create_int32(env, fd, &result));
  return result;
}

static napi_value peer_user_id(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value args[1], result;
  struct ucred cred;
  CHECK(napi_get_cb_info(env, info, &argc, args, NULL, NULL));
  if (!peer_credentials(env, args, argc, &cred)) return NULL;
  CHECK(napi_create_uint32(env, cred.uid, &result));
  return result;
}

static napi_value peer_process_id(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value args[1], result;
  struct ucred cred;
  CHECK(napi_get_cb_info(env, info, &argc, args, NULL, NULL));
  if (!peer_credentials(env, args, argc, &cred)) return NULL;
  CHECK(napi_create_int32(env, cred.pid, &result));
  return result;
}

static napi_value send_descriptor(napi_env env, napi_callback_info info) {
  size_t argc = 3;
  napi_value args[3];
  int sock, fd;
  uint32_t tag;
  napi_valuetype type;
  CHECK(napi_get_cb_info(env, info, &argc, args, NULL, NULL));
  if (!fd_arg(env, args, argc, 0, &sock) || !fd_arg(env, args, argc, 1, &fd)) return NULL;
  if (argc < 3 || napi_typeof(env, args[2], &type) != napi_ok || type != napi_number ||
      napi_get_value_uint32(env, args[2], &tag) != napi_ok) {
    napi_throw_type_error(env, NULL, "Expected a 32-bit tag");
    return NULL;
  }

  union {
    char buffer[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } control;
  memset(&control, 0, sizeof control);
  struct iovec iov = {.iov_base = &tag, .iov_len = sizeof tag};
  struct msghdr message = {
      .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control.buffer, .msg_controllen = sizeof control.buffer};
  struct cmsghdr *header = CMSG_FIRSTHDR(&message);
  header->cmsg_level = SOL_SOCKET;
  header->cmsg_type = SCM_RIGHTS;
  header->cmsg_len = CMSG_LEN(sizeof(int));
  memcpy(CMSG_DATA(header), &fd, sizeof fd);

  ssize_t sent;
  do {
    sent = sendmsg(sock, &message, MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);
  if (sent < 0) return throw_errno(env, errno, "sendmsg");
  if ((size_t)sent != sizeof tag) return throw_errno(env, EPROTO, "sendmsg");
  return NULL;
}

static napi_value receive_descriptor(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value args[1], result, value;
  int sock;
  uint32_t tag = 0;
  CHECK(napi_get_cb_info(env, info, &argc, args, NULL, NULL));
  if (!fd_arg(env, args, argc, 0, &sock)) return NULL;

  union {
    char buffer[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } control;
  memset(&control, 0, sizeof control);
  struct iovec iov = {.iov_base = &tag, .iov_len = sizeof tag};
  struct msghdr message = {
      .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control.buffer, .msg_controllen = sizeof control.buffer};
  ssize_t received;
  do {
    received = recvmsg(sock, &message, MSG_CMSG_CLOEXEC | MSG_WAITALL);
  } while (received < 0 && errno == EINTR);
  if (received < 0) return throw_errno(env, errno, "recvmsg");

  // Collect every descriptor that arrived so none leaks if the message is bad.
  int fd = -1, extra = 0;
  for (struct cmsghdr *header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
    if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) continue;
    size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
    for (size_t i = 0; i < count; i++) {
      int incoming;
      memcpy(&incoming, CMSG_DATA(header) + i * sizeof(int), sizeof incoming);
      if (fd < 0) fd = incoming;
      else {
        close(incoming);
        extra = 1;
      }
    }
  }
  if (received != sizeof tag || fd < 0 || extra || (message.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) {
    if (fd >= 0) close(fd);
    return throw_errno(env, received == 0 ? ECONNRESET : EPROTO, "recvmsg");
  }

  CHECK(napi_create_object(env, &result));
  CHECK(napi_create_int32(env, fd, &value));
  CHECK(napi_set_named_property(env, result, "fd", value));
  CHECK(napi_create_uint32(env, tag, &value));
  CHECK(napi_set_named_property(env, result, "tag", value));
  return result;
}

NAPI_MODULE_INIT() {
  napi_property_descriptor properties[] = {
      {"connectSocket", NULL, connect_socket, NULL, NULL, NULL, napi_enumerable, NULL},
      {"peerUserId", NULL, peer_user_id, NULL, NULL, NULL, napi_enumerable, NULL},
      {"peerProcessId", NULL, peer_process_id, NULL, NULL, NULL, napi_enumerable, NULL},
      {"sendDescriptor", NULL, send_descriptor, NULL, NULL, NULL, napi_enumerable, NULL},
      {"receiveDescriptor", NULL, receive_descriptor, NULL, NULL, NULL, napi_enumerable, NULL},
  };
  if (napi_define_properties(env, exports, sizeof properties / sizeof *properties, properties) != napi_ok) return NULL;
  return exports;
}
