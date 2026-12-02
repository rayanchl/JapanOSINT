/* tests/unit/free_port.h -- a loopback TCP port nothing holds right now.
 *
 * Bind port 0, read the number the kernel chose, close. Tests that start a
 * python stub on a FIXED port (18377, 18731, 18480) turned a clash into a
 * skipped test; they take their port from here instead, and a stub that still
 * does not start FAILS the test (never "skipped" with zero assertions). */
#ifndef JO_TEST_FREE_PORT_H
#define JO_TEST_FREE_PORT_H

#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

__attribute__((unused)) static int jo_free_port(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return 0;
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = 0;
  socklen_t len = sizeof a;
  int port = 0;
  if (bind(s, (struct sockaddr *)&a, sizeof a) == 0 &&
      getsockname(s, (struct sockaddr *)&a, &len) == 0)
    port = ntohs(a.sin_port);
  close(s);
  return port;
}

#endif
